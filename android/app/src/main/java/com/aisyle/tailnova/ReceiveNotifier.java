// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) 2026 paras-moharle

package com.aisyle.tailnova;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;

/**
 * Posts a Taildrop notification for newly delivered files.
 *
 * <p>The network core runs outside the app as root and starts this
 * invisible activity. A broadcast would sit in MIUI's frozen-process queue
 * when background restrictions are enabled; an explicit activity start wakes
 * the app immediately. Tapping the notification opens the configured receive
 * folder with the user's chosen file manager.
 */
public class ReceiveNotifier extends android.app.Activity {

	private static final String CHANNEL = "taildrop";
	private static final String TAG = "taildrop";
	private static final int ID = 1;

	private static final String REVIEW = "com.aisyle.tailnova.RECEIVE_REVIEW";
	private static final String ACTION = "com.aisyle.tailnova.RECEIVED";

	@Override
	protected void onCreate(Bundle saved) {
		super.onCreate(saved);
		Intent intent = getIntent();
		if (intent != null && (ACTION.equals(intent.getAction()) || REVIEW.equals(intent.getAction()))) {
			post(getApplicationContext(), REVIEW.equals(intent.getAction()));
		}
		if (android.os.Build.VERSION.SDK_INT >= 34) {
			overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, 0, 0);
			finish();
		} else {
			finishWithoutLegacyAnimation();
		}
	}

	@SuppressWarnings("deprecation") // API 26–33 lack overrideActivityTransition.
	private void finishWithoutLegacyAnimation() {
		finish();
		overridePendingTransition(0, 0);
	}

	private static void post(Context ctx, boolean review) {
		ctx = AppLanguage.localized(ctx);
		NotificationManager nm =
				(NotificationManager) ctx.getSystemService(Context.NOTIFICATION_SERVICE);
		if (nm == null) {
			return;
		}

		NotificationChannel channel = new NotificationChannel(CHANNEL,
				ctx.getString(R.string.taildrop_channel), NotificationManager.IMPORTANCE_HIGH);
		channel.setDescription(ctx.getString(R.string.taildrop_channel_desc));
		channel.enableVibration(true);
		nm.createNotificationChannel(channel);

		Intent open = new Intent(ctx, MainActivity.class).setAction("com.aisyle.tailnova.OPEN_INBOX");
		open.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
		PendingIntent pi = PendingIntent.getActivity(ctx, 0, open,
				PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);

		Notification.Builder b = new Notification.Builder(ctx, CHANNEL)
				.setSmallIcon(R.drawable.ic_folder)
				.setContentTitle(ctx.getString(review ? R.string.taildrop_review : R.string.taildrop_title))
				.setAutoCancel(true)
				.setContentIntent(pi);

		// Reuse one tag/id so a later delivery replaces the previous alert.
		nm.notify(TAG, ID, b.build());
	}
}
