/*
 * SPDX-License-Identifier: Apache-2.0
 */

package extra.screenshots;

import android.content.ContentResolver;
import android.content.Context;
import android.database.ContentObserver;
import android.os.Binder;
import android.os.Handler;
import android.os.Parcel;
import android.os.RemoteException;
import android.os.ServiceManager;
import android.os.UserHandle;
import android.provider.Settings;
import android.util.Slog;

import com.android.server.SystemService;
import com.android.server.UiThread;
import com.android.server.wm.WindowManagerService;

import java.lang.reflect.Field;

/**
 * Allows screenshots and recordings of the screen in all apps, and keeps the apps
 * from noticing them.
 *
 * Android starts this service, see config_deviceSpecificSystemServices in
 * services/overlay.
 */
public final class ScreenshotService extends SystemService {
    private static final String TAG = "Screenshots";

    private final WindowManagerService mWindowManager =
            (WindowManagerService) ServiceManager.getService(Context.WINDOW_SERVICE);

    public ScreenshotService(Context context) {
        super(context);
    }

    @Override
    public void onStart() {
        attempt("Hide screenshots", this::hideScreenshots);
        attempt("Hide recordings", this::hideRecordings);
    }

    @Override
    public void onBootPhase(int phase) {
        // The window manager has read its settings now, or will have on this thread.
        if (phase == PHASE_ACTIVITY_MANAGER_READY) {
            final Handler handler = UiThread.getHandler();
            handler.post(() -> attempt("Watch the setting", () -> watchSetting(handler)));
        }
    }

    /**
     * An app that wants to know of screenshots registers its activity with the
     * activity service. All apps get a stand-in for this service, which ignores that
     * and passes on everything else.
     */
    private void hideScreenshots() {
        final Binder service = (Binder) ServiceManager.getService(Context.ACTIVITY_TASK_SERVICE);
        publishBinderService(Context.ACTIVITY_TASK_SERVICE,
                new StandIn(service, "registerScreenCaptureObserver"));
    }

    /**
     * An app that wants to know of recordings asks the window manager, which starts to
     * watch for them when the first app does so. If it believes that it already
     * watches, it never starts, and tells the apps that nobody records them.
     */
    private void hideRecordings() throws ReflectiveOperationException {
        final Object controller =
                getField(mWindowManager, "mScreenRecordingCallbackController").get(mWindowManager);
        getField(controller, "mWatcherCallbackRegistered").setBoolean(controller, true);
    }

    /**
     * Android can ignore that windows are secure (FLAG_SECURE). It has a setting for
     * that, which it only follows in builds for debugging (ro.debuggable). This does
     * the same in all builds, and without the setting too.
     */
    private void ignoreSecureWindows(boolean ignore) throws ReflectiveOperationException {
        getField(mWindowManager, "mDisableSecureWindows").setBoolean(mWindowManager, ignore);
        mWindowManager.refreshScreenCaptureDisabled();
    }

    private void watchSetting(Handler handler) {
        final String name = Settings.Secure.DISABLE_SECURE_WINDOWS;
        final ContentResolver resolver = getContext().getContentResolver();
        final ContentObserver observer = new ContentObserver(handler) {
            @Override
            public void onChange(boolean selfChange) {
                final boolean ignore = Settings.Secure.getIntForUser(resolver, name, 1,
                        UserHandle.USER_SYSTEM) != 0;
                attempt(ignore ? "Ignore secure windows" : "Respect secure windows",
                        () -> ignoreSecureWindows(ignore));
            }
        };
        resolver.registerContentObserver(Settings.Secure.getUriFor(name), false, observer,
                UserHandle.USER_SYSTEM);
        observer.onChange(true);
    }

    private static Field getField(Object object, String name) throws ReflectiveOperationException {
        final Field field = object.getClass().getDeclaredField(name);
        field.setAccessible(true);
        return field;
    }

    private interface Action {
        void run() throws Exception;
    }

    // Android has to start in any case.
    private static void attempt(String what, Action action) {
        try {
            action.run();
            Slog.i(TAG, what);
        } catch (Exception e) {
            Slog.e(TAG, what + ": failed", e);
        }
    }

    /** Takes the place of a service and ignores all calls of one method. */
    private static final class StandIn extends Binder {
        private final Binder mService;
        private final int mIgnored;

        StandIn(Binder service, String ignored) {
            mService = service;
            mIgnored = findCode(service, ignored);

            // Android's own calls in this process go straight to the service.
            final String descriptor = service.getInterfaceDescriptor();
            attachInterface(service.queryLocalInterface(descriptor), descriptor);
        }

        private static int findCode(Binder service, String method) {
            for (int code = FIRST_CALL_TRANSACTION;; code++) {
                final String name = service.getTransactionName(code);
                if (name == null) throw new IllegalArgumentException("There is no " + method);
                if (name.equals(method)) return code;
            }
        }

        @Override
        protected boolean onTransact(int code, Parcel data, Parcel reply, int flags)
                throws RemoteException {
            if (code != mIgnored) return mService.transact(code, data, reply, flags);
            if (reply != null) reply.writeNoException();
            return true;
        }
    }
}
