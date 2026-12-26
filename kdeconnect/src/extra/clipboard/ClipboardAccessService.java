/*
 * SPDX-License-Identifier: Apache-2.0
 */

package extra.clipboard;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.util.Slog;

import com.android.internal.util.function.QuadFunction;
import com.android.internal.util.function.TriFunction;
import com.android.server.LocalServices;
import com.android.server.SystemService;
import com.android.server.pm.permission.PermissionManagerServiceInternal;
import com.android.server.pm.permission.PermissionManagerServiceInternal.CheckPermissionDelegate;

/**
 * Lets KDE Connect read the clipboard while it is in the background.
 *
 * Android has a permission for that, but only gives it to apps with its own
 * signature. This service answers Android's question for this one permission and
 * this one app with yes, and leaves everything else to Android. No other app can
 * pose as KDE Connect, because it is preinstalled.
 *
 * Android starts it, see config_deviceSpecificSystemServices in services/overlay.
 */
public final class ClipboardAccessService extends SystemService {
    private static final String TAG = "ClipboardAccess";
    private static final String APP = "org.kde.kdeconnect_tp";
    private static final String PERMISSION = Manifest.permission.READ_CLIPBOARD_IN_BACKGROUND;

    public ClipboardAccessService(Context context) {
        super(context);
    }

    @Override
    public void onStart() {
        LocalServices.getService(PermissionManagerServiceInternal.class)
                .setCheckPermissionDelegate(new Delegate());
        Slog.i(TAG, APP + " may read the clipboard in the background");
    }

    // Android asks this for every permission of every app.
    private static final class Delegate implements CheckPermissionDelegate {
        @Override
        public int checkPermission(String packageName, String permissionName, String deviceId,
                int userId, QuadFunction<String, String, String, Integer, Integer> android) {
            if (PERMISSION.equals(permissionName) && APP.equals(packageName)) {
                return PackageManager.PERMISSION_GRANTED;
            }
            return android.apply(packageName, permissionName, deviceId, userId);
        }

        @Override
        public int checkUidPermission(int uid, String permissionName, String deviceId,
                TriFunction<Integer, String, String, Integer> android) {
            return android.apply(uid, permissionName, deviceId);
        }
    }
}
