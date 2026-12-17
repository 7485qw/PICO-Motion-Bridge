package io.picotrackers.motionbridge;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;

public final class BridgeService extends Service {
    static final String START = "io.picotrackers.motionbridge.START";
    static final String STOP = "io.picotrackers.motionbridge.STOP";
    private static final String CHANNEL = "motion_bridge";
    private static final int NOTIFICATION = 47982;
    static volatile Snapshot current = Snapshot.idle();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private Worker worker;
    private PowerManager.WakeLock wake;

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

        String headline() {
            switch (stage) {
                case -1: return "已停止";
                case 0: return "正在连接 OpenXR 运行时";
                case 1: return "OpenXR 加载失败";
                case 2: return "运行时没有开放所需的追踪扩展";
                case 3: return "创建 OpenXR 实例失败";
                case 4: return "等待头显运行时";
                case 5: return result == -9 ? "系统未开放无渲染会话扩展" : "无渲染会话尚未启动";
                case 6: return "无法取得 OpenXR 时间或坐标空间";
                case 7:
                    return "服务在运行，等待 PICO 启动 OpenXR 会话";
                case 8:
                    switch (tracking) {
                        case 1: return "当前会话没有身体追踪接口";
                        case 2: return "PICO 返回追踪错误";
                        case 3:
                            return message == 2 ? "已连接追踪器数量不足" : "请完成 PICO 身体追踪校准";
                        case 4: return "正在采集身体关节";
                        case 6: return message == 4 ? "PICO 报告追踪器不可见" : "等待有效身体姿态";
                        case 7: return "等待物体进入头显摄像头的可见范围";
                        case 8: return "正在采集独立物体";
                        case 9: return "当前固件没有提供物体追踪接口";
                        default: return "等待追踪数据";
                    }
                case 9: return "OpenXR 会话已断开，正在重连";
                case 10: return "请先设置电脑 IP 和端口";
                case 11: return "无法加载追踪组件";
                case 12: return "正在尝试 OpenXR 并行会话";
                case 13: return "等待 PICO 启动 OpenXR 并行会话";
                default: return "等待";
            }
        }
    }

    @Override public void onCreate() {
        super.onCreate();
        NotificationManager manager = getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel(CHANNEL, "PICO 动作追踪", NotificationManager.IMPORTANCE_LOW));
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    private void setWanted(boolean wanted) {
        getSharedPreferences("service", MODE_PRIVATE).edit().putBoolean("wanted", wanted).apply();
    }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent != null && STOP.equals(intent.getAction())) {
            setWanted(false);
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
        startForeground(NOTIFICATION, notification("正在启动"));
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
        return START_STICKY;
    }

    @Override public void onDestroy() {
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

    private Notification notification(String summary) {
        int flags = PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE;
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), flags);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, BridgeService.class).setAction(STOP), flags);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.bridge_icon)
                .setContentTitle("PICO Motion Bridge").setContentText(summary).setOnlyAlertOnce(true)
                .setContentIntent(open).setOngoing(true).addAction(new Notification.Action.Builder(
                        null, "停止", stop).build()).build();
    }

    static boolean active() { return alive; }
    private static volatile boolean alive;

    final class Worker extends Thread {
        private final ComputerConnection connection;
        private String previousNotice = "";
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
            String notice = value.headline() + (pc ? " · 电脑已接收" : "");
            String status = notice + " (XR " + state + ", result " + result + ", tracking " + tracking +
                    ", joints " + joints + ", objects " + objects + ", head " + head + ")";
            if (!status.equals(previousNotice)) {
                previousNotice = status;
                android.util.Log.i("PicoMotionBridge", status);
                handler.post(() -> {
                    if (worker == this) getSystemService(NotificationManager.class)
                            .notify(NOTIFICATION, notification(notice));
                });
            }
        }

        private native int nativeRun(android.content.Context context, String ip, int port);
    }
}
