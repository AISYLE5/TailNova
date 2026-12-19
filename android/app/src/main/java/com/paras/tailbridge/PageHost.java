// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.animation.ObjectAnimator;
import android.animation.PropertyValuesHolder;
import android.animation.ValueAnimator;
import android.content.Context;
import android.util.AttributeSet;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.widget.FrameLayout;
import android.widget.ScrollView;

/** Observe DOWN before any clickable descendant, including a switch, can consume it. */
public final class PageHost extends FrameLayout {
	static final long TRANSITION_MS = 220;
	private final PageGesture gesture;
	private ScrollView page;
	private ObjectAnimator pageMotion;
	private MainActivity activity;
	private boolean armed;
	private final int trigger;

	public PageHost(Context context, AttributeSet attrs) {
		super(context, attrs);
		gesture = new PageGesture(ViewConfiguration.get(context).getScaledTouchSlop());
		trigger = Ui.dp(context, 64);
	}

	void showPage(MainActivity activity, ScrollView[] pages, int selected, int direction) {
		ScrollView next = pages[selected];
		if (page == next) return;
		ScrollView previous = page;
		cancelGesture();
		this.activity = activity;
		page = next;
		if (pageMotion != null) {
			pageMotion.cancel();
			pageMotion = null;
		}
		// INVISIBLE pages keep their measured layout but cannot draw or receive
		// touches. Switching visibility no longer remeasures the page hierarchy.
		if (previous == null) {
			for (ScrollView candidate : pages) {
				candidate.setVisibility(candidate == next ? VISIBLE : INVISIBLE);
			}
		} else {
			previous.setVisibility(INVISIBLE);
			previous.animate().cancel();
			previous.setAlpha(1f);
			previous.setTranslationX(0f);
			previous.setTranslationY(0f);
			next.setVisibility(VISIBLE);
		}
		if (direction != 0 && ValueAnimator.areAnimatorsEnabled()) {
			int offset = Ui.dp(getContext(), 12) * direction;
			if (getLayoutDirection() == LAYOUT_DIRECTION_RTL) offset = -offset;
			next.setAlpha(0.82f);
			next.setTranslationX(offset);
			// Use a separate animator so a pull-to-refresh can still animate Y.
			pageMotion = ObjectAnimator.ofPropertyValuesHolder(next,
					PropertyValuesHolder.ofFloat(View.ALPHA, 1f),
					PropertyValuesHolder.ofFloat(View.TRANSLATION_X, 0f));
			pageMotion.setDuration(TRANSITION_MS);
			pageMotion.setInterpolator(Ui.EMPHASIZED);
			pageMotion.start();
		}
	}

	private void cancelGesture() {
		if (gesture.end() == PageGesture.Mode.PULL) activity.finishPull(page, false);
		armed = false;
	}

	@Override public boolean onInterceptTouchEvent(MotionEvent event) {
		if (page == null) return false;
		switch (event.getActionMasked()) {
			case MotionEvent.ACTION_DOWN:
				cancelGesture();
				gesture.begin(event.getX(), event.getY(), !page.canScrollVertically(-1));
				break;
			case MotionEvent.ACTION_MOVE:
				if (event.getPointerCount() != 1) {
					cancelGesture();
					break;
				}
				PageGesture.Mode mode = gesture.move(event.getX(), event.getY(),
						!page.canScrollVertically(-1));
				// The intercepting MOVE only cancels the child. Draw this first frame here.
				if (mode == PageGesture.Mode.PULL) updatePull(event.getY());
				return mode == PageGesture.Mode.PULL || mode == PageGesture.Mode.SWIPE;
			default:
				cancelGesture();
		}
		return false;
	}

	private void updatePull(float y) {
		float distance = gesture.pull(y);
		if (distance > trigger && !armed) performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
		armed = distance > trigger;
		activity.drawPull(page, distance, trigger);
	}

	@Override public boolean onTouchEvent(MotionEvent event) {
		if (page == null) return false;
		if (event.getPointerCount() != 1 || event.getActionMasked() == MotionEvent.ACTION_CANCEL) {
			cancelGesture();
			return true;
		}
		if (event.getActionMasked() == MotionEvent.ACTION_MOVE) {
			if (gesture.move(event.getX(), event.getY(), !page.canScrollVertically(-1)) == PageGesture.Mode.PULL)
				updatePull(event.getY());
		} else if (event.getActionMasked() == MotionEvent.ACTION_UP) {
			float threshold = Math.max(Ui.dp(getContext(), 56), getWidth() * 0.18f);
			int direction = gesture.swipe(event.getX(), threshold);
			boolean refresh = armed && gesture.pull(event.getY()) > trigger;
			if (gesture.end() == PageGesture.Mode.PULL) {
				activity.finishPull(page, refresh);
				armed = false;
			} else if (direction != 0) {
				activity.swipeTab(direction);
			}
		}
		return true;
	}
}
