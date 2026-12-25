package kr.pe.podo.mtsemu;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Environment;
import java.io.File;

/* Where the firmware and the writable files live, and whether the firmware is present.
 * A public top-level folder /storage/emulated/0/mtsemu so the user can copy firmware over
 * USB or a file manager (Android/data is off-limits on modern phones). Reading it needs the
 * "all files access" permission, which MainActivity asks for. */
final class Setup {
    private static SharedPreferences prefs(Context c) { return c.getSharedPreferences("setup", Context.MODE_PRIVATE); }
    static boolean resume(Context c) { return prefs(c).getBoolean("resume", false); }   // 기본: 새로 시작
    static void setResume(Context c, boolean v) { prefs(c).edit().putBoolean("resume", v).apply(); }

    static File base(Context c) { return new File(Environment.getExternalStorageDirectory(), "mtsemu"); }
    static File fwDir(Context c) { return new File(base(c), "firmware/mts250a"); }
    static File runDir(Context c) { return new File(base(c), "run"); }

    /* Make the folders so the user has a place to copy into. */
    static void ensure(Context c) { fwDir(c).mkdirs(); runDir(c).mkdirs(); }

    static boolean ready(Context c) {
        File f = fwDir(c);
        return new File(f, "250a/MTS250A_MOF_56MB.bin").exists() && new File(f, "250a/cfc_250a_181116.bin").exists();
    }

    /* The message shown when the firmware is missing: the exact folder to copy into. */
    static String instructions(Context c) {
        File f = fwDir(c);
        return "MTS-250A 펌웨어가 없습니다.\n\n컴퓨터에서 이 폴더로 업데이트 자료를 복사해 주세요:\n\n" + f.getAbsolutePath()
                + "\n\n필요한 파일:\n  250a/MTS250A_MOF_56MB.bin\n  250a/cfc_250a_181116.bin\n  250a/mof_conf/...\n  module/...\n\n(PC의 mtsemu/firmware/mts250a 폴더를 통째로 넣으면 됩니다.)";
    }
}
