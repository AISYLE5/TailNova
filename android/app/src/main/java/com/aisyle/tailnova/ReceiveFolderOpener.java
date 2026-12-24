// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

import android.content.ClipData;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Process;
import android.provider.DocumentsContract;

import java.util.LinkedHashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/**
 * Open the receive folder in the chosen file manager, using the system picker
 * when the chosen app does not expose a supported folder selection activity.
 *
 * <p>The system file manager is the default. Other apps come from the
 * document-picker intent and are only started explicitly after the user
 * selects them.
 */
final class ReceiveFolderOpener {
	private ReceiveFolderOpener() {}

	private static final String PICKER = "picker:";
	private static final String MATERIAL_FILES = "me.zhanghai.android.files";
	private static final String ABSOLUTE_PATH = "org.openintents.extra.ABSOLUTE_PATH";

	static String label(Context context) {
		String name = Store.folderViewer(context);
		if (name.isEmpty()) return context.getString(R.string.folder_system);
		ComponentName component = target(name);
		if (component != null) {
			try {
				PackageManager pm = context.getPackageManager();
				String app = pm.getActivityInfo(component, 0).applicationInfo.loadLabel(pm).toString();
				return context.getString(R.string.folder_picker, app);
			} catch (PackageManager.NameNotFoundException ignored) {}
		}
		return context.getString(R.string.folder_unavailable);
	}

	private static Intent directoryIntent(Context context, boolean system) {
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
						if (system && canGrant(context, document, Intent.FLAG_GRANT_WRITE_URI_PERMISSION)) {
							flags |= Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
						}
					}
				}
			} catch (IllegalArgumentException | SecurityException ignored) {
				// Unavailable saved grant: the app's read-only provider still points at
				// the configured receive directory, including when it isn't the default.
			}
		}
		Intent view = new Intent(Intent.ACTION_VIEW).addFlags(flags);
		if (!system) {
			// A document-only grant cannot list children. Limit the temporary grant to this tree.
			String id = DocumentsContract.getDocumentId(directory);
			Uri tree = DocumentsContract.buildTreeDocumentUri(directory.getAuthority(), id);
			directory = DocumentsContract.buildDocumentUriUsingTree(tree, id);
			view.setClipData(ClipData.newRawUri(null, tree));
			view.addFlags(Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
		}
		return view.setDataAndType(directory, DocumentsContract.Document.MIME_TYPE_DIR);
	}

	private static String component(ResolveInfo info) {
		return new ComponentName(info.activityInfo.packageName, info.activityInfo.name).flattenToString();
	}

	private static ComponentName target(String key) {
		return ComponentName.unflattenFromString(key.startsWith(PICKER) ? key.substring(PICKER.length()) : key);
	}

	private static Intent pickerIntent() {
		return new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
	}

	static LinkedHashMap<String, String> choices(Context context) {
		PackageManager pm = context.getPackageManager();
		LinkedHashMap<String, String> apps = new LinkedHashMap<>();
		apps.put("", context.getString(R.string.folder_system));
		Set<String> seen = new HashSet<>();
		for (ResolveInfo info : pm.queryIntentActivities(pickerIntent(), PackageManager.MATCH_DEFAULT_ONLY)) {
			String pkg = info.activityInfo.packageName;
			if (!exported(info) || isDocumentsUi(pkg) || !seen.add(pkg)) continue;
			apps.put(PICKER + component(info), context.getString(R.string.folder_picker,
					info.activityInfo.applicationInfo.loadLabel(pm)));
		}
		return apps;
	}

	private static boolean isDocumentsUi(String pkg) {
		return "com.google.android.documentsui".equals(pkg) || "com.android.documentsui".equals(pkg);
	}

	static Intent openIntent(Context context) {
		String selected = Store.folderViewer(context);
		if (!selected.isEmpty()) {
			ComponentName target = target(selected);
			if (!available(context, target)) return null;
			if (MATERIAL_FILES.equals(target.getPackageName())) {
				// Its file-list activity supports an absolute filesystem path. A SAF
				// content URI used as INITIAL_URI instead enters an unsupported directory
				// filesystem, and OPEN_DOCUMENT would show the file picker, not the browser.
				return new Intent(Intent.ACTION_VIEW)
						.setType(DocumentsContract.Document.MIME_TYPE_DIR)
						.setComponent(target)
						.putExtra(ABSOLUTE_PATH, Store.receiveDir(context).getAbsolutePath())
						.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
			}
			if (MT_MANAGER.equals(target.getPackageName())) {
				Intent browser = mtManagerIntent(context, target.getPackageName());
				if (browser != null) return browser;
			}
			Intent view = directoryIntent(context, false);
			Intent picker = pickerIntent().putExtra(DocumentsContract.EXTRA_INITIAL_URI, view.getData());
			picker.setClipData(view.getClipData());
			picker.addFlags(view.getFlags() & ~Intent.FLAG_ACTIVITY_NEW_TASK);
			return picker.setComponent(target);
		}
		Intent view = directoryIntent(context, true);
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

	private static final String MT_MANAGER = "bin.mt.plus";

	/**
	 * MT Manager's document picker is for choosing files; its main activity
	 * with a directory URI is the actual file browser, with image thumbnails
	 * and file opening. MT reads the path from a file URI.
	 */
	private static Intent mtManagerIntent(Context context, String pkg) {
		ComponentName main = new ComponentName(pkg, "bin.mt.plus.Main");
		if (!available(context, main)) return null;
		android.os.StrictMode.setVmPolicy(new android.os.StrictMode.VmPolicy.Builder().build());
		Intent view = new Intent(Intent.ACTION_VIEW);
		view.setDataAndType(Uri.fromFile(Store.receiveDir(context)),
				DocumentsContract.Document.MIME_TYPE_DIR);
		view.setComponent(main);
		view.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
		return view;
	}

	/** Choose a real local directory; Material Files is a viewer, not a SAF tree picker. */
	static Intent pickIntent(Context context) {
		Intent tree = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
				.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION
						| Intent.FLAG_GRANT_WRITE_URI_PERMISSION
						| Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
						| Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);
		String selected = Store.folderViewer(context);
		if (selected.isEmpty()) return tree;
		if (!selected.startsWith(PICKER)) return null;
		ComponentName target = target(selected);
		if (target != null && MATERIAL_FILES.equals(target.getPackageName())) {
			// Material Files does not declare ACTION_OPEN_DOCUMENT_TREE. Android 13+
			// rejects that external intent; use the normal system directory picker.
			return tree.putExtra(Intent.EXTRA_LOCAL_ONLY, true);
		}
		return available(context, target) ? tree.setComponent(target) : null;
	}

	/**
	 * The selected folder from a third-party picker. Such pickers return the
	 * chosen local directory as a {@code path} extra instead of a SAF tree.
	 */
	static String pickedPath(Intent data) {
		if (data == null || data.getExtras() == null) return null;
		Object path = data.getExtras().get("path");
		return path instanceof String ? (String) path : null;
	}

	private static boolean available(Context context, ComponentName component) {
		if (component == null) return false;
		try {
			ActivityInfo info = context.getPackageManager().getActivityInfo(component, 0);
			return info.exported && info.enabled;
		} catch (PackageManager.NameNotFoundException e) {
			return false;
		}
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
