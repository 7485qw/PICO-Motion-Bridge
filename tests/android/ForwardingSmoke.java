package io.picotrackers.motionbridge.smoke;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.SystemClock;

import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.List;

public final class ForwardingSmoke extends Instrumentation {
    private Bundle options;

    @Override public void onCreate(Bundle arguments) {
        super.onCreate(arguments);
        options = arguments;
        start();
    }

    @Override public void onStart() {
        Bundle result = new Bundle();
        int code = Activity.RESULT_CANCELED;
        Context app = getTargetContext();
        ComponentName service = new ComponentName(app.getPackageName(), app.getPackageName() + ".BridgeService");
        Intent start = new Intent("io.picotrackers.motionbridge.START").setComponent(service);
        Intent stop = new Intent("io.picotrackers.motionbridge.STOP").setComponent(service);
        try {
            Class<?> bridge = app.getClassLoader().loadClass(service.getClassName());
            Field current = field(bridge, "current");
            Field stage = field(current.getType(), "stage");
            Field state = field(current.getType(), "state");
            Field hz = field(current.getType(), "hz");
            Field poseHz = field(current.getType(), "poseHz");
            Field pc = field(current.getType(), "pc");
            boolean handoff = "true".equals(options.getString("handoff"));
            String expectedAddress = options.getString("pcAddress");
            if ("true".equals(options.getString("discover"))) {
                Class<?> finder = app.getClassLoader().loadClass(app.getPackageName() + ".PcDiscovery");
                Method find = finder.getDeclaredMethod("find", Context.class);
                find.setAccessible(true);
                List<?> computers = (List<?>) find.invoke(null, app);
                Object selected = null;
                for (Object computer : computers) {
                    Object endpoint = field(computer.getClass(), "connection").get(computer);
                    if (expectedAddress.equals(field(endpoint.getClass(), "address").get(endpoint)) &&
                            field(endpoint.getClass(), "port").getInt(endpoint) == Integer.parseInt(options.getString("pcPort"))) {
                        selected = endpoint;
                        if (handoff && !field(computer.getClass(), "standby").getBoolean(computer))
                            throw new AssertionError("The PC was not in pre-SteamVR standby");
                        break;
                    }
                }
                if (selected == null) throw new AssertionError("The headset did not discover the test PC");
                Method save = selected.getClass().getDeclaredMethod("save", Context.class);
                save.setAccessible(true);
                save.invoke(selected, app);
                result.putString("discovery", "verified (" + computers.size() + " PC(s))");
            }
            if (expectedAddress != null) {
                Class<?> connection = app.getClassLoader().loadClass(app.getPackageName() + ".ComputerConnection");
                Method load = connection.getDeclaredMethod("load", Context.class);
                Method parse = connection.getDeclaredMethod("parse", String.class, String.class);
                load.setAccessible(true);
                parse.setAccessible(true);
                if (parse.invoke(null, "192.168.1.256", "47982") != null ||
                        parse.invoke(null, "192.168.1.100", "65536") != null ||
                        parse.invoke(null, "192.168.1.100", "47982") == null)
                    throw new AssertionError("IP/port validation failed");
                Object configured = load.invoke(null, app);
                if (configured == null || !expectedAddress.equals(field(connection, "address").get(configured)) ||
                        field(connection, "port").getInt(configured) != Integer.parseInt(options.getString("pcPort")))
                    throw new AssertionError("Configured desktop endpoint did not survive the update");
                result.putString("endpoint", "verified");
            }
            for (int attempt = 0; attempt < (handoff ? 1 : 2); ++attempt) {
                runOnMainSync(() -> app.startForegroundService(start));
                await(stage, current, 7, 8, 5000);
                if (handoff) {
                    Method waiting = bridge.getDeclaredMethod("waitingForSteamVr");
                    waiting.setAccessible(true);
                    SystemClock.sleep(5500);
                    if (!Boolean.TRUE.equals(waiting.invoke(null)) || pc.getBoolean(current.get(null)))
                        throw new AssertionError("Headset did not stay connected to the PC before SteamVR");
                    Bundle stateBeforeDriver = new Bundle();
                    stateBeforeDriver.putString("handoff", "waiting");
                    sendStatus(2, stateBeforeDriver);
                    long end = SystemClock.uptimeMillis() + 10000;
                    while (!pc.getBoolean(current.get(null)) && SystemClock.uptimeMillis() < end) SystemClock.sleep(50);
                    if (!pc.getBoolean(current.get(null)) || Boolean.TRUE.equals(waiting.invoke(null)))
                        throw new AssertionError("Driver did not take over the existing session");
                    result.putString("handoff", "automatic driver takeover");
                } else {
                    SystemClock.sleep(5500);
                }
                Object snapshot = current.get(null);
                int actualStage = stage.getInt(snapshot);
                if (actualStage != 7 && actualStage != 8)
                    throw new AssertionError("Unexpected stage after forwarding interval: " + actualStage);
                if (expectedAddress != null && !pc.getBoolean(snapshot))
                    throw new AssertionError("The Windows driver did not acknowledge the headset");
                result.putString("run" + (attempt + 1), "stage=" + actualStage + " xr=" + state.getInt(snapshot) +
                        " sendHz=" + hz.getInt(snapshot) + " poseHz=" + poseHz.getInt(snapshot) +
                        " pcAck=" + pc.getBoolean(snapshot));
                runOnMainSync(() -> app.startService(stop));
                await(stage, current, -1, -1, 2500);
                Field alive = field(bridge, "alive");
                long end = SystemClock.uptimeMillis() + 2500;
                while (alive.getBoolean(null) && SystemClock.uptimeMillis() < end) SystemClock.sleep(50);
                if (alive.getBoolean(null)) throw new AssertionError("Forwarding failed to stop");
            }
            code = Activity.RESULT_OK;
        } catch (Exception | AssertionError failure) {
            result.putString("failure", android.util.Log.getStackTraceString(failure));
        } finally {
            app.stopService(stop);
            finish(code, result);
        }
    }

    private static Field field(Class<?> type, String name) throws NoSuchFieldException {
        Field result = type.getDeclaredField(name);
        result.setAccessible(true);
        return result;
    }

    private static void await(Field stage, Field current, int a, int b, int timeout) throws IllegalAccessException {
        long until = SystemClock.uptimeMillis() + timeout;
        int value;
        do {
            value = stage.getInt(current.get(null));
            if (value == a || value == b) return;
            SystemClock.sleep(50);
        } while (SystemClock.uptimeMillis() < until);
        throw new AssertionError("Timed out waiting for bridge stage, current=" + value);
    }
}
