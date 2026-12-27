package io.picotrackers.motionbridge;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;

import java.io.IOException;

public final class BridgeService extends Service {
    static final String START = "io.picotrackers.motionbridge.START";
    static final String STOP = "io.picotrackers.motionbridge.STOP";
    private static final String CHANNEL = "motion_bridge";
    private static final int NOTIFICATION = 47982;
    static volatile Snapshot current = Snapshot.idle();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private Worker worker;
    private Thread presence;
    private PowerManager.WakeLock wake;
    private static volatile long standbyUntil;

    static final class Snapshot {
        final int stage, state, result, joints, objects, physical, hz, tracking, message, poseHz;
        final boolean head, pc;

        Snapshot(int stage, int state, int result, int joints, int objects, int physical,
                 boolean head, boolean pc, int hz, int tracking, int message, int poseHz) {
            this.stage = stage;
            this.state = state;
            this.result = result;
            this.joints = joints;
            this.objects = objects;
            this.physical = physical;
            this.head = head;
            this.pc = pc;
            this.hz = hz;
            this.tracking = tracking;
            this.message = message;
            this.poseHz = poseHz;
        }

        static Snapshot idle() { return state(-1, 0); }
        static Snapshot state(int stage, int result) {
            return new Snapshot(stage, 0, result, 0, 0, -1, false, false, 0, 0, -1, 0);
        }

        int headline() {
            switch (stage) {
                case -1: return R.string.stage_stopped;
                case 0: return R.string.stage_loading;
                case 1: return R.string.stage_load_failed;
                case 2: return R.string.stage_extension_missing;
                case 3: return R.string.stage_instance_failed;
                case 4: return R.string.stage_runtime_wait;
                case 5: return result == -9 ? R.string.stage_headless_missing : R.string.stage_headless_wait;
                case 6: return R.string.stage_space_failed;
                case 7:
                    return R.string.stage_session_wait;
                case 8:
                    switch (tracking) {
                        case 1: return R.string.tracking_unsupported;
                        case 2: return R.string.tracking_error;
                        case 3:
                            return message == 2 ? R.string.tracking_count : R.string.tracking_calibrate;
                        case 4: return R.string.tracking_body;
                        case 6: return message == 4 ? R.string.tracking_invisible : R.string.tracking_pose_wait;
                        case 7: return R.string.tracking_object_wait;
                        case 8: return R.string.tracking_objects;
                        case 9: return R.string.tracking_objects_unsupported;
                        default: return R.string.tracking_wait;
                    }
                case 9: return R.string.stage_reconnect;
                case 10: return R.string.stage_connection_required;
                case 11: return R.string.stage_component_failed;
                case 12: return R.string.stage_overlay_start;
                case 13: return R.string.stage_overlay_wait;
                default: return R.string.stage_wait;
            }
        }
    }

