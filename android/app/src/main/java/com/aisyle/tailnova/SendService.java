// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.text.format.Formatter;
import android.util.Log;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.UUID;

/** A foreground service exists only for an active user-initiated send. */
public final class SendService extends Service {
	private static final String START = "com.aisyle.tailnova.SEND_START", CANCEL = "com.aisyle.tailnova.SEND_CANCEL";
	static final String CHANNEL = "sending";
	private static final String EXTRA_ID = "job";
	private static final int NOTIFICATION = 2;
	private static final Handler MAIN = new Handler(Looper.getMainLooper());
	private static final SendQueue queue = SendQueue.SHARED;
	private static final LinkedHashMap<String, Job> jobs = new LinkedHashMap<>();
	private static SendService live;
	private static Runnable changedListener;
	private boolean foreground;
	private Job noticeJob;
	private static final long WAKE_MS = 30 * 60 * 1000L;
	private final Runnable renewWake = this::holdWake;
	private PowerManager.WakeLock wake;
	private int latestStartId;

	static final class State {
		final int heading;
		final String label, detail;
		final long amount, total, rate;
		final boolean finished, success, recipients;

		private State(int heading, String label, String detail, long amount, long total,
				long rate, boolean finished, boolean success, boolean recipients) {
			this.heading = heading;
			this.label = label;
			this.detail = detail;
			this.amount = amount;
			this.total = total;
			this.rate = rate;
			this.finished = finished;
			this.success = success;
			this.recipients = recipients;
		}

		static State phase(int heading, String label, String detail) {
			return new State(heading, label, detail, -1, -1, -1, false, false, false);
		}
		static State progress(boolean preparing, String label, String detail, long bytes, long total, long rate) {
			int heading = preparing ? R.string.send_progress_staging
					: total >= 0 && bytes >= total ? R.string.send_confirming : R.string.send_progress_title;
			return new State(heading, label, detail, bytes, total,
					preparing ? -1 : rate, false, false, false);
		}
		static State recipients(int heading, String label, String detail, int completed, int total) {
			return new State(heading, label, detail, completed, total, -1, false, false, true);
		}
		static State result(int heading, String label, String detail, boolean success) {
			return new State(heading, label, detail, -1, -1, -1, true, success, false);
		}

		int percent() { return total == 0 ? 100 : total < 0 ? 0 : (int) Math.min(100, 100.0 * amount / total); }

		String byteLine(Context ctx) {
			if (recipients || amount < 0) return "";
			String text = total >= 0
					? ctx.getString(R.string.send_progress_bytes, Formatter.formatShortFileSize(ctx, amount),
							Formatter.formatShortFileSize(ctx, total), percent())
					: amount > 0 ? Formatter.formatShortFileSize(ctx, amount) : "";
			if (rate >= 0) {
				String speed = ctx.getString(R.string.send_speed, Formatter.formatShortFileSize(ctx, rate));
				return text.isEmpty() ? speed : text + " · " + speed;
			}
			return text;
		}
	}

	@FunctionalInterface
	private interface Work { void run(Context ctx, Job job); }

	static final class Job {
		final String id = UUID.randomUUID().toString(), account, session;
		final int lane, recipients;
		final long cost;
		final SendCancellation cancel = new SendCancellation();
		private long lastNotice;
		private State lastState;
		State state;
		private Work work;
		private Runnable discard;
		private boolean ready;
		private State pending;
		private boolean posted, terminalPosted;
		private final Runnable expireRate = () -> {
			State previous = state;
			if (!previous.finished && previous.rate >= 0)
				deliver(new State(previous.heading, previous.label, previous.detail,
						previous.amount, previous.total, -1, false, false, false));
		};

		Job(String account, String session, int lane, int recipients, long cost, State initial, Work work, Runnable discard) {
			this.account = account; this.session = session;
			this.lane = lane;
			this.recipients = recipients;
			this.cost = cost;
			this.state = initial;
			this.work = work;
			this.discard = discard;
		}

