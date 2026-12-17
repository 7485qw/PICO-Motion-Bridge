package io.picotrackers.motionbridge;

import android.content.Context;
import android.content.SharedPreferences;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;

final class ComputerConnection {
    static final int DEFAULT_PORT = 47982;
    final String address;
    final int port;

    private ComputerConnection(String address, int port) {
        this.address = address;
        this.port = port;
    }

    static boolean validAddress(String input) {
        String[] octets = input.trim().split("\\.", -1);
        if (octets.length != 4) return false;
        for (int i = 0; i < octets.length; ++i) {
            String octet = octets[i];
            if (!octet.matches("[0-9]{1,3}") || (octet.length() > 1 && octet.startsWith("0"))) return false;
            int value = Integer.parseInt(octet);
            if (value > 255 || (i == 0 && (value == 0 || value == 127 || value >= 224))) return false;
        }
        return true;
    }

    static ComputerConnection parse(String address, String port) {
        String cleanPort = port.trim();
        if (!validAddress(address) || !cleanPort.matches("[0-9]{1,5}")) return null;
        int value = Integer.parseInt(cleanPort);
        return value < 1 || value > 65535 ? null : new ComputerConnection(address.trim(), value);
    }

    private static ComputerConnection readEndpoint(String stored) {
        // Migrate the IP and port from an old saved code or a previously prefilled asset.
        int slash = stored.indexOf('/');
        String endpoint = slash < 0 ? stored : stored.substring(0, slash);
        int colon = endpoint.indexOf(':');
        if (colon < 0) return null;
        return parse(endpoint.substring(0, colon), endpoint.substring(colon + 1));
    }

    private static SharedPreferences preferences(Context context) {
        return context.getSharedPreferences("pairing", Context.MODE_PRIVATE);
    }

    static ComputerConnection load(Context context) {
        SharedPreferences preferences = preferences(context);
        if (preferences.contains("address")) {
            return parse(preferences.getString("address", ""),
                    Integer.toString(preferences.getInt("port", DEFAULT_PORT)));
        }
        ComputerConnection previous = readEndpoint(preferences.getString("connection", ""));
        if (previous != null) {
            previous.save(context);
            return previous;
        }
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(
                context.getAssets().open("bridge-default.txt"), StandardCharsets.US_ASCII))) {
            String line = reader.readLine();
            return line == null ? null : readEndpoint(line);
        } catch (IOException ignored) {
            return null;
        }
    }

    void save(Context context) {
        preferences(context).edit().putString("address", address).putInt("port", port).apply();
    }
}
