// SPDX-License-Identifier: BSD-3-Clause
package com.paras.tailbridge;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Process;
import android.provider.DocumentsContract;

import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** Resolves a Taildrop directory only to an installed system file browser. */
final class ReceiveFolderOpener {
	private ReceiveFolderOpener() {}

	static Intent systemIntent(Context context, boolean allowWrite) {
		Uri directory = TailscaleDocuments.rootUri();
		int flags = Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_GRANT_READ_URI_PERMISSION;
		String saved = Store.receiveUri(context);
		if (saved != null) {
			try {
				Uri uri = Uri.parse(saved);
				if ("content".equals(uri.getScheme()) && DocumentsContract.isTreeUri(uri)) {
					// The directory browser expects a document ID, not a bare tree URI.
					Uri document = DocumentsContract.buildDocumentUriUsingTree(uri,
							DocumentsContract.getTreeDocumentId(uri));
					if (canGrant(context, document, Intent.FLAG_GRANT_READ_URI_PERMISSION)) {
						directory = document;
						if (allowWrite && canGrant(context, document, Intent.FLAG_GRANT_WRITE_URI_PERMISSION)) {
							flags |= Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
						}
					}
				}
			} catch (IllegalArgumentException | SecurityException ignored) {
				// Unavailable saved grant: the app's read-only provider still points at
				// the configured receive directory, including when it isn't the default.
			}
		}
		Intent view = new Intent(Intent.ACTION_VIEW)
				.setDataAndType(directory, DocumentsContract.Document.MIME_TYPE_DIR)
				.addFlags(flags);
		PackageManager pm = context.getPackageManager();
		try {
			int options = PackageManager.MATCH_DEFAULT_ONLY | PackageManager.MATCH_SYSTEM_ONLY;
			List<ResolveInfo> viewers = pm.queryIntentActivities(view, options);
			if (viewers.isEmpty()) return null;
			for (String name : new String[]{"com.google.android.documentsui", "com.android.documentsui"}) {
				for (ResolveInfo candidate : viewers) {
					if (exported(candidate) && name.equals(candidate.activityInfo.packageName)) {
						return explicit(view, candidate);
					}
				}
			}

			// OEM alternatives must also identify themselves as Files or as the
			// system folder picker. A directory/wildcard VIEW filter alone is not
			// evidence that a preinstalled mail or cloud app is a file manager.
			Set<String> systemBrowsers = new HashSet<>();
			for (ResolveInfo candidate : pm.queryIntentActivities(
					new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_APP_FILES),
					PackageManager.MATCH_SYSTEM_ONLY)) {
				if (exported(candidate)) systemBrowsers.add(candidate.activityInfo.packageName);
			}
			for (ResolveInfo candidate : pm.queryIntentActivities(
					new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), options)) {
				if (exported(candidate)) systemBrowsers.add(candidate.activityInfo.packageName);
			}
			for (ResolveInfo candidate : viewers) {
				if (exported(candidate) && systemBrowsers.contains(candidate.activityInfo.packageName)) {
					return explicit(view, candidate);
				}
			}
		} catch (SecurityException ignored) {
			// Do not fall back to an implicit intent or grant access to another app.
		}
		return null;
	}

	private static boolean canGrant(Context context, Uri uri, int flags) {
		return context.checkUriPermission(uri, Process.myPid(), Process.myUid(), flags)
				== PackageManager.PERMISSION_GRANTED;
	}

	private static boolean exported(ResolveInfo info) {
		ActivityInfo activity = info.activityInfo;
		return activity != null && activity.exported && activity.enabled;
	}

	private static Intent explicit(Intent view, ResolveInfo target) {
		ActivityInfo activity = target.activityInfo;
		return view.setComponent(new ComponentName(activity.packageName, activity.name));
	}
}
