/*
 * SPDX-License-Identifier: Apache-2.0
 */

package extra.root;

import android.app.ActivityManager;
import android.app.ActivityManager.RunningAppProcessInfo;
import android.app.IProcessObserver;
import android.content.Context;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.MessageQueue.OnFileDescriptorEventListener;
import android.os.Process;
import android.util.ArrayMap;
import android.util.PackageUtils;
import android.util.Slog;

import com.android.server.SystemService;

import java.io.IOException;
import java.util.HexFormat;
import java.util.List;
import java.util.Map;

/**
 * Tells the root process when an app from EXTRA_ROOT_APPS starts, so that this app gets
 * "su". See extra_root.cpp.
 *
 * Android starts this service, see services/Android.bp.
 */
public final class RootAppsService extends SystemService {
    private static final String TAG = "RootApps";

    private static final long FIRST_DELAY = 1000;
    private static final long LAST_DELAY = 5 * 60 * 1000;

    // The certificates that each app may have, as SHA-256
    private final Map<String, String[]> mApps = new ArrayMap<>();

    // Everything except for the messages of the activity manager runs on its thread.
    private Handler mHandler;
    private LocalSocket mSocket;

    public RootAppsService(Context context) {
        super(context);
    }

    @Override
    public void onStart() {
        // The build has checked the list, see apps.sh.
        for (String app : Apps.LIST) {
            final int colon = app.indexOf(':');
            mApps.put(app.substring(0, colon), app.substring(colon + 1).split(","));
        }
    }

    @Override
    public void onBootPhase(int phase) {
        if (phase == PHASE_ACTIVITY_MANAGER_READY) {
            attempt("Watch for " + String.join(", ", mApps.keySet()), this::watch);
        }
    }

    private void watch() throws Exception {
        final HandlerThread thread = new HandlerThread(TAG, Process.THREAD_PRIORITY_FOREGROUND);
        thread.start();
        mHandler = new Handler(thread.getLooper());
        ActivityManager.getService().registerProcessObserver(new IProcessObserver.Stub() {
            @Override
            public void onProcessStarted(int pid, int processUid, int packageUid,
                    String packageName, String processName) {
                // The activity manager waits for the end of this.
                if (mApps.containsKey(packageName)) {
                    post(0, () -> tell(pid, processUid, packageName));
                }
            }

            @Override
            public void onForegroundActivitiesChanged(int pid, int uid, boolean foreground) {}

            @Override
            public void onForegroundServicesChanged(int pid, int uid, int types) {}

            @Override
            public void onProcessDied(int pid, int uid) {}
        });
        post(0, () -> connect(FIRST_DELAY));
    }

    /** Connects to the root process and tells it which of the apps already run. */
    private void connect(long delay) throws Exception {
        final LocalSocket socket = new LocalSocket(LocalSocket.SOCKET_SEQPACKET);
        try {
            socket.connect(new LocalSocketAddress("extra_root",
                    LocalSocketAddress.Namespace.RESERVED));
        } catch (IOException e) {
            Slog.w(TAG, "The root process does not run yet: " + e.getMessage());
            reconnect(socket, delay, Math.min(2 * delay, LAST_DELAY));
            return;
        }

        // The root process never answers, so this is its end. Then init starts it again.
        mHandler.getLooper().getQueue().addOnFileDescriptorEventListener(
                socket.getFileDescriptor(), OnFileDescriptorEventListener.EVENT_INPUT,
                (descriptor, events) -> {
                    mSocket = null;
                    reconnect(socket, FIRST_DELAY, FIRST_DELAY);
                    return 0;
                });
        mSocket = socket;

        final List<RunningAppProcessInfo> processes =
                ActivityManager.getService().getRunningAppProcesses();
        if (processes == null) return;
        for (RunningAppProcessInfo process : processes) {
            for (String name : process.pkgList) {
                if (mApps.containsKey(name)) tell(process.pid, process.uid, name);
            }
        }
    }

    private void reconnect(LocalSocket old, long delay, long nextDelay) {
        post(delay, () -> {
            old.close();
            connect(nextDelay);
        });
    }

    private void tell(int pid, int uid, String name) throws Exception {
        // Without a connection, connect() does it later.
        if (mSocket != null && mayUseRoot(uid, name)) {
            mSocket.getOutputStream().write((pid + " " + uid + " " + name).getBytes());
        }
    }

    private boolean mayUseRoot(int uid, String name) {
        final PackageManager packages = getContext().getPackageManager();
        try {
            // Only for the main user, and not for processes that the app isolates from itself
            if (packages.getPackageUid(name, 0) != uid) return false;

            for (String certificate : mApps.get(name)) {
                if (packages.hasSigningCertificate(name, HexFormat.of().parseHex(certificate),
                        PackageManager.CERT_INPUT_SHA256)) {
                    return true;
                }
            }
            final Signature signature = packages
                    .getPackageInfo(name, PackageManager.GET_SIGNING_CERTIFICATES)
                    .signingInfo.getApkContentsSigners()[0];
            Slog.w(TAG, name + " does not get su, because its certificate is "
                    + PackageUtils.computeSha256Digest(signature.toByteArray()).toLowerCase());
        } catch (PackageManager.NameNotFoundException e) {
            // Only another user has the app
        }
        return false;
    }

    private interface Action {
        void run() throws Exception;
    }

    private void post(long delay, Action action) {
        mHandler.postDelayed(() -> attempt(null, action), delay);
    }

    // Android has to keep running in any case.
    private static void attempt(String what, Action action) {
        try {
            action.run();
            if (what != null) Slog.i(TAG, what);
        } catch (Exception e) {
            Slog.e(TAG, what != null ? what + ": failed" : "Failed", e);
        }
    }
}
