package kr.pe.podo.mtsemu;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.Bundle;
import android.os.IBinder;
import android.os.PowerManager;
import java.nio.charset.StandardCharsets;

/* Keeps the emulator and the phone's GPS running while driving, even with the screen off. */
public class PlayerService extends Service {
    private static final String CH = "run";
    private PowerManager.WakeLock wake;
    private LocationManager lm;
    private double lastHead = 0;
    private boolean started;

    private final LocationListener loc = new LocationListener() {
        @Override public void onLocationChanged(Location l) {
            double kmh = l.hasSpeed() ? l.getSpeed() * 3.6 : 0;
            if (l.hasBearing() && kmh > 5) lastHead = l.getBearing();      // 멈춘 폰의 방위는 무의미하므로 주행 시만
            float acc = l.hasAccuracy() ? l.getAccuracy() : 0f;
            Native.gps(l.getLatitude(), l.getLongitude(), lastHead, kmh, 1, acc);   // 원 데이터 그대로 — 보정은 기기(tg_position)가 한다
        }
        @Override public void onProviderEnabled(String p) {}
        @Override public void onProviderDisabled(String p) {}
        @Override public void onStatusChanged(String p, int s, Bundle b) {}
    };

    @Override public void onCreate() {
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CH, "주행", NotificationManager.IMPORTANCE_LOW));
        PowerManager pm = getSystemService(PowerManager.class);
        wake = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "mtsemu:run");
    }

    @Override public int onStartCommand(Intent i, int flags, int id) {
        Notification n = new Notification.Builder(this, CH)
                .setContentTitle("mtsemu").setContentText("MTS-250A 내비게이션 실행 중")
                .setSmallIcon(R.drawable.ic_launcher).setOngoing(true).build();
        startForeground(1, n);
        if (!started) {
            started = true;
            if (!wake.isHeld()) wake.acquire();
            Native.start(Setup.fwDir(this).getAbsolutePath().getBytes(StandardCharsets.UTF_8),
                         Setup.runDir(this).getAbsolutePath().getBytes(StandardCharsets.UTF_8),
                         Setup.resume(this));
            startGps();
        }
        return START_STICKY;
    }

    private void startGps() {
        if (checkSelfPermission(android.Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) return;
        lm = getSystemService(LocationManager.class);
        try { lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000, 0, loc); } catch (Exception e) {}
        try { lm.requestLocationUpdates(LocationManager.NETWORK_PROVIDER, 2000, 0, loc); } catch (Exception e) {}
    }
    /* Called from the activity once the user grants the location permission. */
    void onLocationGranted() { startGps(); }

    @Override public void onDestroy() {
        if (lm != null) try { lm.removeUpdates(loc); } catch (Exception e) {}
        Native.stop();
        if (wake != null && wake.isHeld()) wake.release();
        started = false;
        super.onDestroy();
    }
    @Override public IBinder onBind(Intent i) { return new Binder(); }
    class Binder extends android.os.Binder { PlayerService svc() { return PlayerService.this; } }
}
