// स्पीकर रिकॉर्डर: Windows के स्पीकर की आवाज़ (WASAPI loopback) सीधे MP3 में।
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <stdio.h>
#include <math.h>
#define MA_NO_ENCODING
#define MA_NO_DECODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#include "lame.h"

#ifndef SOURCE_TYPE   // सिर्फ़ Wine में जाँच के लिए बदला जाता है, वहाँ loopback नहीं है
#define SOURCE_TYPE ma_device_type_loopback
#endif
#define RATE 48000
#define MIN_WAIT 15
#define MAX_WAIT 3600
enum { ID_REC = 10, ID_RATE, ID_WAIT, ID_SPIN, ID_OPEN };
#define WM_DEVICE_STOPPED (WM_APP + 1)

static HWND win, bRec, cRate, eWait, spin, bOpen;
static HFONT fText, fBig, fBold;
static int dpi = 96;
static int S(int v) { return MulDiv(v, dpi, 96); }

static ma_context audio;
static ma_device capDev, playDev;
static lame_t lame;
static FILE *out;
static BOOL recording;
static volatile LONG64 frames;
static volatile LONG peak, writeError;   // peak: 0..100000
static LONG64 quietFrom;                 // आख़िरी बार आवाज़ कब आई (frames)
static wchar_t folder[MAX_PATH], path[MAX_PATH + 64], message[512];
static float bars[120];
static unsigned char mp3[256 * 1024];

static void on_capture(ma_device *d, void *o, const void *in, ma_uint32 n) {
    (void)d; (void)o;
    const float *p = in;
    float pk = 0;
    for (ma_uint32 i = 0; i < n * 2; i++) { float a = fabsf(p[i]); if (a > pk) pk = a; }
    LONG v = (LONG)(pk * 100000);
    if (v > peak) InterlockedExchange(&peak, v);
    while (n) {
        ma_uint32 k = n > 9600 ? 9600 : n;
        int b = lame_encode_buffer_interleaved_ieee_float(lame, p, k, mp3, sizeof mp3);
        if (b < 0 || (b > 0 && fwrite(mp3, 1, b, out) != (size_t)b)) InterlockedExchange(&writeError, 1);
        p += k * 2; n -= k;
        InterlockedExchangeAdd64(&frames, k);
    }
}
// चुप आवाज़ लगातार बजती है, वरना Windows ख़ामोशी के हिस्से रिकॉर्डिंग से ग़ायब कर देता है
static void on_play(ma_device *d, void *o, const void *in, ma_uint32 n) {
    (void)in; memset(o, 0, n * ma_get_bytes_per_frame(d->playback.format, d->playback.channels));
}
static void on_note(const ma_device_notification *n) {
    if (n->type == ma_device_notification_type_stopped) PostMessage(win, WM_DEVICE_STOPPED, 0, 0);
}
static void say(const wchar_t *t) { lstrcpynW(message, t, 512); InvalidateRect(win, NULL, FALSE); }