		void requestCancel() {
			if (state.finished || !cancel.request()) return;
			deliver(State.phase(R.string.send_cancelling, state.label, state.detail));
			if (!queue.running(id)) cancelQueued();
		}
		private void cancelQueued() {
			if (discard != null) discard.run();
			work = null;
			discard = null;
			deliver(State.result(R.string.send_cancelled, "", null, false));
		}

		// Coalesce producer progress into one pending UI callback. Never drop
		// the terminal receipt or permit late progress to replace it.
		void publish(State next) {
			synchronized (this) {
				if (terminalPosted) return;
				terminalPosted = next.finished;
				pending = next;
				if (posted) return;
				posted = true;
			}
			MAIN.post(this::drain);
		}
		private void drain() {
			State next;
			synchronized (this) {
				next = pending; pending = null; posted = false;
			}
			if (next != null) deliver(next);
		}

		private void deliver(State next) {
			if (state.finished || (cancel.requested() && !next.finished && next.heading != R.string.send_cancelling)) return;
			MAIN.removeCallbacks(expireRate);
			state = next;
			if (!next.finished && next.rate >= 0) MAIN.postDelayed(expireRate, 2500);
			if (next.finished) {
				queue.finish(id);
				jobs.remove(id);
				lastState = null;
				work = null; discard = null;
			}
			if (live != null) live.changed(this, next);
			if (next.finished && lane == SendQueue.TEXT && changedListener != null) changedListener.run();
		}
	}

	private static Job current() {
		for (Job j : jobs.values()) if (queue.running(j.id)) return j;
		for (Job j : jobs.values()) if (j.ready) return j;
		return null;
	}
	private static boolean busy() { return queue.size() != 0; }
	static void observeChanges(Runnable observer) { changedListener = observer; }
	static void detachChanges(Runnable observer) { if (changedListener == observer) changedListener = null; }

	private static List<Api.Peer> eligible(String account, List<Api.Peer> selected, boolean text) {
		List<Api.Peer> result = new ArrayList<>();
		if (!ClipRequest.validKey(account)) return result;
		LinkedHashSet<String> known = new LinkedHashSet<>();
		for (Api.Peer p : selected) {
			if ((text ? p.text : p.file) && !p.key.equals(account) && known.add(p.key)) result.add(p);
		}
		return result;
	}

	private static long peerCost(List<Api.Peer> peers) {
		long cost = 0;
		for (Api.Peer p : peers) {
			cost += 512L + 2L * ((long) p.id.length() + p.key.length() + p.name.length()
					+ p.ip.length() + p.os.length() + p.lastSeen.length());
		}
		return cost;
	}

	static boolean validFileInputs(List<Uri> uris) {
		LinkedHashSet<Uri> unique = new LinkedHashSet<>(uris);
		if (unique.size() > SendQueue.MAX_FILES) return false;
		long grantBytes = 0;
		for (Uri uri : unique) {
			if (uri == null || (android.provider.DocumentsContract.isTreeUri(uri)
					&& uri.getPathSegments().size() == 2)) return false;
			if ("content".equals(uri.getScheme())) grantBytes += 128L + 2L * uri.toString().length();
			else if (!"file".equals(uri.getScheme())) return false;
			if (grantBytes > SendQueue.MAX_GRANT_BYTES) return false;
		}
		return SendQueue.validFiles(unique.size(), grantBytes);
	}

	private static String destination(Context context, List<Api.Peer> peers) {
		return peers.size() == 1 ? context.getString(R.string.send_to, peers.get(0).name)
				: context.getString(R.string.send_to_n, peers.size());
	}

