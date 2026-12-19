package com.matiassantoro.lumosar;

import android.content.Context;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;

import java.net.InetAddress;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Discovers Hue Bridges on the current Wi-Fi using local mDNS only. */
final class HueDiscovery {
    record Bridge(String ip, String id) {}
    private static final String SERVICE_TYPE = "_hue._tcp.";

    static List<Bridge> find(Context context, long timeout, TimeUnit unit) throws InterruptedException {
        NsdManager nsd=(NsdManager)context.getSystemService(Context.NSD_SERVICE);
        if(nsd==null)return List.of();
        Map<String,Bridge> found=new ConcurrentHashMap<>();
        CountDownLatch finished=new CountDownLatch(1);
        NsdManager.DiscoveryListener listener=new NsdManager.DiscoveryListener() {
            public void onDiscoveryStarted(String type) {}
            public void onServiceFound(NsdServiceInfo service) {
                if(!SERVICE_TYPE.equals(service.getServiceType()))return;
                nsd.resolveService(service,new NsdManager.ResolveListener() {
                    public void onResolveFailed(NsdServiceInfo s,int code) {}
                    public void onServiceResolved(NsdServiceInfo s) {
                        InetAddress address=s.getHost();
                        if(address==null)return;
                        byte[] idBytes=s.getAttributes().get("bridgeid");
                        String id=idBytes==null?"":new String(idBytes,java.nio.charset.StandardCharsets.UTF_8);
                        id=id.replace(":","").toLowerCase();
                        if(!id.matches("[0-9a-f]{16}"))return;
                        Bridge bridge=new Bridge(address.getHostAddress(),id);
                        found.put(bridge.id(),bridge);
                    }
                });
            }
            public void onServiceLost(NsdServiceInfo service) {}
            public void onDiscoveryStopped(String type) { finished.countDown(); }
            public void onStartDiscoveryFailed(String type,int code) { finished.countDown(); }
            public void onStopDiscoveryFailed(String type,int code) { finished.countDown(); }
        };
        try {
            nsd.discoverServices(SERVICE_TYPE,NsdManager.PROTOCOL_DNS_SD,listener);
            Thread.sleep(Math.min(unit.toMillis(timeout),6000));
        } catch (IllegalArgumentException | IllegalStateException e) {
            return List.of();
        } finally {
            try { nsd.stopServiceDiscovery(listener); } catch (IllegalArgumentException | IllegalStateException ignored) {}
        }
        finished.await(700,TimeUnit.MILLISECONDS);
        return List.copyOf(found.values());
    }
}
