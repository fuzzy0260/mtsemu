package kr.pe.podo.mtsemu;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.IBinder;
import android.provider.Settings;
import android.view.Gravity;
import android.view.Menu;
import android.view.MenuItem;
import android.view.MotionEvent;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.PopupMenu;

public class MainActivity extends Activity {
    private PlayerService svc;
    private boolean ign = true, started, built, full;
    private AlertDialog dlg;
    private LinearLayout content, leftCol, bottomBar, fullControls;
    private Button zoom;
    private int insetL, insetT, insetR, insetB;
    private final ServiceConnection conn = new ServiceConnection() {
        public void onServiceConnected(ComponentName n, IBinder b) { svc = ((PlayerService.Binder) b).svc(); }
        public void onServiceDisconnected(ComponentName n) { svc = null; }
    };

    // key ids: 0 축소,1 FM/AM,2 DISC,3 확대,4 MOZEN,5 PHONE,6 NAVI,7 INTERNET,8 INFO,9 DMB
    // PC 배치: 왼쪽 세로 열 + 아래 가로 행
    private static final String[] L_LABEL = { "FM/AM", "DISC", "DMB", "지도 −", "지도 +" };
    private static final int[]    L_KEY   = { 1, 2, 9, 0, 3 };
    private static final String[] B_LABEL = { "NAVI", "PHONE", "MOZEN", "INTERNET", "INFO" };
    private static final int[]    B_KEY   = { 6, 5, 4, 7, 8 };

    @Override protected void onCreate(Bundle s) {
        super.onCreate(s);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 28) {                 // 펀치홀/노치 영역까지 그리되, 버튼은 인셋만큼 피한다
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = Build.VERSION.SDK_INT >= 30
                    ? WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                    : WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        // immersive()는 창이 준비된 뒤에만 안전하므로 여기서 부르지 않는다(onWindowFocusChanged/build에서 호출)
    }
    @Override public void onWindowFocusChanged(boolean f) { super.onWindowFocusChanged(f); if (f) immersive(); }
    @Override protected void onResume() { super.onResume(); tryStart(); }