	static Job files(Context context, String account, String session, List<Uri> uris, List<Api.Peer> selected) {
		Context app = context.getApplicationContext();
		if (!ClipRequest.validSession(session) || !validFileInputs(uris)) return null;
		List<Uri> files = new ArrayList<>(new LinkedHashSet<>(uris));
		List<Api.Peer> peers = eligible(account, selected, false);
		if (files.isEmpty() || peers.isEmpty()) return null;
		long cost = peerCost(peers);
		for (Uri uri : files) {
			cost += 512L + 2L * uri.toString().length();
			if ("file".equals(uri.getScheme()) && uri.getPath() != null)
				cost += Stage.charged(new File(uri.getPath())) ? 0 : new File(uri.getPath()).length(); // image draft budget transfers with input
			if (cost > SendQueue.MAX_BYTES) return null;
		}
		Job job = new Job(account, session, SendQueue.FILE, peers.size(), cost,
				State.phase(R.string.send_queued, context.getString(R.string.send_queued_files, files.size(), destination(context, peers)), null),
				(ctx, self) -> sendFiles(ctx, self, files, peers),
				() -> { for (Uri uri : files) Stage.discardInput(app, uri); });
		Intent start = new Intent(context, SendService.class).setAction(START).putExtra(EXTRA_ID, job.id);
		ClipData grant = null;
		for (Uri uri : files) if ("content".equals(uri.getScheme())) {
			if (grant == null) grant = ClipData.newRawUri("TailNova", uri);
			else grant.addItem(new ClipData.Item(uri));
		}
		if (grant != null) {
			start.setClipData(grant);
			start.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
		}
		return start(context, start, job);
	}

	static Job text(Context context, String account, String session, List<Api.Peer> selected, String text) {
		List<Api.Peer> peers = eligible(account, selected, true);
		if (!ClipRequest.validSession(session) || peers.isEmpty() || !ClipRequest.validText(text)) return null;
		List<ClipBatch.Target> targets = new ArrayList<>();
		for (Api.Peer peer : peers) targets.add(new ClipBatch.Target(ClipRequest.target(session, account, peer.key), peer.name, true));
		long cost = peerCost(peers) + (long) text.length() * 5; // text + UTF-8 wire buffer
		Job job = new Job(account, session, SendQueue.TEXT, targets.size(), cost,
				State.phase(R.string.send_queued, context.getString(R.string.clip_send) + " · " + destination(context, peers), null),
				(ctx, self) -> sendTexts(ctx, self, targets, text), null);
		return start(context, new Intent(context, SendService.class).setAction(START).putExtra(EXTRA_ID, job.id), job);
	}

	private static Job start(Context context, Intent intent, Job job) {
		if (!queue.reserve(job.id, job.lane, job.recipients, job.cost)) return null;
		jobs.put(job.id, job);
		try {
			context.startForegroundService(intent);
			MAIN.postDelayed(() -> {
				if (!job.ready && !job.state.finished) job.requestCancel();
			}, 15_000);
			return job;
		} catch (RuntimeException unavailable) {
			queue.finish(job.id); jobs.remove(job.id);
			Log.w("TailNova", "Could not start send service", unavailable);
			return null;
		}
	}

	@Override public IBinder onBind(Intent intent) { return null; }
	@Override public void onCreate() { super.onCreate(); live = this; }

	@Override public int onStartCommand(Intent intent, int flags, int startId) {
		latestStartId = startId;
		Job job = intent == null ? null : jobs.get(intent.getStringExtra(EXTRA_ID));
		Context ctx = AppLanguage.localized(getApplicationContext());
		if (intent != null && CANCEL.equals(intent.getAction())) {
			if (job != null) job.requestCancel();
			stopIfIdle();
			return START_NOT_STICKY;
		}
		if (job == null || job.state.finished || !START.equals(intent.getAction())) {
			// A process death can leave the startForegroundService Intent but
			// not its in-memory grant/job. Fulfil the foreground contract and
			// immediately stop, never resume or replay unknown work.
			if (!foreground && !busy() && intent != null && START.equals(intent.getAction())) {
				try {
					createChannel(ctx);
					startForeground(NOTIFICATION, new Notification.Builder(this, CHANNEL)
							.setSmallIcon(R.drawable.ic_send).setContentTitle(ctx.getString(R.string.send_cancelled)).build());
					foreground = true;
				} catch (RuntimeException ignored) {}
			}
			stopIfIdle();
			return START_NOT_STICKY;
		}
		job.ready = true; queue.ready(job.id);
		try {
			if (!foreground) {
				createChannel(ctx);
				startForeground(NOTIFICATION, notification(ctx, job));
				noticeJob = job;
				foreground = true;
			}
		} catch (RuntimeException unavailable) {
			if (job.discard != null) job.discard.run();
			job.deliver(State.result(R.string.send_fail_title, ctx.getString(R.string.send_background_unavailable), null, false));
			return START_NOT_STICKY;
		}
		if (job.cancel.requested()) job.cancelQueued();
		else {
			pump();
			if (!queue.running(job.id)) showProgress(job, true);
		}
		return START_NOT_STICKY;
	}

