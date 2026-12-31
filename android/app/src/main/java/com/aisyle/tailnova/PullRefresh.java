// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.animation.ObjectAnimator;
import android.animation.ValueAnimator;
import android.os.Handler;
import android.os.SystemClock;
import android.view.View;
import android.view.animation.DecelerateInterpolator;
import android.view.animation.LinearInterpolator;
import android.widget.ImageView;

/** One continuous drag → refresh → exit animation; no queued spin loops. */
final class PullRefresh {
	private static final long MIN_SHOW_MS = 320;
	private final ImageView icon;
	private final Handler ui;
	private final Runnable end = this::hide;
	private ObjectAnimator rotation;
	private View content;
	private boolean dragging, refreshing;
	private long shownAt;
	private int generation;

	PullRefresh(ImageView icon, Handler ui) {
		this.icon = icon;
		this.ui = ui;
	}

	boolean refreshing() { return refreshing; }

	void drag(View page, float distance, int trigger) {
		if (refreshing) return;
		if (!dragging || content != page) {
			reset();
			dragging = true;
			content = page;
		}
		float progress = PageGesture.pullProgress(distance, trigger);
		float offset = PageGesture.pullOffset(distance, trigger);
		content.setTranslationY(offset);
		icon.setVisibility(View.VISIBLE);
		icon.setAlpha(Math.min(1f, progress * 1.45f));
		icon.setTranslationY((progress - 1f) * Ui.dp(icon.getContext(), 48)
				+ Math.max(0f, offset - trigger) * 0.35f);
		icon.setRotation(progress * 270f);
		float scale = 0.68f + progress * 0.32f;
		icon.setScaleX(scale);
		icon.setScaleY(scale);
	}

	/** True exactly once for a completed, armed drag. */
	boolean release(View page, boolean fired) {
		if (!dragging || content != page) return false;
		dragging = false;
		if (ValueAnimator.areAnimatorsEnabled()) {
			content.animate().translationY(0f).setInterpolator(Ui.EMPHASIZED).setDuration(240).start();
		} else content.setTranslationY(0f);
		if (!fired) {
			hide();
			return false;
		}
		refreshing = true;
		shownAt = SystemClock.uptimeMillis();
		icon.setAlpha(1f);
		if (ValueAnimator.areAnimatorsEnabled()) {
			icon.animate().translationY(0f).scaleX(1f).scaleY(1f)
					.setInterpolator(Ui.EMPHASIZED).setDuration(180).start();
			float angle = icon.getRotation();
			rotation = ObjectAnimator.ofFloat(icon, View.ROTATION, angle, angle + 360f);
			rotation.setInterpolator(new LinearInterpolator());
			rotation.setDuration(800);
			rotation.setRepeatCount(ValueAnimator.INFINITE);
			rotation.start();
		} else {
			icon.setTranslationY(0f);
			icon.setScaleX(1f);
			icon.setScaleY(1f);
		}
		return true;
	}

	/** Called by the explicit refresh completion, not by spontaneous watch updates. */
	void complete() {
		if (!refreshing) return;
		ui.removeCallbacks(end);
		long delay = ValueAnimator.areAnimatorsEnabled()
				? Math.max(0L, MIN_SHOW_MS - (SystemClock.uptimeMillis() - shownAt)) : 0;
		if (delay == 0) hide();
		else ui.postDelayed(end, delay);
	}

	private void hide() {
		ui.removeCallbacks(end);
		refreshing = false;
		dragging = false;
		stopRotation();
		int token = ++generation;
		icon.animate().cancel();
		if (!ValueAnimator.areAnimatorsEnabled()) {
			resetIcon();
			return;
		}
		icon.animate().translationY(-Ui.dp(icon.getContext(), 10)).alpha(0f)
				.scaleX(0.82f).scaleY(0.82f).setInterpolator(new DecelerateInterpolator(1.5f))
				.setDuration(180).withEndAction(() -> {
					if (token == generation) resetIcon();
				}).start();
	}

	private void stopRotation() {
		if (rotation != null) { rotation.cancel(); rotation = null; }
	}

	private void resetIcon() {
		icon.setVisibility(View.INVISIBLE);
		icon.setAlpha(0f);
		icon.setTranslationY(0f);
		icon.setRotation(0f);
		icon.setScaleX(1f);
		icon.setScaleY(1f);
	}

	/** Activity pause, abandoned gesture or new drag cannot leave old callbacks running. */
	void reset() {
		ui.removeCallbacks(end);
		++generation;
		dragging = refreshing = false;
		stopRotation();
		icon.animate().cancel();
		resetIcon();
		if (content != null) {
			content.animate().cancel();
			content.setTranslationY(0f);
			content = null;
		}
	}
}
