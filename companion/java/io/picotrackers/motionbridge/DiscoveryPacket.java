package io.picotrackers.motionbridge;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;

final class DiscoveryPacket {
    static final int PRIMARY_PORT = 47983;
    static final int FALLBACK_PORT = 47984;
    static final int NONCE_SIZE = 8;
    private static final byte[] QUERY = "PMBFind1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] REPLY = "PMBHost1".getBytes(StandardCharsets.US_ASCII);
    private static final int HEADER_SIZE = REPLY.length + NONCE_SIZE + 2;
    static final int MAX_SIZE = HEADER_SIZE + 63;
    final String name;
    final int port;

    private DiscoveryPacket(String name, int port) {
        this.name = name;
        this.port = port;
    }

    static byte[] query(byte[] nonce) {
        byte[] result = Arrays.copyOf(QUERY, QUERY.length + NONCE_SIZE);
        System.arraycopy(nonce, 0, result, QUERY.length, NONCE_SIZE);
        return result;
    }

    static DiscoveryPacket parse(byte[] data, int length, byte[] nonce) {
        if (length < HEADER_SIZE || length > MAX_SIZE) return null;
        for (int i = 0; i < REPLY.length; ++i) if (data[i] != REPLY[i]) return null;
        for (int i = 0; i < NONCE_SIZE; ++i) if (data[REPLY.length + i] != nonce[i]) return null;
        int port = (Byte.toUnsignedInt(data[HEADER_SIZE - 2]) << 8) | Byte.toUnsignedInt(data[HEADER_SIZE - 1]);
        if (port == 0) return null;
        String name = new String(data, HEADER_SIZE, length - HEADER_SIZE, StandardCharsets.UTF_8);
        StringBuilder display = new StringBuilder();
        name.codePoints().filter(c -> !Character.isISOControl(c) && Character.getType(c) != Character.FORMAT)
                .forEach(display::appendCodePoint);
        return new DiscoveryPacket(display.toString().trim(), port);
    }
}
