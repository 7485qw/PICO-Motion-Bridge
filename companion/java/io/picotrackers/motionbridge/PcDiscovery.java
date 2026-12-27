package io.picotrackers.motionbridge;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.os.SystemClock;

import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.SocketTimeoutException;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

final class PcDiscovery {
    static final class Computer {
        final String name;
        final ComputerConnection connection;

        Computer(String name, ComputerConnection connection) {
            this.name = name;
            this.connection = connection;
        }
    }

    private PcDiscovery() {}

    static List<Computer> find(Context context) throws IOException {
        ConnectivityManager manager = context.getSystemService(ConnectivityManager.class);
        List<LinkAddress> addresses = new ArrayList<>();
        for (Network candidate : manager.getAllNetworks()) {
            NetworkCapabilities caps = manager.getNetworkCapabilities(candidate);
            LinkProperties links = manager.getLinkProperties(candidate);
            if (caps == null || links == null || !caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN) ||
                    (!caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) &&
                    !caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET))) continue;
            for (LinkAddress address : links.getLinkAddresses()) {
                if (address.getAddress() instanceof Inet4Address) addresses.add(address);
            }
            if (!addresses.isEmpty()) break;
        }
        if (addresses.isEmpty()) return new ArrayList<>();

        Set<InetAddress> destinations = new LinkedHashSet<>();
        destinations.add(InetAddress.getByAddress(new byte[]{-1, -1, -1, -1}));
        for (LinkAddress address : addresses) {
            int prefix = address.getPrefixLength();
            if (prefix <= 0 || prefix >= 31) continue;
            int broadcast = ipv4(address.getAddress()) | (-1 >>> prefix);
            destinations.add(InetAddress.getByAddress(new byte[]{(byte) (broadcast >>> 24), (byte) (broadcast >>> 16),
                    (byte) (broadcast >>> 8), (byte) broadcast}));
        }

        byte[] nonce = new byte[DiscoveryPacket.NONCE_SIZE];
        new SecureRandom().nextBytes(nonce);
        byte[] query = DiscoveryPacket.query(nonce);
        byte[] buffer = new byte[DiscoveryPacket.MAX_SIZE + 1];
        DatagramPacket incoming = new DatagramPacket(buffer, buffer.length);
        Map<String, Computer> computers = new LinkedHashMap<>();
        try (DatagramSocket socket = new DatagramSocket()) {
            // Route probes normally, just like the pose socket. The active VPN or
            // headset policy may forbid explicitly binding to a physical network.
            socket.setBroadcast(true);
            socket.setSoTimeout(130);
            long end = SystemClock.elapsedRealtime() + 2100;
            long nextSend = 0;
            while (SystemClock.elapsedRealtime() < end && !Thread.currentThread().isInterrupted()) {
                long now = SystemClock.elapsedRealtime();
                if (now >= nextSend) {
                    send(socket, query, destinations);
                    nextSend = now + 450;
                }
                incoming.setLength(buffer.length);
                try {
                    socket.receive(incoming);
                } catch (SocketTimeoutException ignored) {
                    continue;
                }
                int sourcePort = incoming.getPort();
                if ((sourcePort != DiscoveryPacket.PRIMARY_PORT && sourcePort != DiscoveryPacket.FALLBACK_PORT) ||
                        !onSubnet(incoming.getAddress(), addresses)) continue;
                DiscoveryPacket response = DiscoveryPacket.parse(buffer, incoming.getLength(), nonce);
                if (response == null) continue;
                ComputerConnection endpoint = ComputerConnection.parse(incoming.getAddress().getHostAddress(),
                        Integer.toString(response.port));
                if (endpoint == null) continue;
                String key = endpoint.address + ":" + endpoint.port;
                if (computers.size() < 32) computers.putIfAbsent(key, new Computer(response.name, endpoint));
            }
        }
        return new ArrayList<>(computers.values());
    }

    private static void send(DatagramSocket socket, byte[] query, Set<InetAddress> destinations) throws IOException {
        IOException failure = null;
        boolean sent = false;
        for (InetAddress address : destinations) {
            for (int port : new int[]{DiscoveryPacket.PRIMARY_PORT, DiscoveryPacket.FALLBACK_PORT}) {
                try {
                    socket.send(new DatagramPacket(query, query.length, address, port));
                    sent = true;
                } catch (IOException error) {
                    failure = error;
                }
            }
        }
        if (!sent && failure != null) throw failure;
    }

    private static boolean onSubnet(InetAddress peer, List<LinkAddress> addresses) {
        if (!(peer instanceof Inet4Address) || peer.isLoopbackAddress()) return false;
        for (LinkAddress local : addresses) {
            int prefix = local.getPrefixLength();
            if (prefix <= 0 || prefix > 32) continue;
            if (((ipv4(peer) ^ ipv4(local.getAddress())) >>> (32 - prefix)) == 0) return true;
        }
        return false;
    }

    private static int ipv4(InetAddress address) {
        int value = 0;
        for (byte part : address.getAddress()) value = (value << 8) | Byte.toUnsignedInt(part);
        return value;
    }
}