    /* 시스템 상단바·하단 내비게이션바를 숨겨 지도를 가리지 않게 한다(스와이프로 잠깐 꺼낼 수 있음). */
    private void immersive() {
        Window w = getWindow();
        View d = w.getDecorView();                   // decor를 먼저 만들어 null 역참조를 막는다
        if (Build.VERSION.SDK_INT >= 30) {
            w.setDecorFitsSystemWindows(false);
            WindowInsetsController c = d.getWindowInsetsController();
            if (c != null) { c.hide(WindowInsets.Type.systemBars()); c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE); }
        } else {
            d.setSystemUiVisibility(
                    View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
    }

    private boolean hasStorage() {
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return checkSelfPermission(android.Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    /* 게이트: 모든 파일 접근 → 펌웨어 → 부팅. */
    private void tryStart() {
        if (started) return;
        if (!hasStorage()) { askStorage(); return; }
        Setup.ensure(this);
        if (!Setup.ready(this)) { needFirmware(); return; }
        if (dlg != null) { dlg.dismiss(); dlg = null; }
        if (!built) { build(); built = true; }
        started = true;
        Intent i = new Intent(this, PlayerService.class);
        startForegroundService(i);
        bindService(i, conn, BIND_AUTO_CREATE);
        requestPermissions(new String[] { android.Manifest.permission.ACCESS_FINE_LOCATION, android.Manifest.permission.POST_NOTIFICATIONS }, 1);
    }

    private void askStorage() {
        if (Build.VERSION.SDK_INT < 30) { requestPermissions(new String[] { android.Manifest.permission.WRITE_EXTERNAL_STORAGE }, 2); return; }
        show("저장소 권한 필요",
                "펌웨어를 읽으려면 '모든 파일 접근' 권한이 필요합니다.\n설정 화면에서 mtsemu를 허용한 뒤 돌아와 주세요.\n\n펌웨어를 넣을 폴더:\n" + Setup.base(this).getAbsolutePath(),
                "설정 열기", () -> {
                    try { startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName()))); }
                    catch (Exception e) { try { startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)); } catch (Exception e2) {} }
                }, "닫기", this::finish);
    }
    private void needFirmware() {
        show("펌웨어 필요", Setup.instructions(this), "다시 확인", () -> {}, "닫기", this::finish);
    }
    private void show(String title, String msg, String pos, Runnable onPos, String neg, Runnable onNeg) {
        if (dlg != null) dlg.dismiss();
        dlg = new AlertDialog.Builder(this).setTitle(title).setMessage(msg).setCancelable(false)
                .setPositiveButton(pos, (d, w) -> onPos.run())
                .setNegativeButton(neg, (d, w) -> onNeg.run()).show();
    }

    private void build() {
        FrameLayout root = new FrameLayout(this); root.setBackgroundColor(Color.BLACK);

        content = new LinearLayout(this); content.setOrientation(LinearLayout.VERTICAL);
        LinearLayout mid = new LinearLayout(this); mid.setOrientation(LinearLayout.HORIZONTAL);
        leftCol = new LinearLayout(this); leftCol.setOrientation(LinearLayout.VERTICAL);
        Button menu = new Button(this); menu.setText("☰"); menu.setAllCaps(false); menu.setOnClickListener(this::showMenu);
        leftCol.addView(menu, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, 0, 1));
        for (int i = 0; i < L_LABEL.length; i++) leftCol.addView(keyButton(L_LABEL[i], L_KEY[i]), new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, 0, 1));
        mid.addView(leftCol, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.MATCH_PARENT));
        DeviceView dv = new DeviceView(this);
        mid.addView(dv, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1));
        content.addView(mid, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));

        bottomBar = new LinearLayout(this); bottomBar.setOrientation(LinearLayout.HORIZONTAL);
        for (int i = 0; i < B_LABEL.length; i++) bottomBar.addView(keyButton(B_LABEL[i], B_KEY[i]), new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        content.addView(bottomBar, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        root.addView(content, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        zoom = new Button(this); zoom.setAlpha(0.8f);                      // 우측 상단 전체화면 토글(직접 그린 아이콘)
        final FsIcon icon = new FsIcon();
        zoom.setForeground(icon); zoom.setForegroundGravity(Gravity.FILL);
        zoom.setOnClickListener(v -> { full = !full; icon.setExit(full); applyLayout(); });
        FrameLayout.LayoutParams zp = new FrameLayout.LayoutParams(dp(48), dp(48));
        zp.gravity = Gravity.TOP | Gravity.END; zoom.setLayoutParams(zp);
        root.addView(zoom);

        // 전체화면 모드에서만 좌하단에 세로로 쌓는 버튼: 지도 −, 지도 +, NAVI (기존 왼쪽 열과 같은 크기·간격)
        fullControls = new LinearLayout(this); fullControls.setOrientation(LinearLayout.VERTICAL);
        int[] fKeys = { 0, 3, 6 }; String[] fLabels = { "지도 −", "지도 +", "NAVI" };
        for (int i = 0; i < fKeys.length; i++) {
            Button fb = keyButton(fLabels[i], fKeys[i]);
            fb.setMinWidth(0); fb.setMinimumWidth(0); fb.setPadding(dp(6), fb.getPaddingTop(), dp(6), fb.getPaddingBottom());
            fullControls.addView(fb, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));   // 세 버튼 폭 동일
        }
        FrameLayout.LayoutParams fcp = new FrameLayout.LayoutParams(dp(72), FrameLayout.LayoutParams.WRAP_CONTENT);   // 스택 폭 고정
        fcp.gravity = Gravity.BOTTOM | Gravity.START; fullControls.setLayoutParams(fcp);
        root.addView(fullControls);

        root.setOnApplyWindowInsetsListener((v, insets) -> {               // 펀치홀/시스템바를 피할 여백 계산
            int l, t, r, b;
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets s = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
                l = s.left; t = s.top; r = s.right; b = s.bottom;
            } else {
                l = insets.getSystemWindowInsetLeft(); t = insets.getSystemWindowInsetTop(); r = insets.getSystemWindowInsetRight(); b = insets.getSystemWindowInsetBottom();
                android.view.DisplayCutout dc = insets.getDisplayCutout();
                if (dc != null) { l = Math.max(l, dc.getSafeInsetLeft()); t = Math.max(t, dc.getSafeInsetTop()); r = Math.max(r, dc.getSafeInsetRight()); b = Math.max(b, dc.getSafeInsetBottom()); }
            }
            insetL = l; insetT = t; insetR = r; insetB = b; applyLayout();
            return insets;
        });

        setContentView(root);
        applyLayout();
        immersive();
        root.requestApplyInsets();
    }

    private int dp(int v) { return (int) (v * getResources().getDisplayMetrics().density); }
    /* 일반 모드: 버튼 표시 + 펀치홀 피해 여백. 전체화면 모드: 버튼 숨김 + 지도 꽉 채움(비율 유지). */
    private void applyLayout() {
        if (content == null) return;
        if (full) { content.setPadding(0, 0, 0, 0); leftCol.setVisibility(View.GONE); bottomBar.setVisibility(View.GONE); }
        else { content.setPadding(insetL, insetT, insetR, insetB); leftCol.setVisibility(View.VISIBLE); bottomBar.setVisibility(View.VISIBLE); }
        if (zoom != null) {
            FrameLayout.LayoutParams zp = (FrameLayout.LayoutParams) zoom.getLayoutParams();
            zp.topMargin = insetT + dp(4); zp.rightMargin = insetR + dp(4); zoom.setLayoutParams(zp);   // 토글 버튼도 펀치홀을 피한다
        }
        if (fullControls != null) {                                        // 전체화면에서만 좌하단 버튼 표시, 펀치홀 피함
            fullControls.setVisibility(full ? View.VISIBLE : View.GONE);
            FrameLayout.LayoutParams fcp = (FrameLayout.LayoutParams) fullControls.getLayoutParams();
            fcp.leftMargin = 0; fcp.bottomMargin = 0; fullControls.setLayoutParams(fcp);   // 펀치홀 무시, 왼쪽 맨 끝에 붙임
        }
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
        if (code == 2) { tryStart(); return; }
        for (int i = 0; i < p.length; i++)
            if (p[i].equals(android.Manifest.permission.ACCESS_FINE_LOCATION) && i < r.length && r[i] == PackageManager.PERMISSION_GRANTED && svc != null) svc.onLocationGranted();
    }

    /* t10식 팝업 메뉴: 메뉴 버튼(☰)에 붙는다. 전체화면이라 시스템 오버플로가 없어서 전용 버튼을 쓴다. */
    private void showMenu(View anchor) {
        PopupMenu m = new PopupMenu(this, anchor);
        Menu mm = m.getMenu();
        mm.add(0, 7, 0, "이어서 시작").setCheckable(true).setChecked(Setup.resume(this));   // 기본 꺼짐: 다음 실행부터 적용
        mm.add(0, 3, 1, "지금 저장");
        mm.add(0, 5, 2, "저장 상태 불러오기");
        mm.add(0, 1, 3, "전원 다시 켜기");
        mm.add(0, 2, 4, ign ? "시동 끄기" : "시동 켜기");
        mm.add(0, 4, 5, "종료");
        m.setOnMenuItemClickListener(it -> {
            switch (it.getItemId()) {
                case 7: Setup.setResume(this, !Setup.resume(this)); break;
                case 3: Native.save(); break;
                case 5: Native.load(); break;
                case 1: Native.powerCycle(); break;
                case 2: ign = !ign; Native.ignition(ign); break;
                case 4: finishAndStop(); break;
            }
            return true;
        });
        m.show();
    }

    private void finishAndStop() {
        try { unbindService(conn); } catch (Exception e) {}
        stopService(new Intent(this, PlayerService.class));
        finish();
    }
    @Override protected void onDestroy() {
        if (isFinishing() && started) { try { unbindService(conn); } catch (Exception e) {} stopService(new Intent(this, PlayerService.class)); }
        super.onDestroy();
    }

    /* 전체화면 토글 아이콘: 네 모서리 꺾쇠. 바깥을 향하면 확대, 안을 향하면 축소. 폰트에 의존하지 않는다. */
    private static class FsIcon extends Drawable {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        private boolean exit;
        FsIcon() { p.setColor(Color.WHITE); p.setStyle(Paint.Style.STROKE); p.setStrokeCap(Paint.Cap.ROUND); p.setStrokeJoin(Paint.Join.ROUND); }
        void setExit(boolean e) { exit = e; invalidateSelf(); }
        @Override public void draw(Canvas c) {
            android.graphics.Rect b = getBounds(); float w = Math.min(b.width(), b.height()); if (w <= 0) return;
            p.setStrokeWidth(w * 0.045f); float len = w * 0.13f;
            if (!exit) { float m = w * 0.30f;
                corner(c, b.left + m, b.top + m, 1, 1, len); corner(c, b.right - m, b.top + m, -1, 1, len);
                corner(c, b.left + m, b.bottom - m, 1, -1, len); corner(c, b.right - m, b.bottom - m, -1, -1, len);
            } else { float cx = b.exactCenterX(), cy = b.exactCenterY(), d = w * 0.10f;
                corner(c, cx - d, cy - d, -1, -1, len); corner(c, cx + d, cy - d, 1, -1, len);
                corner(c, cx - d, cy + d, -1, 1, len); corner(c, cx + d, cy + d, 1, 1, len);
            }
        }
        private void corner(Canvas c, float x, float y, int dx, int dy, float len) {
            c.drawLine(x, y, x + dx * len, y, p); c.drawLine(x, y, x, y + dy * len, p);
        }
        @Override public void setAlpha(int a) { p.setAlpha(a); }
        @Override public void setColorFilter(android.graphics.ColorFilter f) { p.setColorFilter(f); }
        @Override public int getOpacity() { return android.graphics.PixelFormat.TRANSLUCENT; }
    }
}
