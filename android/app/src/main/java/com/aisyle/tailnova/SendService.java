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
import java.util.UUID;
import java.util.function.Consumer;

/** A foreground service exists only for an active user-initiated send. */
public final class SendService extends Service {
	static final String OPEN = "com.aisyle.tailnova.SEND_PROGRESS";
	private static final String START = "com.aisyle.tailnova.SEND_START", CANCEL = "com.aisyle.tailnova.SEND_CANCEL";
	private static final String CHANNEL = "sending", EXTRA_ID = "job";
	private static final int NOTIFICATION = 2;
	private static final Handler MAIN = new Handler(Looper.getMainLooper());
	private static Job current;
	private Job running;
	private PowerManager.WakeLock wake;
	private long lastNotice;
	private int latestStartId;
	private State lastState;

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
		final String id = UUID.randomUUID().toString();
		final SendCancellation cancel = new SendCancellation();
		State state;
		private Work work;
		private Runnable discard;
		private Consumer<State> observer;
		private SendService owner;
		private boolean started;
		// Native Taildrop emits progress only when bytes move. Expire an old
		// rate once after a stall rather than polling or showing a stale speed.
		private final Runnable expireRate = () -> {
			State previous = state;
			if (!previous.finished && previous.rate >= 0)
				deliver(new State(previous.heading, previous.label, previous.detail,
						previous.amount, previous.total, -1, false, false, false));
		};

		Job(State initial, Work work, Runnable discard) {
			this.state = initial;
			this.work = work;
			this.discard = discard;
		}

		void observe(Consumer<State> observer) { this.observer = observer; observer.accept(state); }
		void detach(Consumer<State> observer) { if (this.observer == observer) this.observer = null; }
		void consume() {
			if (state.finished && current == this) current = null;
			observer = null;
		}
		void requestCancel() {
			if (!state.finished && cancel.request())
				deliver(State.phase(R.string.send_cancelling, state.label, state.detail));
		}
		void publish(State next) { MAIN.post(() -> deliver(next)); }

