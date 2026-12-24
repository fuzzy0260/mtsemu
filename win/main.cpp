/* mtsemu for Windows: the screen and front keys of the MTS-250A, and its QNX console. */
#include "player.h"
#include <windows.h>
#include <windowsx.h>
#include <filesystem>
#include <vector>
namespace fs = std::filesystem;
enum { M_POWER = 100, M_SAVE, M_IGN, M_SHOT, M_EXIT, M_X1, M_X15, M_X2, M_X3, M_MUTE, M_CON, M_SERVICE, M_CALIB, M_PIDIN, M_HELP, M_GPS, M_POS, M_POS0, M_UP, M_DOWN, M_LEFT, M_RIGHT, M_STOP, C_OUT = 200, C_IN };
struct Key { int id; RECT r; const wchar_t *name; int vk; };
/* layout in screen pixels of the unit; the display is at 62,8 400x234 */
static const int W = 474, H = 284, SX = 62, SY = 8, SW = 400, SH_ = 234;
static const Key keys[] = {
    { 1, { 8, 14, 54, 46 }, L"FM/AM", '1' }, { 2, { 8, 54, 54, 86 }, L"DISC", '2' }, { 9, { 8, 94, 54, 126 }, L"DMB", '9' }, { 0, { 8, 160, 54, 192 }, L"축소 −", VK_OEM_MINUS }, { 3, { 8, 200, 54, 232 }, L"확대 +", VK_OEM_PLUS },
    { 6, { 62, 250, 138, 276 }, L"NAVI", '6' }, { 5, { 143, 250, 219, 276 }, L"PHONE", '5' }, { 4, { 224, 250, 300, 276 }, L"MOZEN", '4' }, { 7, { 305, 250, 381, 276 }, L"INTERNET", '7' }, { 8, { 386, 250, 462, 276 }, L"INFO", '8' } };
static HWND wnd, con, cout_, cin_; static uint32_t px[1024 * 768]; static int fw = 400, fh = 234; static unsigned ser; static int held = -1, vkheld = -1; static bool touching, ign = true, mute; static fs::path root; static WNDPROC edit0; static std::vector<std::wstring> hist; static size_t hpos;
struct View { double k; int x, y; };
static View view() { RECT c; GetClientRect(wnd, &c); double k = min((double)c.right / W, (double)c.bottom / H); return { k, (int)((c.right - W * k) / 2), (int)((c.bottom - H * k) / 2) }; }
static RECT tr(const View &v, RECT r) { return { v.x + (int)(r.left * v.k), v.y + (int)(r.top * v.k), v.x + (int)(r.right * v.k), v.y + (int)(r.bottom * v.k) }; }
static std::wstring wide(const std::string &s) { int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), 0, 0); std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n); return w; }

