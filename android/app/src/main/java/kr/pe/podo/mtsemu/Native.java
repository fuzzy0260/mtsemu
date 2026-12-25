package kr.pe.podo.mtsemu;

/* The thin bridge to the emulator in cpp/mtsjni.cpp. Every call is safe from any thread. */
final class Native {
    static { System.loadLibrary("mtsemu"); }

    // state codes, matching enum SessState in core/session.h
    static final int PREPARING = 0, RUNNING = 1, SAVING = 2, FAILED = 3, STOPPED = 4;

    static native void start(byte[] firmwareDir, byte[] runDir);
    static native void stop();
    static native void button(int id, boolean down);     // front key 0-9
    static native void touch(int down, int x, int y);     // screen pixels, 400 x 234
    static native void gps(double lat, double lon, double heading, double kmh, int on);
    static native void ignition(boolean on);
    static native void powerCycle();
    static native void save();
    static native int screen(int[] out, int serial);     // out holds 400*234 ARGB; returns the serial
    static native void status(int[] out);                 // [state, speed%, km/h, heading, gpsOn, lat*1e6, lon*1e6]
    static native byte[] note();

    static String noteText() { return new String(note(), java.nio.charset.StandardCharsets.UTF_8); }
}
