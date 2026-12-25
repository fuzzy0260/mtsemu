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

/* Shows the 400 x 234 screen, scaled to fit with square pixels, and sends touches back. */
public class DeviceView extends View {
    static final int W = 400, H = 234;
    private final Bitmap bmp = Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888);
    private final int[] px = new int[W * H];
    private int serial = -1;
    private final Paint pic = new Paint(), text = new Paint(Paint.ANTI_ALIAS_FLAG), box = new Paint();
    private final Rect dst = new Rect();
    private final int[] st = new int[7];
    private final Handler h = new Handler(Looper.getMainLooper());
    private final Runnable tick = new Runnable() { public void run() { refresh(); h.postDelayed(this, 33); } };

    public DeviceView(Context c) {
        super(c);
        pic.setFilterBitmap(false);                 // square pixels, 1:1 like the unit
        text.setColor(Color.WHITE); text.setTextAlign(Paint.Align.CENTER);
        box.setColor(0xE0202124);
    }
    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); h.post(tick); }
    @Override protected void onDetachedFromWindow() { h.removeCallbacks(tick); super.onDetachedFromWindow(); }

    private void refresh() {
        int s = Native.screen(px, serial);
        if (s != serial) { serial = s; bmp.setPixels(px, 0, W, 0, 0, W, H); }
        invalidate();
    }
    private void place() {
        int vw = getWidth(), vh = getHeight(); if (vw == 0 || vh == 0) return;
        dst.set(0, 0, vw, vh);                      // fill the whole view; dots stay crisp (no smoothing), pixels may be slightly non-square
    }
    @Override protected void onDraw(Canvas c) {
        place(); c.drawColor(Color.BLACK); c.drawBitmap(bmp, null, dst, pic);
        Native.status(st);
        if (st[0] != Native.RUNNING) {
            String msg = Native.noteText(); if (msg.isEmpty()) msg = "불러오는 중";
            text.setTextSize(dst.height() * 0.07f);
            int cy = dst.centerY();
            c.drawRect(dst.left, cy - text.getTextSize() * 1.6f, dst.right, cy + text.getTextSize() * 1.6f, box);
            float y = cy - (msg.split("\n").length - 1) * text.getTextSize() * 0.6f;
            for (String line : msg.split("\n")) { c.drawText(line, dst.centerX(), y, text); y += text.getTextSize() * 1.2f; }
        }
    }
    @Override public boolean onTouchEvent(MotionEvent e) {
        place(); if (dst.width() == 0) return true;
        int x = (int) ((e.getX() - dst.left) * W / dst.width()), y = (int) ((e.getY() - dst.top) * H / dst.height());
        if (x < 0) x = 0; if (x > W - 1) x = W - 1; if (y < 0) y = 0; if (y > H - 1) y = H - 1;
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: case MotionEvent.ACTION_MOVE: Native.touch(1, x, y); break;
            default: Native.touch(0, 0, 0); break;
        }
        return true;
    }
}
