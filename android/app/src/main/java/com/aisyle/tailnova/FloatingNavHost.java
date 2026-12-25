// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.animation.ValueAnimator;
import android.content.Context;
import android.util.AttributeSet;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.widget.FrameLayout;

/** A fixed floating capsule. Only its selection lens follows the finger. */
public final class FloatingNavHost extends FrameLayout {
	interface Listener {
		void preview(int index);
		void select(int index);
	}

	private final NavPosition gesture;
	private final int maxWidth, escape;
	private ViewGroup items;
	private View lens;
	private Listener listener;
	private int selected, preview = -1;

	public FloatingNavHost(Context context, AttributeSet attrs) {
		super(context, attrs);
		gesture = new NavPosition(ViewConfiguration.get(context).getScaledTouchSlop());
		maxWidth = Ui.dp(context, 320);
		escape = Ui.dp(context, 28);
	}

	@Override protected void onFinishInflate() {
		super.onFinishInflate();
		items = findViewById(R.id.navItems);
		lens = findViewById(R.id.navIndicator);
	}

	void setListener(Listener listener) {
		this.listener = listener;
	}

	@Override protected void onMeasure(int widthSpec, int heightSpec) {
		int width = Math.min(maxWidth, MeasureSpec.getSize(widthSpec));
		super.onMeasure(MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY), heightSpec);
		int slot = items.getMeasuredWidth() / items.getChildCount();
		lens.measure(MeasureSpec.makeMeasureSpec(slot, MeasureSpec.EXACTLY),
				MeasureSpec.makeMeasureSpec(items.getMeasuredHeight(), MeasureSpec.EXACTLY));
	}

	@Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
		super.onLayout(changed, l, t, r, b);
		if (changed || lens.getVisibility() != VISIBLE) {
			if (gesture.dragging) finish(true);
			select(selected, false);
		}
	}

	void select(int index, boolean animate) {
		selected = index;
		View tab = items.getChildAt(index);
		if (tab == null || tab.getWidth() == 0 || lens.getWidth() == 0) return;
		float x = items.getLeft() + tab.getLeft() + (tab.getWidth() - lens.getWidth()) / 2f;
		lens.animate().cancel();
		lens.setVisibility(VISIBLE);
		if (animate && ValueAnimator.areAnimatorsEnabled()) {
			lens.animate().x(x).scaleX(1f).scaleY(1f).setDuration(PageHost.TRANSITION_MS)
					.setInterpolator(Ui.EMPHASIZED).start();
		} else {
			lens.setX(x);
			lens.setScaleX(1f);
			lens.setScaleY(1f);
		}
	}

	// Leave ordinary taps, keyboard focus and accessibility clicks to the tabs.
	@Override public boolean onInterceptTouchEvent(MotionEvent event) {
		switch (event.getActionMasked()) {
			case MotionEvent.ACTION_DOWN:
				gesture.begin(event.getX(), event.getY());
				break;
			case MotionEvent.ACTION_MOVE:
				if (listener != null && gesture.move(event.getX(), event.getY())) {
					lens.animate().cancel();
					preview = selected;
					track(event);
					return true;
				}
				break;
			case MotionEvent.ACTION_CANCEL:
			case MotionEvent.ACTION_UP:
			case MotionEvent.ACTION_POINTER_DOWN:
				gesture.end(true, -1);
				break;
		}
		return false;
	}

	@Override public boolean onTouchEvent(MotionEvent event) {
		if (!gesture.dragging) return super.onTouchEvent(event);
		switch (event.getActionMasked()) {
			case MotionEvent.ACTION_MOVE:
				track(event);
				break;
			case MotionEvent.ACTION_UP:
				track(event);
				finish(false);
				break;
			case MotionEvent.ACTION_POINTER_DOWN:
			case MotionEvent.ACTION_CANCEL:
				finish(true);
				break;
		}
		return true;
	}

	private void track(MotionEvent event) {
		if (event.getY() < -escape || event.getY() > getHeight() + escape) {
			if (preview != -1) {
				preview = -1;
				listener.preview(selected);
				select(selected, true);
			}
			return;
		}
		float x = event.getX() - items.getLeft();
		int width = items.getWidth(), count = items.getChildCount();
		int index = NavPosition.index(x, width, count, items.getLayoutDirection() == LAYOUT_DIRECTION_RTL);
		if (!items.getChildAt(index).isEnabled()) {
			if (preview != -1) {
				preview = -1;
				listener.preview(selected);
				select(selected, true);
			}
			return;
		}
		float center = NavPosition.center(x, width, count);
		float stretch = Math.min(1f, Math.abs(center - (lens.getX() - items.getLeft()
				+ lens.getWidth() / 2f)) / lens.getWidth());
		lens.animate().cancel();
		lens.setX(items.getLeft() + center - lens.getWidth() / 2f);
		lens.setScaleX(1.06f + stretch * 0.12f);
		lens.setScaleY(1.06f);
		if (preview != index) {
			preview = index;
			listener.preview(index);
			performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK);
		}
	}

	private void finish(boolean cancel) {
		int target = gesture.end(cancel, preview);
		preview = -1;
		if (target >= 0 && target != selected) {
			listener.select(target);
		} else {
			listener.preview(selected);
			select(selected, true);
		}
	}
}