static void update(void) {
    SetWindowText(bRec, recording ? L"रोकें और सेव करें" : L"रिकॉर्ड करें");
    SetWindowText(win, recording ? L"● रिकॉर्डिंग चालू" : L"स्पीकर रिकॉर्डर");
    EnableWindow(cRate, !recording);
    InvalidateRect(bRec, NULL, FALSE); InvalidateRect(win, NULL, FALSE);
}
static ma_result audio_open(void) {
    ma_device_config p = ma_device_config_init(ma_device_type_playback);
    p.playback.format = ma_format_f32; p.playback.channels = 2; p.sampleRate = RATE; p.dataCallback = on_play;
    ma_device_config c = ma_device_config_init(SOURCE_TYPE);
    c.capture.format = ma_format_f32; c.capture.channels = 2; c.sampleRate = RATE;
    c.dataCallback = on_capture; c.notificationCallback = on_note; c.periodSizeInMilliseconds = 50;
    ma_result r = ma_context_init(NULL, 0, NULL, &audio);
    if (r != MA_SUCCESS) return r;
    r = ma_device_init(&audio, &p, &playDev);
    if (r == MA_SUCCESS) {
        r = ma_device_init(&audio, &c, &capDev);
        if (r == MA_SUCCESS) {
            r = ma_device_start(&playDev);
            if (r == MA_SUCCESS) r = ma_device_start(&capDev);
            if (r != MA_SUCCESS) ma_device_uninit(&capDev);
        }
        if (r != MA_SUCCESS) ma_device_uninit(&playDev);
    }
    if (r != MA_SUCCESS) ma_context_uninit(&audio);
    return r;
}
// miniaudio अपने COM कॉल MTA मानकर करता है; खिड़की वाले (STA) thread पर दूसरी रिकॉर्डिंग नहीं खुलती थी
static HANDLE audioGo, audioDone;
static BOOL audioOpen;
static ma_result audioResult;
static DWORD WINAPI audio_thread(void *u) {
    (void)u; CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (;;) {
        WaitForSingleObject(audioGo, INFINITE);
        CoInitializeEx(NULL, COINIT_MULTITHREADED);
        if (audioOpen) audioResult = audio_open();
        else { ma_device_uninit(&capDev); ma_device_uninit(&playDev); ma_context_uninit(&audio); }
        SetEvent(audioDone);
    }
}
static ma_result on_audio_thread(BOOL open) {
    audioOpen = open; SetEvent(audioGo); WaitForSingleObject(audioDone, INFINITE);
    return audioResult;
}
static BOOL start(void) {
    static const int rates[] = {128, 192, 320};
    SYSTEMTIME t; GetLocalTime(&t);
    swprintf(path, MAX_PATH + 64, L"%ls\\Recording_%04d-%02d-%02d_%02d-%02d-%02d.mp3", folder, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    int sel = (int)SendMessage(cRate, CB_GETCURSEL, 0, 0); if (sel < 0 || sel > 2) sel = 1;
    lame = lame_init();
    lame_set_num_channels(lame, 2); lame_set_in_samplerate(lame, RATE); lame_set_out_samplerate(lame, RATE);
    lame_set_brate(lame, rates[sel]); lame_set_quality(lame, 5); lame_set_bWriteVbrTag(lame, 0);
    if (lame_init_params(lame) < 0) { lame_close(lame); say(L"MP3 शुरू नहीं हो सका।"); return FALSE; }
    out = _wfopen(path, L"wb");
    if (!out) { lame_close(lame); say(L"Downloads फ़ोल्डर में फ़ाइल नहीं बन सकी।"); return FALSE; }
    setvbuf(out, NULL, _IOFBF, 1 << 16);
    frames = 0; peak = 0; writeError = 0; quietFrom = 0; memset(bars, 0, sizeof bars);

    ma_result r = on_audio_thread(TRUE);
    if (r != MA_SUCCESS) {
        wchar_t m[256]; swprintf(m, 256, L"स्पीकर नहीं मिला (कोड %d)। देखें कि स्पीकर या हेडफ़ोन लगा और चालू है।", (int)r);
        fclose(out); DeleteFile(path); lame_close(lame); say(m); return FALSE;
    }
    recording = TRUE; say(L""); update(); return TRUE;
}
static void stop(BOOL unexpected) {
    if (!recording) return;
    recording = FALSE;
    on_audio_thread(FALSE);
    int b = lame_encode_flush(lame, mp3, sizeof mp3);
    if (b > 0 && fwrite(mp3, 1, b, out) != (size_t)b) writeError = 1;
    if (fclose(out)) writeError = 1;
    lame_close(lame);
    wchar_t m[512]; const wchar_t *name = wcsrchr(path, L'\\') + 1;
    swprintf(m, 512, writeError ? L"फ़ाइल पूरी नहीं लिखी गई। डिस्क में जगह देखें: %ls"
        : unexpected ? L"स्पीकर बदला या बंद हुआ, इसलिए रिकॉर्डिंग रुक गई। यहाँ तक की सेव है: %ls"
        : L"Downloads में सेव हो गई: %ls", name);
    say(m); update();
}
static int wait_secs(void) {
    int v = GetDlgItemInt(win, ID_WAIT, NULL, FALSE);
    return v < MIN_WAIT ? MIN_WAIT : v > MAX_WAIT ? MAX_WAIT : v;
}
static void tick(void) {
    if (!recording) return;
    LONG pk = InterlockedExchange(&peak, 0);
    memmove(bars, bars + 1, sizeof bars - sizeof *bars); bars[119] = pk / 100000.f;
    if (pk > 50) { quietFrom = frames; if (message[0]) say(L""); }
    else if (frames - quietFrom > (LONG64)wait_secs() * RATE && !message[0])
        say(L"अभी कोई आवाज़ नहीं आ रही। गाना या वीडियो चलाएँ। रिकॉर्डिंग चालू है।");
    if (writeError) { stop(FALSE); return; }
    RECT r = {S(20), S(16), S(440), S(140)}; InvalidateRect(win, &r, FALSE);
}
static void text(HDC dc, HFONT f, COLORREF c, RECT r, UINT fl, const wchar_t *t) {
    SelectObject(dc, f); SetTextColor(dc, c); DrawText(dc, t, -1, &r, fl | DT_NOPREFIX);
}
static void fill(HDC dc, RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); }
static void paint(void) {
    PAINTSTRUCT ps; HDC w = BeginPaint(win, &ps); RECT c; GetClientRect(win, &c);
    HDC dc = CreateCompatibleDC(w); HBITMAP bm = CreateCompatibleBitmap(w, c.right, c.bottom); HGDIOBJ old = SelectObject(dc, bm);
    fill(dc, c, RGB(244, 246, 245)); SetBkMode(dc, TRANSPARENT);
    RECT s = {S(20), S(16), S(440), S(140)}; fill(dc, s, RGB(19, 32, 27));
    int sec = (int)(frames / RATE); wchar_t t[32];
    if (sec >= 3600) swprintf(t, 32, L"%d:%02d:%02d", sec / 3600, sec / 60 % 60, sec % 60); else swprintf(t, 32, L"%02d:%02d", sec / 60, sec % 60);
    text(dc, fBig, RGB(230, 243, 236), (RECT){S(34), S(22), S(240), S(76)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, t);
    text(dc, fText, recording ? RGB(255, 156, 140) : RGB(181, 201, 190), (RECT){S(230), S(22), S(426), S(76)}, DT_RIGHT | DT_VCENTER | DT_SINGLELINE, recording ? L"रिकॉर्ड हो रहा है" : L"तैयार");
    for (int i = 0; i < 120; i++) {
        float v = sqrtf(bars[i] > 1 ? 1 : bars[i]); int h = (int)(v * S(48)); if (h < 2) h = 2;
        int x = S(34) + i * S(392) / 120, y = S(106); RECT b = {x, y - h / 2, x + S(2), y - h / 2 + h};
        fill(dc, b, recording ? RGB(255, 134, 116) : RGB(143, 224, 184));
    }
    text(dc, fText, RGB(60, 74, 68), (RECT){S(20), S(232), S(200), S(262)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, L"MP3 क्वालिटी");
    text(dc, fText, RGB(60, 74, 68), (RECT){S(20), S(274), S(340), S(304)}, DT_LEFT | DT_VCENTER | DT_SINGLELINE, L"इतने सेकंड आवाज़ न आए तो बताएँ");
    text(dc, fText, RGB(23, 33, 29), (RECT){S(20), S(364), S(440), S(436)}, DT_LEFT | DT_WORDBREAK, message);
    BitBlt(w, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old); DeleteObject(bm); DeleteDC(dc); EndPaint(win, &ps);
}
static HWND ctl(const wchar_t *cls, const wchar_t *t, DWORD st, int x, int y, int w, int h, int id) {
    HWND c = CreateWindow(cls, t, WS_CHILD | WS_VISIBLE | st, S(x), S(y), S(w), S(h), win, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessage(c, WM_SETFONT, (WPARAM)fText, FALSE); return c;
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_CREATE: {
        win = h;
        bRec = ctl(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, 20, 156, 420, 60, ID_REC);
        cRate = ctl(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, 210, 232, 230, 200, ID_RATE);
        SendMessage(cRate, CB_ADDSTRING, 0, (LPARAM)L"128 kbps (छोटी फ़ाइल)");
        SendMessage(cRate, CB_ADDSTRING, 0, (LPARAM)L"192 kbps (अच्छी)");
        SendMessage(cRate, CB_ADDSTRING, 0, (LPARAM)L"320 kbps (सबसे अच्छी)");
        SendMessage(cRate, CB_SETCURSEL, 1, 0);
        eWait = ctl(L"EDIT", L"", WS_TABSTOP | WS_BORDER | ES_NUMBER | ES_CENTER, 350, 275, 90, 28, ID_WAIT);
        SendMessage(eWait, EM_LIMITTEXT, 4, 0);
        spin = ctl(UPDOWN_CLASS, L"", UDS_ALIGNRIGHT | UDS_SETBUDDYINT | UDS_ARROWKEYS | UDS_NOTHOUSANDS, 0, 0, 0, 0, ID_SPIN);
        SendMessage(spin, UDM_SETBUDDY, (WPARAM)eWait, 0); SendMessage(spin, UDM_SETRANGE32, MIN_WAIT, MAX_WAIT);
        UDACCEL a = {0, 5}; SendMessage(spin, UDM_SETACCEL, 1, (LPARAM)&a);
        DWORD v = MIN_WAIT, n = sizeof v; RegGetValue(HKEY_CURRENT_USER, L"Software\\SpeakerRecorder", L"WaitSeconds", RRF_RT_REG_DWORD, NULL, &v, &n);
        SendMessage(spin, UDM_SETPOS32, 0, v < MIN_WAIT || v > MAX_WAIT ? MIN_WAIT : v);
        bOpen = ctl(L"BUTTON", L"रिकॉर्डिंग वाला फ़ोल्डर खोलें", WS_TABSTOP, 20, 316, 420, 36, ID_OPEN);
        SetTimer(h, 1, 50, NULL); update(); return 0; }
    case WM_COMMAND:
        if (LOWORD(wp) == ID_REC && HIWORD(wp) == BN_CLICKED) { if (recording) stop(FALSE); else start(); }
        else if (LOWORD(wp) == ID_OPEN) ShellExecute(h, L"open", folder, NULL, NULL, SW_SHOWNORMAL);
        else if (LOWORD(wp) == ID_WAIT && HIWORD(wp) == EN_KILLFOCUS) SendMessage(spin, UDM_SETPOS32, 0, wait_secs());
        return 0;
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *d = (DRAWITEMSTRUCT *)lp; RECT r = d->rcItem;
        fill(d->hDC, r, d->itemState & ODS_SELECTED ? RGB(160, 38, 23) : RGB(200, 50, 31));
        SetBkMode(d->hDC, TRANSPARENT);
        text(d->hDC, fBold, RGB(255, 255, 255), r, DT_CENTER | DT_VCENTER | DT_SINGLELINE, recording ? L"■  रोकें और सेव करें" : L"●  रिकॉर्ड करें");
        if (d->itemState & ODS_FOCUS) { InflateRect(&r, -4, -4); DrawFocusRect(d->hDC, &r); }
        return TRUE; }
    case WM_TIMER: tick(); return 0;
    case WM_DEVICE_STOPPED: if (recording && !ma_device_is_started(&capDev)) stop(TRUE); return 0;
    case WM_PAINT: paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_QUERYENDSESSION: stop(FALSE); return TRUE;
    case WM_CLOSE: {
        stop(FALSE); DWORD v = wait_secs();
        RegSetKeyValue(HKEY_CURRENT_USER, L"Software\\SpeakerRecorder", L"WaitSeconds", REG_DWORD, &v, sizeof v);
        DestroyWindow(h); return 0; }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}
static HFONT font(int px, int weight) {
    return CreateFont(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Nirmala UI");
}
int WINAPI wWinMain(HINSTANCE hi, HINSTANCE prev, LPWSTR cmd, int show) {
    (void)prev; (void)cmd;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX ic = {sizeof ic, ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES}; InitCommonControlsEx(&ic);
    HDC s = GetDC(NULL); dpi = GetDeviceCaps(s, LOGPIXELSX); ReleaseDC(NULL, s);
    audioGo = CreateEvent(NULL, FALSE, FALSE, NULL); audioDone = CreateEvent(NULL, FALSE, FALSE, NULL);
    CloseHandle(CreateThread(NULL, 0, audio_thread, NULL, 0, NULL));
    PWSTR p = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Downloads, 0, NULL, &p))) lstrcpynW(folder, p, MAX_PATH);
    else GetCurrentDirectory(MAX_PATH, folder);
    CoTaskMemFree(p);
    fText = font(16, FW_NORMAL); fBig = font(40, FW_SEMIBOLD); fBold = font(20, FW_BOLD);
    WNDCLASS wc = {0}; wc.lpfnWndProc = proc; wc.hInstance = hi; wc.lpszClassName = L"SpeakerRecorder";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.hIcon = LoadIcon(NULL, IDI_APPLICATION); RegisterClass(&wc);
    DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT r = {0, 0, S(460), S(446)}; AdjustWindowRect(&r, st, FALSE);
    CreateWindow(wc.lpszClassName, L"स्पीकर रिकॉर्डर", st, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, hi, NULL);
    ShowWindow(win, show); SetFocus(bRec);
    MSG m; while (GetMessage(&m, NULL, 0, 0) > 0) if (!IsDialogMessage(win, &m)) { TranslateMessage(&m); DispatchMessage(&m); }
    CoUninitialize(); return 0;
}
