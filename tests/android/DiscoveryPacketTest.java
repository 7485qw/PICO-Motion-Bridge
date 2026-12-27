package io.picotrackers.motionbridge;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;

public final class DiscoveryPacketTest {
    public static void main(String[] args) {
        byte[] nonce = {0, 1, 2, 3, 4, 5, 6, 7};
        byte[] query = DiscoveryPacket.query(nonce, false);
        require(query.length == 16 && ascii(query, 0, 8).equals("PMBFind2"));
        require(ascii(DiscoveryPacket.query(nonce, true), 0, 8).equals("PMBFind1"));
        require(Arrays.equals(Arrays.copyOfRange(query, 8, query.length), nonce));

        byte[] wire = new byte[DiscoveryPacket.MAX_SIZE + 1];
        System.arraycopy("PMBHost1".getBytes(StandardCharsets.US_ASCII), 0, wire, 0, 8);
        System.arraycopy(nonce, 0, wire, 8, 8);
        wire[16] = (byte) (47982 >> 8);
        wire[17] = (byte) 47982;
        byte[] name = "测试 PC".getBytes(StandardCharsets.UTF_8);
        System.arraycopy(name, 0, wire, 18, name.length);
        int length = 18 + name.length;
        DiscoveryPacket reply = DiscoveryPacket.parse(wire, length, nonce);
        require(reply != null && reply.port == 47982 && reply.name.equals("测试 PC") && !reply.standby);
        require(DiscoveryPacket.parse(wire, 17, nonce) == null);
        require(DiscoveryPacket.parse(wire, wire.length, nonce) == null);
        wire[9] = 42;
        require(DiscoveryPacket.parse(wire, length, nonce) == null);
        wire[9] = 1;
        wire[0] = 'X';
        require(DiscoveryPacket.parse(wire, length, nonce) == null);
        wire[0] = 'P';
        wire[7] = '2';
        System.arraycopy(name, 0, wire, 19, name.length);
        ++length;
        wire[18] = 0;
        require(DiscoveryPacket.parse(wire, length, nonce).standby);
        wire[18] = 1;
        require(!DiscoveryPacket.parse(wire, length, nonce).standby);
        wire[18] = 2;
        require(DiscoveryPacket.parse(wire, length, nonce) == null);
        System.out.println("Android LAN discovery packet checks passed.");
    }

    private static String ascii(byte[] data, int offset, int size) {
        return new String(data, offset, size, StandardCharsets.US_ASCII);
    }

    private static void require(boolean value) {
        if (!value) throw new AssertionError("Unexpected discovery packet");
    }
}