	private void pump() {
		if (!foreground || live != this) return;
		Context ctx = AppLanguage.localized(getApplicationContext());
		for (int lane : new int[]{SendQueue.FILE, SendQueue.TEXT}) {
			String id = queue.take(lane);
			if (id == null) continue;
			Job job = jobs.get(id);
			if (job == null) { queue.finish(id); continue; }
			if (job.cancel.requested()) {
				job.cancelQueued(); continue;
			}
			Work work = job.work;
			job.work = null;
			job.discard = null;
			job.deliver(State.phase(lane == SendQueue.FILE ? R.string.send_progress_staging : R.string.send_progress_title, job.state.label, null));
			new Thread(() -> {
				try { work.run(ctx, job); }
				catch (Throwable failure) {
					Log.w("TailNova", "Send failed", failure);
					job.publish(State.result(R.string.send_fail_title, ctx.getString(R.string.send_uncertain_hint), null, false));
				}
			}, lane == SendQueue.FILE ? "tailnova-file-send" : "tailnova-text-send").start();
		}
		if (busy()) {
			if (wake == null) holdWake();
			// The foreground slot follows one running job. Other jobs use their
			// own tags so concurrent and queued sends can be cancelled separately.
			if (noticeJob == null || noticeJob.state.finished) {
				noticeJob = current();
				if (noticeJob != null) {
					cancelNotice(noticeJob);
					showProgress(noticeJob, true);
				}
			}
		} else stopIfIdle();
	}

	private void createChannel(Context ctx) {
		NotificationManager manager = getSystemService(NotificationManager.class);
		NotificationChannel channel = new NotificationChannel(CHANNEL, ctx.getString(R.string.send_notification_channel),
				NotificationManager.IMPORTANCE_LOW);
		channel.setDescription(ctx.getString(R.string.send_notification_desc));
		manager.createNotificationChannel(channel);
	}

	private Notification notification(Context ctx, Job job) {
		State state = job.state;
		String info = state.recipients && state.detail != null ? state.detail : state.byteLine(ctx);
		String sub = info.isEmpty() ? null : state.label;
		if (info.isEmpty()) info = state.label;
		if (info.isEmpty() && state.detail != null) info = state.detail;
		Notification.Builder b = new Notification.Builder(ctx, CHANNEL)
				.setSmallIcon(R.drawable.ic_send).setContentTitle(ctx.getString(state.heading))
				.setOnlyAlertOnce(true)
				.setVisibility(Notification.VISIBILITY_PRIVATE).setAutoCancel(state.finished).setOngoing(!state.finished);
		if (!info.isEmpty()) b.setContentText(info);
		if (sub != null) b.setSubText(sub);
		if (!state.finished) {
			b.setProgress(100, state.percent(), state.total < 0);
			if (android.os.Build.VERSION.SDK_INT >= 31)
				b.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
			if (!state.recipients && state.detail != null)
				b.setStyle(new Notification.BigTextStyle().bigText(info + "\n" + state.detail));
			if (!job.cancel.requested()) {
				Intent stop = new Intent(this, SendService.class).setAction(CANCEL).putExtra(EXTRA_ID, job.id)
						.setData(Uri.parse("tailnova:send/" + job.id));
				PendingIntent cancel = PendingIntent.getService(this, 0, stop, PendingIntent.FLAG_IMMUTABLE);
				b.addAction(new Notification.Action.Builder(null, ctx.getString(R.string.send_cancel), cancel).build());
			}
		} else {
			String message = state.label + (state.detail == null ? "" : "\n" + state.detail);
			if (!message.isEmpty()) b.setStyle(new Notification.BigTextStyle().bigText(message));
		}
		return b.build();
	}