static void paint(HDC out) {
    RECT c; GetClientRect(wnd, &c); View v = view(); HDC dc = CreateCompatibleDC(out); HBITMAP bm = CreateCompatibleBitmap(out, c.right, c.bottom); HGDIOBJ ob = SelectObject(dc, bm);
    HBRUSH bg = CreateSolidBrush(RGB(24, 24, 26)); FillRect(dc, &c, bg); DeleteObject(bg); SetBkMode(dc, TRANSPARENT);
    HFONT f = CreateFontW(-max(11, (int)(9.5 * v.k)), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Malgun Gothic"); HGDIOBJ of = SelectObject(dc, f);
    for (auto &k : keys) {
        bool d = k.id == held || k.id == vkheld; RECT r = tr(v, k.r); HBRUSH b = CreateSolidBrush(d ? RGB(150, 60, 40) : RGB(52, 52, 56)); HPEN p = CreatePen(PS_SOLID, 1, RGB(90, 90, 96)); HGDIOBJ o1 = SelectObject(dc, b), o2 = SelectObject(dc, p); int q = (int)(6 * v.k);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, q, q); SelectObject(dc, o1); SelectObject(dc, o2); DeleteObject(b); DeleteObject(p); SetTextColor(dc, RGB(236, 236, 236)); DrawTextW(dc, k.name, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    BITMAPINFO bi = {}; bi.bmiHeader = { sizeof(BITMAPINFOHEADER), fw, -fh, 1, 32, BI_RGB }; RECT s = tr(v, { SX, SY, SX + SW, SY + SH_ }); bool whole = (s.right - s.left) % fw == 0 && (s.bottom - s.top) % fh == 0; SetStretchBltMode(dc, whole ? COLORONCOLOR : HALFTONE); SetBrushOrgEx(dc, 0, 0, 0);   /* whole multiples stay exact pixels */
    StretchDIBits(dc, s.left, s.top, s.right - s.left, s.bottom - s.top, 0, 0, fw, fh, px, &bi, DIB_RGB_COLORS, SRCCOPY);
    Info i = player_info(); if (i.state != RUNNING || !i.note.empty()) {
        std::wstring t = wide(i.note.empty() ? "불러오는 중" : i.note); if (i.state == PREPARING && !i.note.empty()) t += L"\n" + std::to_wstring(i.speed) + L"%";
        RECT m = s, a = s; InflateRect(&m, -(int)(20 * v.k), 0); DrawTextW(dc, t.c_str(), -1, &m, DT_CENTER | DT_WORDBREAK | DT_CALCRECT); int h = m.bottom - m.top, cy = (s.top + s.bottom) / 2; a.top = cy - h; a.bottom = cy + h; HBRUSH b = CreateSolidBrush(RGB(30, 30, 34)); FillRect(dc, &a, b); DeleteObject(b);
        m.left = s.left + (int)(20 * v.k); m.right = s.right - (int)(20 * v.k); m.top = cy - h / 2; m.bottom = m.top + h; SetTextColor(dc, RGB(255, 255, 255)); DrawTextW(dc, t.c_str(), -1, &m, DT_CENTER | DT_WORDBREAK); }
    SelectObject(dc, of); DeleteObject(f); BitBlt(out, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY); SelectObject(dc, ob); DeleteObject(bm); DeleteDC(dc);
}
static double fixed_k = 1;                              /* chosen size: monitor pixels per unit pixel, whatever the Windows display scale */
static void size_to(double k) {
    fixed_k = k; ShowWindow(wnd, SW_RESTORE); int w = (int)(W * k), h = (int)(H * k);
    for (int i = 0; i < 3; i++) { RECT o, c; GetWindowRect(wnd, &o); GetClientRect(wnd, &c); if (c.right == w && c.bottom == h) break; SetWindowPos(wnd, 0, 0, 0, o.right - o.left + w - c.right, o.bottom - o.top + h - c.bottom, SWP_NOMOVE | SWP_NOZORDER); }   /* again if the menu bar changed its height */
    HMENU u = GetMenu(wnd); for (int m = M_X1; m <= M_X3; m++) CheckMenuItem(u, m, k == (m == M_X1 ? 1 : m == M_X15 ? 1.5 : m == M_X2 ? 2 : 3) ? MF_CHECKED : 0);
}
static void title() { static std::wstring last; Info i = player_info(); std::wstring t = L"MTS-250A"; if (i.state == RUNNING) t += L" · 에뮬 " + std::to_wstring(i.speed) + L"%"; if (!ign) t += L" · 시동 꺼짐"; if (i.kmh > 0) { static const wchar_t *const D[] = { L"북", L"북동", L"동", L"남동", L"남", L"남서", L"서", L"북서" }; t += L" · 주행 " + std::to_wstring((int)i.kmh) + L"km/h " + D[(int)((i.head + 22.5) / 45) % 8] + L" " + std::to_wstring((int)i.head) + L"°"; } if (t != last) SetWindowTextW(wnd, (last = t).c_str()); }
static bool to_unit(LPARAM l, int *x, int *y) { View v = view(); *x = (int)floor((GET_X_LPARAM(l) - v.x) / v.k) - SX; *y = (int)floor((GET_Y_LPARAM(l) - v.y) / v.k) - SY; return *x >= 0 && *x < SW && *y >= 0 && *y < SH_; }
static void release() { if (held >= 0) player_key(held, false); if (touching) player_touch(false, 0, 0); held = -1; touching = false; InvalidateRect(wnd, 0, FALSE); }
static void shot() {
    SYSTEMTIME t; GetLocalTime(&t); wchar_t n[64]; swprintf(n, 64, L"run\\screen-%04d%02d%02d-%02d%02d%02d.bmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond); fs::path p = root / n;
    BITMAPFILEHEADER h = { 0x4d42, (DWORD)(54 + fw * fh * 4), 0, 0, 54 }; BITMAPINFOHEADER b = { sizeof b, fw, -fh, 1, 32, BI_RGB }; FILE *f = _wfopen(p.c_str(), L"wb"); bool ok = f != 0; if (f) { fwrite(&h, 1, sizeof h, f); fwrite(&b, 1, sizeof b, f); ok = fwrite(px, 4, (size_t)fw * fh, f) == (size_t)fw * fh; fclose(f); }
    MessageBoxW(wnd, ((ok ? L"화면을 저장했습니다.\n" : L"화면을 저장하지 못했습니다.\n") + p.wstring()).c_str(), L"MTS-250A", ok ? MB_ICONINFORMATION : MB_ICONWARNING);
}

/* ---- console window */
static void con_add(const std::string &s) {
    static std::string part; std::wstring w; std::string a = part + s; part.clear();
    for (size_t i = 0; i < a.size(); i++) { unsigned char c = a[i];
        if (c == 27) { size_t j = i + 1; if (j < a.size() && a[j] == '[') for (j++; j < a.size() && !(a[j] >= '@' && a[j] <= '~'); j++); if (j >= a.size()) { part = a.substr(i); break; } i = j; continue; }   /* drop escape sequences */
        if (c == '\n') w += L"\r\n"; else if (c == 8) { if (!w.empty()) w.pop_back(); } else if (c == '\t' || c >= 32) w += c < 128 ? (wchar_t)c : L'?'; }
    if (w.empty()) return;
    int n = GetWindowTextLengthW(cout_); if (n > 400000) { SendMessageW(cout_, EM_SETSEL, 0, 200000); SendMessageW(cout_, EM_REPLACESEL, 0, (LPARAM)L""); n = GetWindowTextLengthW(cout_); }
    SendMessageW(cout_, EM_SETSEL, n, n); SendMessageW(cout_, EM_REPLACESEL, 0, (LPARAM)w.c_str());
}
static LRESULT CALLBACK edit(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CHAR && w == 3) { player_type("\x03"); return 0; }                      /* Ctrl+C goes to the shell */
    if (m == WM_CHAR && w == '\r') { int n = GetWindowTextLengthW(h); std::wstring t(n + 1, 0); GetWindowTextW(h, &t[0], n + 1); t.resize(n); std::string s; for (wchar_t c : t) s += c < 128 ? (char)c : '?'; player_type(s + "\r"); if (n) hist.push_back(t); hpos = hist.size(); SetWindowTextW(h, L""); return 0; }
    if (m == WM_KEYDOWN && (w == VK_UP || w == VK_DOWN)) { if (w == VK_UP && hpos) hpos--; else if (w == VK_DOWN && hpos < hist.size()) hpos++; SetWindowTextW(h, hpos < hist.size() ? hist[hpos].c_str() : L""); SendMessageW(h, EM_SETSEL, 9999, 9999); return 0; }
    return CallWindowProcW(edit0, h, m, w, l);
}
static LRESULT CALLBACK con_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    static HFONT f; static HBRUSH bk;
    switch (m) {
    case WM_CREATE: { f = CreateFontW(-MulDiv(10, GetDpiForWindow(h), 72), 0, 0, 0, 0, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, FIXED_PITCH, L"Consolas"); bk = CreateSolidBrush(RGB(20, 20, 22));
        cout_ = CreateWindowW(L"EDIT", 0, WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0, 0, 0, 0, h, (HMENU)C_OUT, 0, 0); cin_ = CreateWindowW(L"EDIT", 0, WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 0, 0, 0, 0, h, (HMENU)C_IN, 0, 0);
        SendMessageW(cout_, EM_SETLIMITTEXT, 1 << 20, 0); SendMessageW(cout_, WM_SETFONT, (WPARAM)f, 0); SendMessageW(cin_, WM_SETFONT, (WPARAM)f, 0); edit0 = (WNDPROC)SetWindowLongPtrW(cin_, GWLP_WNDPROC, (LONG_PTR)edit); return 0; }
    case WM_SIZE: { int e = MulDiv(26, GetDpiForWindow(h), 96); MoveWindow(cout_, 0, 0, LOWORD(l), HIWORD(l) - e, TRUE); MoveWindow(cin_, 0, HIWORD(l) - e, LOWORD(l), e, TRUE); return 0; }
    case WM_CTLCOLORSTATIC: SetTextColor((HDC)w, RGB(210, 220, 210)); SetBkColor((HDC)w, RGB(20, 20, 22)); return (LRESULT)bk;
    case WM_ACTIVATE: if (w) SetFocus(cin_); return 0;
    case WM_CLOSE: ShowWindow(h, SW_HIDE); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

/* ---- position: remembered in run\gps.txt as "lat,lon[,heading]", with "off" on a second line when there is no reception */
static const wchar_t *const POS0 = L"37.4645265, 127.0427813"; static std::wstring pos = POS0; static bool gps_on = true, moved; static HWND pd, pe; static HFONT pf;
static std::string narrow(const std::wstring &w) { std::string s; for (wchar_t c : w) s += c < 128 ? (char)c : '?'; return s; }
static void drive(int k, int t) { player_drive(k, t); moved = true; }
static void pos_sync() { if (!moved) return; Info i = player_info(); wchar_t b[80]; swprintf(b, 80, L"%.7f, %.7f, %.0f", i.lat, i.lon, i.head); pos = b; moved = false; }   /* after driving, the place reached becomes the set position */
static void gps_apply(bool store) {
    player_gps(narrow(pos)); if (!gps_on) player_gps("off"); CheckMenuItem(GetMenu(wnd), M_GPS, gps_on ? MF_CHECKED : 0);
    if (store) if (FILE *f = _wfopen((root / L"run/gps.txt").c_str(), L"w")) { fprintf(f, "%s\n%s", narrow(pos).c_str(), gps_on ? "" : "off\n"); fclose(f); }
}
static void gps_restore() {
    if (FILE *f = _wfopen((root / L"run/gps.txt").c_str(), L"r")) { char b[200] = "", o[20] = ""; if (fgets(b, sizeof b, f)) { b[strcspn(b, "\r\n")] = 0; if (strcmp(b, "off") && player_gps(b)) { pos = wide(b); if (fgets(o, sizeof o, f) && !strncmp(o, "off", 3)) gps_on = false; } } fclose(f); }
    gps_apply(false);
}
static void pos_close() { EnableWindow(wnd, TRUE); DestroyWindow(pd); pd = 0; SetForegroundWindow(wnd); }
static LRESULT CALLBACK pos_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE || (m == WM_COMMAND && LOWORD(w) == IDCANCEL)) { pos_close(); return 0; }
    if (m == WM_COMMAND && LOWORD(w) == IDOK) {
        wchar_t t[200]; GetWindowTextW(pe, t, 200); std::string s = narrow(t);
        if (s == "off" || !player_gps(s)) { MessageBoxW(h, L"위도와 경도를 쉼표로 나누어 넣어 주세요.\n예: 37.5665, 126.9780\n\n기기가 위도 30~40, 경도 120~140 밖의 위치는 받지 않습니다.", L"위치 입력", MB_ICONWARNING); SetFocus(pe); return 0; }
        pos = t; moved = false; gps_on = true; gps_apply(true); pos_close(); return 0; }
    if (m == WM_CTLCOLORSTATIC) { SetBkMode((HDC)w, TRANSPARENT); return (LRESULT)GetSysColorBrush(COLOR_BTNFACE); }
    return DefWindowProcW(h, m, w, l);
}
static void pos_open() {
    if (pd) { SetForegroundWindow(pd); return; } if (player_info().state != RUNNING) return; pos_sync(); player_drive(-999, 0);
    int d = GetDpiForWindow(wnd); auto z = [d](int v) { return MulDiv(v, d, 96); }; RECT r = { 0, 0, z(340), z(136) }, o; AdjustWindowRectExForDpi(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, 0, d); GetWindowRect(wnd, &o);
    pd = CreateWindowW(L"mtsemu-position", L"위치 입력", WS_POPUP | WS_CAPTION | WS_SYSMENU, o.left + z(40), o.top + z(80), r.right - r.left, r.bottom - r.top, wnd, 0, 0, 0); if (pf) DeleteObject(pf); pf = CreateFontW(-z(12), 0, 0, 0, 0, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Malgun Gothic");
    HWND c[4] = { CreateWindowW(L"STATIC", L"위도, 경도 (예: 37.5665, 126.9780)", WS_CHILD | WS_VISIBLE, z(14), z(14), z(316), z(20), pd, 0, 0, 0),
        pe = CreateWindowW(L"EDIT", pos.c_str(), WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, z(14), z(40), z(312), z(25), pd, (HMENU)10, 0, 0),
        CreateWindowW(L"BUTTON", L"확인", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, z(152), z(92), z(84), z(29), pd, (HMENU)IDOK, 0, 0), CreateWindowW(L"BUTTON", L"취소", WS_CHILD | WS_VISIBLE | WS_TABSTOP, z(242), z(92), z(84), z(29), pd, (HMENU)IDCANCEL, 0, 0) };
    for (HWND x : c) SendMessageW(x, WM_SETFONT, (WPARAM)pf, 0);
    EnableWindow(wnd, FALSE); ShowWindow(pd, SW_SHOW); SetFocus(pe); SendMessageW(pe, EM_SETSEL, 0, -1);
}
static void open_con() { ShowWindow(con, SW_SHOW); SetForegroundWindow(con); SetFocus(cin_); }

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int x, y;
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT p; paint(BeginPaint(h, &p)); EndPaint(h, &p); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: { static State ls = PREPARING; static int lp = -1; static std::string ln; if (player_frame(px, &fw, &fh, &ser)) InvalidateRect(h, 0, FALSE); Info i = player_info(); if (i.state != ls || i.note != ln || (i.state == PREPARING && i.speed != lp)) { ls = i.state; ln = i.note; lp = i.speed; InvalidateRect(h, 0, FALSE); } title(); std::string s = player_console(); if (!s.empty()) con_add(s); return 0; }
    case WM_LBUTTONDOWN: { SetCapture(h); if (to_unit(l, &x, &y)) { touching = true; player_touch(true, x, y); return 0; } POINT p = { x + SX, y + SY }; for (auto &k : keys) if (PtInRect(&k.r, p)) { held = k.id; player_key(held, true); InvalidateRect(h, 0, FALSE); } return 0; }
    case WM_MOUSEMOVE: if (touching) { to_unit(l, &x, &y); player_touch(true, x, y); } return 0;
    case WM_LBUTTONUP: release(); ReleaseCapture(); return 0;
    case WM_CAPTURECHANGED: if (held >= 0 || touching) release(); return 0;
    case WM_KEYDOWN: if (!(l & 0x40000000)) for (auto &k : keys) if (k.vk == (int)w && vkheld < 0) { vkheld = k.id; player_key(vkheld, true); InvalidateRect(h, 0, FALSE); } if (w == VK_F12) open_con();
        if (w == VK_UP) drive(10, 0); else if (w == VK_DOWN) drive(-10, 0); else if (w == VK_LEFT) drive(0, -5); else if (w == VK_RIGHT) drive(0, 5); else if (w == VK_SPACE) drive(-999, 0); return 0;
    case WM_KEYUP: for (auto &k : keys) if (k.vk == (int)w && vkheld == k.id) { player_key(vkheld, false); vkheld = -1; InvalidateRect(h, 0, FALSE); } return 0;
    case WM_KILLFOCUS: if (vkheld >= 0) { player_key(vkheld, false); vkheld = -1; InvalidateRect(h, 0, FALSE); } return 0;
    case WM_SIZE: InvalidateRect(h, 0, FALSE); return 0;
    case WM_DPICHANGED: { RECT *r = (RECT *)l; SetWindowPos(h, 0, r->left, r->top, 0, 0, SWP_NOZORDER | SWP_NOSIZE); size_to(fixed_k); return 0; }
    case WM_COMMAND: { HMENU u = GetMenu(h); switch (LOWORD(w)) {
        case M_POWER: if (MessageBoxW(h, L"전원을 껐다 켭니다. 처음 화면이 나오기까지 1분쯤 걸립니다.\n계속할까요?", L"MTS-250A", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) player_power(); break;
        case M_SAVE: player_save(); break; case M_SHOT: shot(); break; case M_EXIT: SendMessageW(h, WM_CLOSE, 0, 0); break;
        case M_IGN: ign = !ign; player_ignition(ign); CheckMenuItem(u, M_IGN, ign ? MF_CHECKED : 0); break; case M_MUTE: mute = !mute; player_mute(mute); CheckMenuItem(u, M_MUTE, mute ? MF_CHECKED : 0); break;
        case M_X1: size_to(1); break; case M_X15: size_to(1.5); break; case M_X2: size_to(2); break; case M_X3: size_to(3); break;
        case M_CON: open_con(); break; case M_SERVICE: player_type("/tg/bin/vulcan &\r"); break; case M_CALIB: player_type("calib_tg\r"); break; case M_PIDIN: open_con(); player_type("pidin ar\r"); break;
        case M_POS: pos_open(); break; case M_POS0: pos = POS0; moved = false; gps_on = true; gps_apply(true); break; case M_GPS: pos_sync(); gps_on = !gps_on; gps_apply(true); break;
        case M_UP: drive(10, 0); break; case M_DOWN: drive(-10, 0); break; case M_LEFT: drive(0, -5); break; case M_RIGHT: drive(0, 5); break; case M_STOP: drive(-999, 0); break;
        case M_HELP: MessageBoxW(h, L"화면: 마우스로 누르면 터치입니다.\n앞면 버튼: 마우스로 누르거나 숫자 키를 씁니다. 길게 누르기도 됩니다.\n  1 FM/AM   2 DISC   9 DMB   − + 축척\n  6 NAVI   5 PHONE   4 MOZEN   7 INTERNET   8 INFO\n위치: 위치 메뉴에서 위도와 경도를 넣으면 GPS가 그곳을 알려 줍니다.\n운전: ↑ ↓ 속도, ← → 방향, 스페이스 멈춤. 길안내를 시작하고 달리면 안내가 나옵니다.\n콘솔: F12. 기기 안의 QNX 셸에 명령을 입력합니다.\n\n창을 닫으면 상태가 저장되고, 다음에 이어서 시작합니다.", L"사용 방법", MB_ICONINFORMATION); break; } return 0; }
    case WM_CLOSE: KillTimer(h, 1); SetWindowTextW(h, L"MTS-250A · 저장 중"); EnableWindow(h, FALSE); if (moved) { pos_sync(); player_drive(-999, 0); gps_apply(true); } player_stop(); DestroyWindow(h); return 0;
    case WM_ENDSESSION: if (w) player_stop(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
int WINAPI wWinMain(HINSTANCE in, HINSTANCE, LPWSTR, int) {
    HANDLE one = CreateMutexW(0, TRUE, L"mtsemu-window"); if (GetLastError() == ERROR_ALREADY_EXISTS) { HWND o = FindWindowW(L"mtsemu", 0); if (o) SetForegroundWindow(o); return 0; }
    wchar_t e[MAX_PATH]; GetModuleFileNameW(0, e, MAX_PATH); std::error_code ec; bool found = false;
    for (root = fs::path(e).parent_path();; root = root.parent_path()) { if (fs::exists(root / L"firmware/mts250a/250a/MTS250A_MOF_56MB.bin", ec) && fs::exists(root / L"firmware/mts250a/250a/cfc_250a_181116.bin", ec)) { found = true; break; } if (root == root.parent_path()) break; }
    if (!found) { MessageBoxW(0, L"펌웨어를 찾을 수 없습니다.\n\nmtsemu.exe가 있는 폴더나 그 위 폴더에 firmware\\mts250a 폴더를 두고, 그 안에 MTS-250A 업데이트 자료를 넣어 주세요.\n필요한 파일: 250a\\MTS250A_MOF_56MB.bin, 250a\\cfc_250a_181116.bin", L"MTS-250A", MB_ICONWARNING); return 1; }
    WNDCLASSW c = {}; c.hInstance = in; c.hCursor = LoadCursor(0, IDC_ARROW); c.hIcon = LoadIcon(0, IDI_APPLICATION); c.lpfnWndProc = proc; c.lpszClassName = L"mtsemu"; RegisterClassW(&c); c.lpfnWndProc = con_proc; c.lpszClassName = L"mtsemu-console"; RegisterClassW(&c); c.lpfnWndProc = pos_proc; c.lpszClassName = L"mtsemu-position"; c.hbrBackground = GetSysColorBrush(COLOR_BTNFACE); RegisterClassW(&c);
    HMENU mb = CreateMenu(), a = CreatePopupMenu(), b = CreatePopupMenu(), d = CreatePopupMenu(), z = CreatePopupMenu(), g = CreatePopupMenu();
    AppendMenuW(g, 0, M_POS, L"위치 입력..."); AppendMenuW(g, 0, M_POS0, L"기본 위치 (양재동)"); AppendMenuW(g, MF_SEPARATOR, 0, 0); AppendMenuW(g, 0, M_UP, L"속도 올리기\t↑"); AppendMenuW(g, 0, M_DOWN, L"속도 내리기\t↓"); AppendMenuW(g, 0, M_LEFT, L"왼쪽으로\t←"); AppendMenuW(g, 0, M_RIGHT, L"오른쪽으로\t→"); AppendMenuW(g, 0, M_STOP, L"멈추기\t스페이스"); AppendMenuW(g, MF_SEPARATOR, 0, 0); AppendMenuW(g, MF_CHECKED, M_GPS, L"GPS 수신");
    AppendMenuW(a, 0, M_POWER, L"전원 다시 켜기..."); AppendMenuW(a, 0, M_SAVE, L"지금 상태 저장"); AppendMenuW(a, MF_CHECKED, M_IGN, L"시동 켜짐"); AppendMenuW(a, 0, M_MUTE, L"소리 끄기"); AppendMenuW(a, 0, M_SHOT, L"화면을 그림으로 저장"); AppendMenuW(a, MF_SEPARATOR, 0, 0); AppendMenuW(a, 0, M_EXIT, L"끝내기");
    AppendMenuW(b, 0, M_X1, L"1:1 (픽셀 그대로)"); AppendMenuW(b, 0, M_X15, L"1.5배"); AppendMenuW(b, 0, M_X2, L"2배"); AppendMenuW(b, 0, M_X3, L"3배");
    AppendMenuW(d, 0, M_CON, L"QNX 콘솔\tF12"); AppendMenuW(d, 0, M_SERVICE, L"서비스 모드 열기"); AppendMenuW(d, 0, M_CALIB, L"터치 보정 열기"); AppendMenuW(d, 0, M_PIDIN, L"프로세스 목록"); AppendMenuW(z, 0, M_HELP, L"사용 방법");
    AppendMenuW(mb, MF_POPUP, (UINT_PTR)a, L"기기"); AppendMenuW(mb, MF_POPUP, (UINT_PTR)g, L"위치"); AppendMenuW(mb, MF_POPUP, (UINT_PTR)b, L"보기"); AppendMenuW(mb, MF_POPUP, (UINT_PTR)d, L"개발"); AppendMenuW(mb, MF_POPUP, (UINT_PTR)z, L"도움말");
    wnd = CreateWindowW(L"mtsemu", L"MTS-250A", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 960, 640, 0, mb, in, 0); UINT dpi = GetDpiForWindow(wnd);
    con = CreateWindowW(L"mtsemu-console", L"QNX 콘솔", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(760, dpi, 96), MulDiv(460, dpi, 96), 0, 0, in, 0);
    player_start(root.wstring()); gps_restore(); ShowWindow(wnd, SW_SHOW); size_to(1); SetTimer(wnd, 1, 30, 0);
    MSG m; while (GetMessageW(&m, 0, 0, 0) > 0) { if (pd && IsDialogMessageW(pd, &m)) continue; TranslateMessage(&m); DispatchMessageW(&m); }
    CloseHandle(one); return 0;
}
