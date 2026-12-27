package io.picotrackers.motionbridge;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;

final class DiscoveryPacket {
    static final int PRIMARY_PORT = 47983;
    static final int FALLBACK_PORT = 47984;
    static final int NONCE_SIZE = 8;
    private static final byte[] QUERY = "PMBFind2".getBytes(StandardCharsets.US_ASCII);
    private static final int MAGIC_SIZE = QUERY.length;
    private static final int ADDRESS_HEADER_SIZE = MAGIC_SIZE + NONCE_SIZE + 2;
    static final int MAX_SIZE = ADDRESS_HEADER_SIZE + 1 + 63;
    final String name;
    final int port;
    final boolean standby;

    private DiscoveryPacket(String name, int port, boolean standby) {
        this.name = name;
        this.port = port;
        this.standby = standby;
    }

    static byte[] query(byte[] nonce, boolean legacy) {
        byte[] result = Arrays.copyOf(QUERY, QUERY.length + NONCE_SIZE);
        if (legacy) result[MAGIC_SIZE - 1] = '1';
        System.arraycopy(nonce, 0, result, QUERY.length, NONCE_SIZE);
        return result;
    }

    static DiscoveryPacket parse(byte[] data, int length, byte[] nonce) {
        if (length < ADDRESS_HEADER_SIZE || length > MAX_SIZE) return null;
        String signature = new String(data, 0, MAGIC_SIZE, StandardCharsets.US_ASCII);
        boolean legacy = "PMBHost1".equals(signature);
        if (!legacy && !"PMBHost2".equals(signature)) return null;
        int headerSize = ADDRESS_HEADER_SIZE + (legacy ? 0 : 1);
        if (length < headerSize || length > headerSize + 63) return null;
        for (int i = 0; i < NONCE_SIZE; ++i) if (data[MAGIC_SIZE + i] != nonce[i]) return null;
        int port = (Byte.toUnsignedInt(data[ADDRESS_HEADER_SIZE - 2]) << 8) | Byte.toUnsignedInt(data[ADDRESS_HEADER_SIZE - 1]);
        if (port == 0) return null;
        if (!legacy && data[ADDRESS_HEADER_SIZE] != 0 && data[ADDRESS_HEADER_SIZE] != 1) return null;
        String name = new String(data, headerSize, length - headerSize, StandardCharsets.UTF_8);
        StringBuilder display = new StringBuilder();
        name.codePoints().filter(c -> !Character.isISOControl(c) && Character.getType(c) != Character.FORMAT)
                .forEach(display::appendCodePoint);
        return new DiscoveryPacket(display.toString().trim(), port, !legacy && data[ADDRESS_HEADER_SIZE] == 0);
    }
}
