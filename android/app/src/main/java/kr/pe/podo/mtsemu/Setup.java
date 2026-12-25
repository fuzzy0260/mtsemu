package kr.pe.podo.mtsemu;

import android.content.Context;
import java.io.File;

/* Where the firmware and the writable files live, and whether the firmware is present.
 * Both sit in the app's own external folder, so no storage permission is needed: the user
 * copies the MTS-250A update files there over USB or with a file manager. */
final class Setup {
    static File base(Context c) { return c.getExternalFilesDir(null); }
    static File fwDir(Context c) { return new File(base(c), "firmware/mts250a"); }
    static File runDir(Context c) { return new File(base(c), "run"); }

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
