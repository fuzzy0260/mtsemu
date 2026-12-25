package kr.pe.podo.mtsemu;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.os.Bundle;
import android.os.IBinder;
import android.view.Gravity;
import android.view.Menu;
import android.view.MenuItem;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;

public class MainActivity extends Activity {
    private PlayerService svc;
    private boolean ign = true;
    private final ServiceConnection conn = new ServiceConnection() {
        public void onServiceConnected(ComponentName n, IBinder b) { svc = ((PlayerService.Binder) b).svc(); }
        public void onServiceDisconnected(ComponentName n) { svc = null; }
    };

    // front keys: 0 축소,1 FM/AM,2 DISC,3 확대,4 MOZEN,5 PHONE,6 NAVI,7 INTERNET,8 INFO,9 DMB
    private static final String[] LABEL = { "NAVI", "MOZEN", "INFO", "PHONE", "INTERNET", "FM/AM", "DISC", "DMB", "지도 −", "지도 +" };
    private static final int[] KEY = { 6, 4, 8, 5, 7, 1, 2, 9, 0, 3 };

    @Override protected void onCreate(Bundle s) {
        super.onCreate(s);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (!Setup.ready(this)) { needFirmware(); return; }
        build();
        requestPermissions(new String[] { android.Manifest.permission.ACCESS_FINE_LOCATION, android.Manifest.permission.POST_NOTIFICATIONS }, 1);
        Intent i = new Intent(this, PlayerService.class);
        startForegroundService(i);
        bindService(i, conn, BIND_AUTO_CREATE);
    }

    private void needFirmware() {
        new AlertDialog.Builder(this).setTitle("펌웨어 필요").setMessage(Setup.instructions(this))
                .setPositiveButton("다시 확인", (d, w) -> recreate())
                .setNegativeButton("닫기", (d, w) -> finish()).setCancelable(false).show();
    }

    private void build() {
        LinearLayout root = new LinearLayout(this); root.setOrientation(LinearLayout.VERTICAL); root.setBackgroundColor(Color.BLACK);
        DeviceView dv = new DeviceView(this);
        root.addView(dv, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        LinearLayout bar = new LinearLayout(this); bar.setOrientation(LinearLayout.HORIZONTAL);
        for (int i = 0; i < LABEL.length; i++) bar.addView(keyButton(LABEL[i], KEY[i]));
        HorizontalScrollView hs = new HorizontalScrollView(this); hs.addView(bar);
        root.addView(hs, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        setContentView(root);
    }

    private Button keyButton(String label, int id) {
        Button b = new Button(this); b.setText(label); b.setAllCaps(false);
        b.setOnTouchListener((v, e) -> {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) { v.setPressed(true); Native.button(id, true); }
            else if (e.getActionMasked() == MotionEvent.ACTION_UP || e.getActionMasked() == MotionEvent.ACTION_CANCEL) { v.setPressed(false); Native.button(id, false); }
            return true;
        });
        return b;
    }

    @Override public void onRequestPermissionsResult(int code, String[] p, int[] r) {
        for (int i = 0; i < p.length; i++)
            if (p[i].equals(android.Manifest.permission.ACCESS_FINE_LOCATION) && i < r.length && r[i] == PackageManager.PERMISSION_GRANTED && svc != null) svc.onLocationGranted();
    }

    @Override public boolean onCreateOptionsMenu(Menu m) {
        m.add(0, 1, 0, "전원 다시 켜기"); m.add(0, 2, 0, "시동 끄기"); m.add(0, 3, 0, "지금 저장"); m.add(0, 4, 0, "종료"); return true;
    }
    @Override public boolean onOptionsItemSelected(MenuItem it) {
        switch (it.getItemId()) {
            case 1: Native.powerCycle(); return true;
            case 2: ign = !ign; Native.ignition(ign); it.setTitle(ign ? "시동 끄기" : "시동 켜기"); return true;
            case 3: Native.save(); return true;
            case 4: finishAndStop(); return true;
        }
        return super.onOptionsItemSelected(it);
    }

    private void finishAndStop() {
        try { unbindService(conn); } catch (Exception e) {}
        stopService(new Intent(this, PlayerService.class));
        finish();
    }
    @Override protected void onDestroy() {
        if (isFinishing()) { try { unbindService(conn); } catch (Exception e) {} stopService(new Intent(this, PlayerService.class)); }
        super.onDestroy();
    }
}
