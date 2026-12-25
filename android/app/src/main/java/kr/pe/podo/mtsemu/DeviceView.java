package kr.pe.podo.mtsemu;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Rect;
import android.os.Handler;
import android.os.Looper;
import android.view.MotionEvent;
import android.view.View;

/* Shows the device screen (whatever size it reports), scaled to fill the view with crisp
 * (non-smoothed) pixels, and sends touches back. Touch uses the unit's 400x234 calibration. */
public class DeviceView extends View {
    static final int CW = 400, CH = 234;            // calibration grid for touch
    static boolean HUD = false;                      // small debug line: state / frame / speed / size
    private Bitmap bmp;
    private int[] px = new int[0];
    private int bw, bh, serial = -1;
    private final Paint pic = new Paint(), text = new Paint(Paint.ANTI_ALIAS_FLAG), box = new Paint(), hud = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Rect dst = new Rect();
    private final int[] st = new int[9];
    private final Handler h = new Handler(Looper.getMainLooper());
    private final Runnable tick = new Runnable() { public void run() { refresh(); h.postDelayed(this, 33); } };

    public DeviceView(Context c) {
        super(c);
        pic.setFilterBitmap(false);                 // dots stay crisp (no smoothing)
        text.setColor(Color.WHITE); text.setTextAlign(Paint.Align.CENTER);
        box.setColor(0xE0202124);
        hud.setColor(0xFF00FF66); hud.setTextAlign(Paint.Align.LEFT);
    }
    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); h.post(tick); }
    @Override protected void onDetachedFromWindow() { h.removeCallbacks(tick); super.onDetachedFromWindow(); }

    private void refresh() {
        Native.status(st);
        int w = st[7], hgt = st[8];
        if (w > 0 && hgt > 0 && (w != bw || hgt != bh)) {    // (re)size to the reported frame
            bw = w; bh = hgt; bmp = Bitmap.createBitmap(w, hgt, Bitmap.Config.ARGB_8888);
            bmp.setHasAlpha(false);                          // core emits 0x00RRGGBB (alpha 0); draw it opaque, not transparent
            px = new int[w * hgt]; serial = -1;
        }
        if (bmp != null) {
            int s = Native.screen(px, serial);
            if (s != serial) { serial = s; bmp.setPixels(px, 0, bw, 0, 0, bw, bh); }
        }
        invalidate();
    }
    @Override protected void onDraw(Canvas c) {
        int vw = getWidth(), vh = getHeight();
        c.drawColor(Color.BLACK);
        if (bmp != null && bw > 0) {                            // fit keeping aspect ratio (no stretch), centered
            double k = Math.min(vw / (double) bw, vh / (double) bh); int w = (int) (bw * k), ht = (int) (bh * k);
            dst.set((vw - w) / 2, (vh - ht) / 2, (vw - w) / 2 + w, (vh - ht) / 2 + ht);
            c.drawBitmap(bmp, null, dst, pic);
        }
        if (st[0] != Native.RUNNING) {
            String msg = Native.noteText(); if (msg.isEmpty()) msg = "불러오는 중";
            text.setTextSize(vh * 0.07f);
            int cy = vh / 2;
            c.drawRect(0, cy - text.getTextSize() * 1.6f, vw, cy + text.getTextSize() * 1.6f, box);
            float y = cy - (msg.split("\n").length - 1) * text.getTextSize() * 0.6f;
            for (String line : msg.split("\n")) { c.drawText(line, vw / 2f, y, text); y += text.getTextSize() * 1.2f; }
        }
        if (HUD) {
            hud.setTextSize(vh * 0.045f);
            String[] name = { "준비", "실행", "저장", "실패", "정지" };
            String s = (st[0] >= 0 && st[0] < name.length ? name[st[0]] : "?") + " f" + serial + " " + st[1] + "% " + bw + "x" + bh;
            c.drawText(s, vh * 0.02f, vh * 0.06f, hud);
        }
    }
    @Override public boolean onTouchEvent(MotionEvent e) {
        if (dst.width() == 0 || dst.height() == 0) return true;   // map within the device area only
        int x = (int) ((e.getX() - dst.left) * CW / dst.width()), y = (int) ((e.getY() - dst.top) * CH / dst.height());
        if (x < 0) x = 0; if (x > CW - 1) x = CW - 1; if (y < 0) y = 0; if (y > CH - 1) y = CH - 1;
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: case MotionEvent.ACTION_MOVE: Native.touch(1, x, y); break;
            default: Native.touch(0, 0, 0); break;
        }
        return true;
    }
}
