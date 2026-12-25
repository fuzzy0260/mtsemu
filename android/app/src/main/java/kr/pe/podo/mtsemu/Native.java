package kr.pe.podo.mtsemu;

/* The thin bridge to the emulator in cpp/mtsjni.cpp. Every call is safe from any thread. */
final class Native {
    static { System.loadLibrary("mtsemu"); }

    // state codes, matching enum SessState in core/session.h
    static final int PREPARING = 0, RUNNING = 1, SAVING = 2, FAILED = 3, STOPPED = 4;

    static native void start(byte[] firmwareDir, byte[] runDir, boolean resume);   // resume=false: 새로 시작
    static native void stop();
    static native void button(int id, boolean down);     // front key 0-9
    static native void touch(int down, int x, int y);     // screen pixels, 400 x 234
    static native void gps(double lat, double lon, double heading, double kmh, int on, double accuracyMeters);
    static native void ignition(boolean on);
    static native void powerCycle();
    static native void save();
    static native void load();                            // 저장해 둔 상태 불러오기
    static native int screen(int[] out, int serial);     // out holds w*h ARGB (size from status); returns the serial
    static native void status(int[] out);                 // int[9]: state, speed%, km/h, heading, gpsOn, lat*1e6, lon*1e6, w, h
    static native byte[] note();

    static String noteText() { return new String(note(), java.nio.charset.StandardCharsets.UTF_8); }
}