    @Override public void onCreate() {
        super.onCreate();
        NotificationManager manager = getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel(CHANNEL, "PICO Motion Bridge", NotificationManager.IMPORTANCE_LOW));
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    private void setWanted(boolean wanted) {
        getSharedPreferences("service", MODE_PRIVATE).edit().putBoolean("wanted", wanted).apply();
    }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent != null && STOP.equals(intent.getAction())) {
            setWanted(false);
            stopPresence();
            current = Snapshot.idle();
            if (worker != null) worker.interrupt();
            else stopSelf();
            return START_NOT_STICKY;
        }
        if (worker != null) return START_STICKY;
        if (intent == null && !getSharedPreferences("service", MODE_PRIVATE).getBoolean("wanted", false)) {
            stopSelf();
            return START_NOT_STICKY;
        }
        Context language = AppLanguage.localize(this);
        startForeground(NOTIFICATION, notification(language, language.getString(R.string.notification_start)));
        ComputerConnection connection = ComputerConnection.load(this);
        if (connection == null) {
            current = Snapshot.state(10, 0);
            setWanted(false);
            stopSelf();
            return START_NOT_STICKY;
        }
        setWanted(true);
        wake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,
                "PicoMotionBridge:capture");
        wake.setReferenceCounted(false);
        wake.acquire();
        current = Snapshot.state(0, 0);
        worker = new Worker(connection);
        alive = true;
        worker.start();
        presence = new Thread(() -> watchPresence(connection), "PicoPcPresence");
        presence.start();
        return START_STICKY;
    }

    @Override public void onDestroy() {
        stopPresence();
        if (worker != null) {
            worker.interrupt();
            current = Snapshot.idle();
        }
        worker = null;
        alive = false;
        if (wake != null && wake.isHeld()) wake.release();
        stopForeground(true);
        super.onDestroy();
    }

    private Notification notification(Context language, String summary) {
        int flags = PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE;
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), flags);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, BridgeService.class).setAction(STOP), flags);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.bridge_icon)
                .setContentTitle("PICO Motion Bridge").setContentText(summary).setOnlyAlertOnce(true)
                .setContentIntent(open).setOngoing(true).addAction(new Notification.Action.Builder(
                        null, language.getString(R.string.notification_stop), stop).build()).build();
    }

    static boolean active() { return alive; }
    private static volatile boolean alive;

    static void selectComputer(boolean standby) {
        standbyUntil = standby ? SystemClock.elapsedRealtime() + 5000 : 0;
    }

    static boolean waitingForSteamVr() {
        return alive && !current.pc && SystemClock.elapsedRealtime() < standbyUntil;
    }

    private void stopPresence() {
        if (presence != null) presence.interrupt();
        presence = null;
        standbyUntil = 0;
    }

    private void watchPresence(ComputerConnection connection) {
        Thread thread = Thread.currentThread();
        while (!thread.isInterrupted()) {
            boolean standby = false;
            if (!current.pc) {
                try {
                    standby = PcDiscovery.standby(connection);
                } catch (IOException | SecurityException ignored) {
                    // A disconnected PC or blocked local network is shown as unconfirmed.
                }
            }
            if (thread.isInterrupted()) return;
            selectComputer(standby);
            try {
                Thread.sleep(2000);
            } catch (InterruptedException stopped) {
                return;
            }
        }
    }

    final class Worker extends Thread {
        private final ComputerConnection connection;
        private String previousNotice = "";
        private int languageSelection = -1;
        private Context notificationLanguage;
        Worker(ComputerConnection connection) {
            super("PicoOpenXR");
            this.connection = connection;
        }

        @Override public void run() {
            try {
                System.loadLibrary("motion_bridge");
                nativeRun(getApplicationContext(), connection.address, connection.port);
            } catch (UnsatisfiedLinkError | RuntimeException error) {
                android.util.Log.e("PicoMotionBridge", "Tracker worker failed", error);
                if (!isInterrupted()) current = Snapshot.state(11, 0);
            } finally {
                handler.post(() -> {
                    if (worker == this) {
                        worker = null;
                        alive = false;
                        setWanted(false);
                        stopSelf();
                    }
                });
            }
        }

        @SuppressWarnings("unused") private boolean keepGoing() { return !isInterrupted(); }

        @SuppressWarnings("unused") private void report(int stage, int state, int result, int joints, int objects,
                                                        int physical, boolean head, boolean pc, int hz,
                                                        int tracking, int message, int poseHz) {
            if (isInterrupted()) return;
            Snapshot value = new Snapshot(stage, state, result, joints, objects, physical,
                    head, pc, hz, tracking, message, poseHz);
            current = value;
            int selection = AppLanguage.selection(BridgeService.this);
            if (selection != languageSelection) {
                languageSelection = selection;
                notificationLanguage = AppLanguage.localize(BridgeService.this);
            }
            Context language = notificationLanguage;
            String notice = waitingForSteamVr() ? language.getString(R.string.pc_standby) :
                    language.getString(value.headline()) +
                            (pc ? " · " + language.getString(R.string.notification_pc_received) : "");
            String status = notice + " (XR " + state + ", result " + result + ", tracking " + tracking +
                    ", joints " + joints + ", objects " + objects + ", head " + head + ")";
            if (!status.equals(previousNotice)) {
                previousNotice = status;
                android.util.Log.i("PicoMotionBridge", status);
                handler.post(() -> {
                    if (worker == this) getSystemService(NotificationManager.class)
                            .notify(NOTIFICATION, notification(language, notice));
                });
            }
        }

        private native int nativeRun(android.content.Context context, String ip, int port);
    }
}