		private void deliver(State next) {
			if (state.finished || (cancel.requested() && !next.finished && next.heading != R.string.send_cancelling)) return;
			MAIN.removeCallbacks(expireRate);
			state = next;
			if (!next.finished && next.rate >= 0) MAIN.postDelayed(expireRate, 2500);
			Consumer<State> listener = observer;
			if (owner != null) owner.changed(this, next, listener != null);
			if (listener != null) listener.accept(next);
		}
	}

	static Job current() { return current; }
	static boolean busy() { return current != null && !current.state.finished; }

	static Job files(Context context, List<Uri> uris, List<String> targets, List<Api.Peer> selected) {
		Context app = context.getApplicationContext();
		List<Uri> files = new ArrayList<>(uris);
		List<String> peers = new ArrayList<>(targets);
		List<Api.Peer> snapshot = new ArrayList<>(selected);
		Job job = new Job(State.phase(R.string.send_progress_staging, "", null),
				(ctx, self) -> sendFiles(ctx, self, files, peers, snapshot),
				() -> { for (Uri uri : files) Stage.discardInput(app, uri); });
		Intent start = new Intent(context, SendService.class).setAction(START).putExtra(EXTRA_ID, job.id);
		// Extend the read grant to this service's lifetime, even if the sharing
		// Activity goes away. Internally staged file:// images need no grant.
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

	static Job text(Context context, List<Api.Peer> selected, String text) {
		List<ClipBatch.Target> targets = new ArrayList<>();
		for (Api.Peer peer : selected) targets.add(new ClipBatch.Target(peer.id, peer.name,
				peer.online && ClipRequest.clipboardPeer(peer.os)));
		List<ClipBatch.Target> snapshot = ClipBatch.distinct(targets);
		if (snapshot.isEmpty()) return null;
		String initial = context.getString(R.string.clip_progress_counts, 1, snapshot.size(), 0, snapshot.size());
		Job job = new Job(State.recipients(R.string.send_progress_title, snapshot.get(0).label,
				initial, 0, snapshot.size()),
				(ctx, self) -> sendTexts(ctx, self, snapshot, text), null);
		return start(context, new Intent(context, SendService.class).setAction(START).putExtra(EXTRA_ID, job.id), job);
	}

	private static Job start(Context context, Intent intent, Job job) {
		if (busy()) return null;
		Job previous = current;
		current = job;
		try {
			context.startForegroundService(intent);
			return job;
		} catch (RuntimeException unavailable) {
			current = previous;
			Log.w("TailNova", "Could not start send service", unavailable);
			return null;
		}
	}

	@Override public IBinder onBind(Intent intent) { return null; }

	@Override public int onStartCommand(Intent intent, int flags, int startId) {
		latestStartId = startId;
		Job job = current;
		if (intent == null || job == null || !job.id.equals(intent.getStringExtra(EXTRA_ID))) {
			if (running == null) stopSelfResult(startId);
			return START_NOT_STICKY;
		}
		if (CANCEL.equals(intent.getAction())) {
			job.requestCancel();
			if (running == null) stopSelfResult(startId);
			return START_NOT_STICKY;
		}
		if (!START.equals(intent.getAction()) || job.started || job.state.finished) return START_NOT_STICKY;

		Context ctx = AppLanguage.localized(getApplicationContext());
		running = job;
		job.owner = this;
		job.started = true;
		try {
			createChannel(ctx);
			startForeground(NOTIFICATION, notification(ctx, job, job.state));
		} catch (RuntimeException unavailable) {
			if (job.discard != null) job.discard.run();
			job.work = null;
			job.discard = null;
			job.deliver(State.result(R.string.send_fail_title, ctx.getString(R.string.send_background_unavailable), null, false));
			return START_NOT_STICKY;
		}

		// Keep the CPU awake during the actual send, not while the app is idle.
		try {
			PowerManager power = getSystemService(PowerManager.class);
			wake = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "TailNova:send");
			wake.acquire(4 * 60 * 60 * 1000L + 5 * 60 * 1000L);
		} catch (RuntimeException ignored) {}
		Work work = job.work;
		job.work = null;
		job.discard = null;
		new Thread(() -> {
			try { work.run(ctx, job); }
			catch (Throwable failure) {
				Log.w("TailNova", "Send failed", failure);
				job.publish(State.result(R.string.send_fail_title, ctx.getString(R.string.send_uncertain_hint), null, false));
			}
		}, "tailnova-send").start();
		return START_NOT_STICKY;
	}

	private void createChannel(Context ctx) {
		NotificationManager manager = getSystemService(NotificationManager.class);
		NotificationChannel channel = new NotificationChannel(CHANNEL, ctx.getString(R.string.send_notification_channel),
				NotificationManager.IMPORTANCE_LOW);
		channel.setDescription(ctx.getString(R.string.send_notification_desc));
		manager.createNotificationChannel(channel);
	}

	private Notification notification(Context ctx, Job job, State state) {
		Intent open = new Intent(this, MainActivity.class).setAction(OPEN)
				.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
		PendingIntent view = PendingIntent.getActivity(this, 2, open, PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
		String info = state.recipients && state.detail != null ? state.detail : state.byteLine(ctx);
		String sub = info.isEmpty() ? null : state.label;
		if (info.isEmpty()) info = state.label;
		if (info.isEmpty() && state.detail != null) info = state.detail;
		Notification.Builder b = new Notification.Builder(ctx, CHANNEL)
				.setSmallIcon(R.drawable.ic_send).setContentTitle(ctx.getString(state.heading))
				.setContentText(info).setSubText(sub).setContentIntent(view).setOnlyAlertOnce(true)
				.setVisibility(Notification.VISIBILITY_PRIVATE).setAutoCancel(state.finished).setOngoing(!state.finished);
		if (!state.finished) {
			b.setProgress(100, state.percent(), state.total < 0);
			if (!job.cancel.requested()) {
				Intent stop = new Intent(this, SendService.class).setAction(CANCEL).putExtra(EXTRA_ID, job.id)
						.setData(Uri.parse("tailnova:send/" + job.id));
				PendingIntent cancel = PendingIntent.getService(this, 0, stop, PendingIntent.FLAG_IMMUTABLE);
				b.addAction(new Notification.Action.Builder(null, ctx.getString(R.string.send_cancel), cancel).build());
			}
		} else {
			String message = state.label + (state.detail == null ? "" : "\n" + state.detail);
			b.setStyle(new Notification.BigTextStyle().bigText(message));
		}
		return b.build();
	}

	private void changed(Job job, State state, boolean observed) {
		if (running != job) return;
		Context ctx = AppLanguage.localized(getApplicationContext());
		NotificationManager manager = getSystemService(NotificationManager.class);
		if (state.finished) {
			running = null;
			job.owner = null;
			releaseWake();
			stopForeground(STOP_FOREGROUND_REMOVE);
			if (!observed) try { manager.notify(NOTIFICATION, notification(ctx, job, state)); }
			catch (RuntimeException ignored) {}
			stopSelfResult(latestStartId);
			return;
		}
		long now = SystemClock.elapsedRealtime();
		if (lastState == null || state.heading != lastState.heading || !state.label.equals(lastState.label) || now - lastNotice >= 800) {
			lastNotice = now; lastState = state;
			try { manager.notify(NOTIFICATION, notification(ctx, job, state)); }
			catch (RuntimeException ignored) {}
		}
	}

	static void clearResultNotification(Context ctx) {
		NotificationManager manager = ctx.getSystemService(NotificationManager.class);
		if (!busy() && manager != null) manager.cancel(NOTIFICATION);
	}

	private void releaseWake() {
		if (wake != null && wake.isHeld()) wake.release();
		wake = null;
	}

	@Override public void onDestroy() {
		if (running != null) {
			Job interrupted = running;
			running = null;
			interrupted.owner = null;
			interrupted.requestCancel();
		}
		releaseWake();
		super.onDestroy();
	}

	private static void sendFiles(Context ctx, Job job, List<Uri> uris, List<String> targets, List<Api.Peer> selected) {
		String direct = targets.size() == 1 ? targets.get(0) : null;
		long total = (long) targets.size() * uris.size(), ok = 0, failed = 0, uncertain = 0;
		boolean stopped = false;
		StringBuilder problems = new StringBuilder();
		File dir = new File(ctx.getCacheDir(), "send");
		try {
			for (int i = 0; i < uris.size(); i++) {
				job.cancel.check();
				File staged = null;
				try {
					String label = direct == null ? "" : Api.resolve(selected, direct).name;
					staged = Stage.prepare(ctx, uris.get(i), dir, direct, job.cancel,
							progress(ctx, job, i + 1, uris.size(), ok, total, label));
					if (staged == null) { ok++; continue; }
				} catch (SendCancellation.Cancelled e) {
					if (e.unconfirmed) uncertain++;
					throw e;
				} catch (Stage.Unconfirmed e) { uncertain++; continue; }
				catch (Exception e) { failed += targets.size(); problem(problems, error(ctx, e)); continue; }
				try {
					for (String id : targets) {
						job.cancel.check();
						String label = id;
						try {
							label = Api.resolve(selected, id).name;
							Stage.send(id, staged, job.cancel, progress(ctx, job, i + 1, uris.size(), ok, total, label));
							ok++;
						} catch (SendCancellation.Cancelled e) {
							if (e.unconfirmed) uncertain++;
							throw e;
						} catch (Stage.Unconfirmed e) { uncertain++; }
						catch (Exception e) { failed++; problem(problems, label + ": " + error(ctx, e)); }
					}
				} finally { Stage.discard(staged); }
			}
		} catch (SendCancellation.Cancelled e) { stopped = true; }
		catch (Throwable failure) { Log.w("TailNova", "Send failed", failure); problem(problems, error(ctx, failure)); }
		finally { for (Uri uri : uris) Stage.discardInput(ctx, uri); }

		if (ok == total) job.publish(State.result(R.string.send_done, ctx.getString(R.string.sent_summary, ok, targets.size()), null, true));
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
			String label = result.total == 1 ? ctx.getString(result.written == 1 ? R.string.clip_result : R.string.clip_accepted)
					: ctx.getString(R.string.clip_batch_success, result.total);
			job.publish(State.result(R.string.send_done, label, null, true));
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