	private void changed(Job job, State state) {
		if (state.finished) {
			try {
				Context ctx = AppLanguage.localized(getApplicationContext());
				if (job != noticeJob) cancelNotice(job);
				getSystemService(NotificationManager.class).notify(3 + job.lane, notification(ctx, job));
			} catch (RuntimeException ignored) {}
			pump();
			stopIfIdle();
		} else showProgress(job, job.cancel.requested());
	}

	private void cancelNotice(Job job) {
		try { getSystemService(NotificationManager.class).cancel(job.id, NOTIFICATION); }
		catch (RuntimeException ignored) {}
	}

	private void showProgress(Job job, boolean force) {
		if (!foreground || !job.ready || job.state.finished) return;
		State state = job.state;
		long now = SystemClock.elapsedRealtime();
		if (!force && job.lastState != null && state.heading == job.lastState.heading
				&& state.label.equals(job.lastState.label) && now - job.lastNotice < 800) return;
		job.lastNotice = now; job.lastState = state;
		try {
			Context ctx = AppLanguage.localized(getApplicationContext());
			getSystemService(NotificationManager.class).notify(job == noticeJob ? null : job.id,
					NOTIFICATION, notification(ctx, job));
		} catch (RuntimeException ignored) {}
	}

	private void holdWake() {
		MAIN.removeCallbacks(renewWake);
		if (!busy() || live != this) return;
		try {
			if (wake == null) {
				PowerManager power = getSystemService(PowerManager.class);
				wake = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "TailNova:send");
				wake.setReferenceCounted(false);
			}
			wake.acquire(WAKE_MS);
			MAIN.postDelayed(renewWake, WAKE_MS / 2);
		} catch (RuntimeException ignored) { releaseWake(); }
	}
	private void releaseWake() {
		MAIN.removeCallbacks(renewWake);
		if (wake != null && wake.isHeld()) wake.release();
		wake = null;
	}

	private void stopIfIdle() {
		if (busy()) return;
		releaseWake();
		if (foreground) stopForeground(STOP_FOREGROUND_REMOVE);
		foreground = false;
		stopSelfResult(latestStartId);
	}

	@Override public void onDestroy() {
		if (live == this) {
			live = null;
			for (Job job : new ArrayList<>(jobs.values())) {
				if (job != noticeJob) cancelNotice(job);
				job.requestCancel();
			}
		}
		releaseWake();
		super.onDestroy();
	}

	private static void sendFiles(Context ctx, Job job, List<Uri> uris, List<Api.Peer> targets) {
		Api.Peer direct = targets.size() == 1 ? targets.get(0) : null;
		long total = (long) targets.size() * uris.size(), ok = 0, failed = 0, uncertain = 0;
		boolean stopped = false;
		StringBuilder problems = new StringBuilder();
		File dir = new File(ctx.getCacheDir(), "send");
		try {
			for (int i = 0; i < uris.size(); i++) {
				job.cancel.check();
				Stage.Prepared staged;
				try {
					String label = direct == null ? "" : direct.name;
					staged = Stage.prepare(ctx, uris.get(i), dir,
							direct == null ? null : ClipRequest.target(job.session, job.account, direct.key), job.cancel,
							progress(ctx, job, i + 1, uris.size(), ok, total, label));
					if (staged == null) { ok++; continue; }
				} catch (SendCancellation.Cancelled e) {
					if (e.unconfirmed) uncertain++;
					throw e;
				} catch (Stage.Unconfirmed e) { uncertain++; continue; }
				catch (Exception e) {
					failed += targets.size();
					problem(problems, error(ctx, e)); continue;
				}
				try (Stage.Prepared payload = staged) {
					for (Api.Peer peer : targets) {
						job.cancel.check();
						String label = peer.name;
						String token = ClipRequest.target(job.session, job.account, peer.key);
						try {
							payload.send(token, job.cancel,
									progress(ctx, job, i + 1, uris.size(), ok, total, label));
							ok++;
						} catch (SendCancellation.Cancelled e) {
							if (e.unconfirmed) uncertain++;
							throw e;
						} catch (Stage.Unconfirmed e) { uncertain++; }
						catch (Exception e) { failed++; problem(problems, label + ": " + error(ctx, e)); }
					}
				}
			}
		} catch (SendCancellation.Cancelled e) { stopped = true; }
		catch (Throwable failure) { Log.w("TailNova", "Send failed", failure); problem(problems, error(ctx, failure)); }
		finally { for (Uri uri : uris) Stage.discardInput(ctx, uri); }

		if (ok == total) job.publish(State.result(R.string.send_done, "", null, true));
		else {
			if (uncertain > 0) problems.append(ctx.getString(R.string.send_uncertain_hint));
			String counts = ctx.getString(R.string.send_result_counts, ok, total, failed, uncertain, total-ok-failed-uncertain);
			int heading = stopped || job.cancel.requested() ? R.string.send_cancelled : R.string.send_fail_title;
			job.publish(State.result(heading, counts, problems.toString().trim(), false));
		}
	}

	private static Stage.Progress progress(Context ctx, Job job, int file, int files, long confirmed, long total, String peer) {
		String summary = ctx.getString(R.string.send_progress_counts, file, files, confirmed, total);
		TransferRate rate = new TransferRate();
		return new Stage.Progress() {
			@Override public void preparing(String name, long bytes, long size) {
				job.publish(State.progress(true, name, summary, bytes, size, -1));
			}
			@Override public void sending(String name, long bytes, long size) {
				job.publish(State.progress(false, ctx.getString(R.string.send_progress_target, name, peer),
						summary, bytes, size, rate.sample(bytes, System.nanoTime())));
			}
		};
	}

	private static void sendTexts(Context ctx, Job job, List<ClipBatch.Target> targets, String text) {
		ClipBatch.Result result = ClipBatch.send(targets, job.cancel,
				(target, queued) -> ClipSubmit.send(target.id, text, queued, job.cancel),
				(target, index, total, confirmed, queued) -> {
					String summary = ctx.getString(R.string.clip_progress_counts, index + 1, total, confirmed, total);
					job.publish(State.recipients(queued ? R.string.send_confirming : R.string.send_progress_title,
							target.label, summary, index, total));
				});
		if (result.success()) {
			job.publish(State.result(R.string.send_done, "", null, true));
			return;
		}
		String counts = ctx.getString(R.string.send_result_counts, result.confirmed(), result.total, result.failed,
				result.uncertain, result.notSent());
		StringBuilder details = new StringBuilder();
		for (ClipBatch.Problem problem : result.problems) {
			if (details.length() >= 320) break;
			String label = problem.target.label + ": ";
			String reason;
			switch (problem.reason) {
				case UNAVAILABLE: reason = ctx.getString(R.string.clip_peer_unavailable); break;
				case BUSY: reason = ctx.getString(R.string.clip_busy); break;
				case REJECTED: reason = ctx.getString(R.string.clip_peer_rejected); break;
				case ERROR: reason = error(ctx, problem.error); break;
				case UNCONFIRMED: reason = ctx.getString(R.string.clip_peer_unconfirmed); break;
				default: reason = ctx.getString(R.string.clip_peer_not_sent); break;
			}
			problem(details, label + reason);
		}
		if (result.uncertain > 0) details.append(ctx.getString(R.string.clip_failed)).append('\n').append(ctx.getString(R.string.send_uncertain_hint));
		int heading = result.cancelled ? R.string.send_cancelled : R.string.send_fail_title;
		job.publish(State.result(heading, counts, details.toString().trim(), false));
	}

	private static void problem(StringBuilder errors, String message) {
		if (errors.length() < 320 && message != null && !message.isEmpty()) errors.append(message).append('\n');
	}
	private static String error(Context ctx, Throwable error) {
		if (error instanceof Root.Denied) return ctx.getString(R.string.err_root);
		if (error instanceof Root.Timeout || error instanceof Api.Slow) return ctx.getString(R.string.err_timeout);
		String message = error.getMessage();
		if (message == null || message.isEmpty()) return ctx.getString(R.string.unknown_error);
		return message.startsWith("invalid peer:") ? ctx.getString(R.string.err_peer) : message;
	}
}
