// StirForge re-implementation - MDI frame, commands, file handling
#include "Frame.h"
#include "KeyMap.h"
#include "DialogTheme.h"
#include "BarTable.h"
#include <shobjidl.h>
#include <htmlhelp.h>   // 構造体と定数のみ使用（関数は hhctrl.ocx から動的に取得）
#include <cmath>
#include <dwmapi.h>
#include <uxtheme.h>
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")

HINSTANCE g_hInst;
HWND g_hFrame;
HWND g_hMDIClient;
HWND g_hStatus;
HWND g_hToolbar;

static HMENU s_menuMain, s_menuDoc, s_windowMenu;
static std::vector<HWND> s_modeless;
static int s_outH = 0, s_structH = 0;   // pane sizes (pixels)
static RECT s_splitOut{}, s_splitStruct{}, s_splitBit{};
static int s_dragSplit = 0;             // 1: output, 2: struct, 3: bitimage
static int s_bitW = 0;
static const wchar_t* kFrameClass = L"StirForgeWndClass";

#define WM_APP_CHECKFILES (WM_APP + 1)
#define WM_APP_SHOWBITIMAGE (WM_APP + 2)
#define WM_APP_OPENFILES (WM_APP + 3)

// 別に起動された StirForge から WM_COPYDATA で受け取るファイル一覧 (完全パスを L'\0' 区切り)
static const ULONG_PTR kCopyDataOpenFiles = 0x5354524C;   // 'STRL'
static std::vector<std::wstring> s_pendingOpen;

int Dpi(int v) {
    static int dpi = 0;
    if (!dpi) { HDC dc = GetDC(nullptr); dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc); }
    return MulDiv(v, dpi, 96);
}

// ---------------------------------------------------------------------------
// ダークモード（追加機能）
// ドキュメントの配色は g_set.colors（ダーク用の配色）で切り替わる。ここではそれ以外の部分を暗くする:
// メインウィンドウのタイトルバー (DWM)、MDI クライアントの背景、スクロールバーと右クリックメニュー、出力ペイン。
// スクロールバー・メニューの暗色化は Windows 10 1903 以降の uxtheme の序数エクスポートを使う
// （無い環境では何もしない）。メニューバー・ツールバー・ステータスバー・ダイアログは通常の表示のまま。

namespace {
enum PreferredAppMode { PAM_Default, PAM_AllowDark, PAM_ForceDark, PAM_ForceLight };
typedef int (WINAPI* SetPreferredAppModeFn)(int);
typedef BOOL (WINAPI* AllowDarkModeForWindowFn)(HWND, BOOL);
typedef void (WINAPI* FlushMenuThemesFn)();
SetPreferredAppModeFn s_setPreferredAppMode = nullptr;
AllowDarkModeForWindowFn s_allowDarkModeForWindow = nullptr;
FlushMenuThemesFn s_flushMenuThemes = nullptr;
HBRUSH s_darkWorkspaceBrush = nullptr, s_darkWindowBrush = nullptr;
const COLORREF kDarkWorkspace = RGB(43, 43, 43), kDarkWindow = RGB(30, 30, 30), kDarkText = RGB(214, 214, 214);

DWORD WindowsBuild() {
    typedef LONG (WINAPI* RtlGetVersionFn)(OSVERSIONINFOW*);
    auto fn = (RtlGetVersionFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW vi{ sizeof(vi) };
    return fn && fn(&vi) == 0 ? vi.dwBuildNumber : 0;
}

void InitDarkApi() {
    static bool done = false;
    if (done) return;
    done = true;
    if (WindowsBuild() < 18362) return;   // Windows 10 1903 より前は序数の意味が違う
    HMODULE ux = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ux) return;
    s_setPreferredAppMode = (SetPreferredAppModeFn)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    s_allowDarkModeForWindow = (AllowDarkModeForWindowFn)GetProcAddress(ux, MAKEINTRESOURCEA(133));
    s_flushMenuThemes = (FlushMenuThemesFn)GetProcAddress(ux, MAKEINTRESOURCEA(136));
}

void SetDarkTitleBar(HWND h, bool dark) {
    BOOL v = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &v, sizeof(v))))
        DwmSetWindowAttribute(h, 19, &v, sizeof(v));   // Windows 10 20H1 より前の番号
}
} // namespace

COLORREF WorkspaceColor() { return g_set.darkMode ? kDarkWorkspace : GetSysColor(COLOR_APPWORKSPACE); }

// ---- メニューバー・ツールバーの暗色描画
// メニューバーは Windows が内部で使う UAH 描画メッセージ (WM_UAHDRAWMENU / WM_UAHDRAWMENUITEM) を受けて自前で描く。
// 構造体の形は Windows 10/11 で共通（Notepad++ などと同じ方法）。
namespace {
const UINT WM_UAHDRAWMENU = 0x0091, WM_UAHDRAWMENUITEM = 0x0092;
union UahMenuItemMetrics { struct { DWORD cx, cy; } rgsizeBar[2]; struct { DWORD cx, cy; } rgsizePopup[4]; };
struct UahMenuPopupMetrics { DWORD rgcx[4]; DWORD fUpdateMaxWidths : 2; };
struct UahMenu { HMENU hmenu; HDC hdc; DWORD dwFlags; };
struct UahMenuItem { int iPosition; UahMenuItemMetrics umim; UahMenuPopupMetrics umpm; };
struct UahDrawMenuItem { DRAWITEMSTRUCT dis; UahMenu um; UahMenuItem umi; };

const COLORREF kDarkBar = RGB(32, 32, 32), kDarkHot = RGB(62, 62, 64), kDarkPushed = RGB(84, 84, 88), kDarkGray = RGB(128, 128, 128);
HBRUSH s_darkBarBrush = nullptr;

HBRUSH DarkBarBrush() { if (!s_darkBarBrush) s_darkBarBrush = CreateSolidBrush(kDarkBar); return s_darkBarBrush; }

// メニューバー全体の背景
void DrawDarkMenuBar(HWND h, const UahMenu* um) {
    MENUBARINFO mbi{ sizeof(mbi) };
    if (!GetMenuBarInfo(h, OBJID_MENU, 0, &mbi)) return;
    RECT wr; GetWindowRect(h, &wr);
    RECT r = mbi.rcBar;
    OffsetRect(&r, -wr.left, -wr.top);
    r.top -= 1;                          // 上端の 1 ピクセルも塗る
    FillRect(um->hdc, &r, DarkBarBrush());
}

// メニューバーの各項目。文字列の無い項目（最大化したドキュメントのアイコンやボタン）は Windows に任せる
bool DrawDarkMenuItem(UahDrawMenuItem* d) {
    wchar_t text[256] = {};
    MENUITEMINFOW mi{ sizeof(mi) };
    mi.fMask = MIIM_STRING | MIIM_FTYPE | MIIM_BITMAP | MIIM_ID | MIIM_SUBMENU;
    mi.dwTypeData = text;
    mi.cch = _countof(text) - 1;
    if (!GetMenuItemInfoW(d->um.hmenu, d->umi.iPosition, TRUE, &mi)) return false;
    UINT glyph = 0;
    if (mi.hbmpItem == HBMMENU_MBAR_MINIMIZE || mi.hbmpItem == HBMMENU_MBAR_MINIMIZE_D || mi.wID == SC_MINIMIZE) glyph = SC_MINIMIZE;
    if (mi.hbmpItem == HBMMENU_MBAR_RESTORE || mi.wID == SC_RESTORE) glyph = SC_RESTORE;
    if (mi.hbmpItem == HBMMENU_MBAR_CLOSE || mi.hbmpItem == HBMMENU_MBAR_CLOSE_D || mi.wID == SC_CLOSE) glyph = SC_CLOSE;
    BOOL maximized = FALSE;
    HWND child = (HWND)SendMessageW(g_hMDIClient, WM_MDIGETACTIVE, 0, (LPARAM)&maximized);
    bool systemIcon = maximized && d->umi.iPosition == 0 && mi.hSubMenu && !text[0];
    if (!glyph && !systemIcon && ((mi.fType & (MFT_BITMAP | MFT_OWNERDRAW)) || !text[0])) return false;
    UINT st = d->dis.itemState;
    COLORREF bk = (st & (ODS_SELECTED | ODS_HOTLIGHT)) ? ((st & ODS_SELECTED) ? kDarkPushed : kDarkHot) : kDarkBar;
    COLORREF fg = (st & (ODS_INACTIVE | ODS_GRAYED | ODS_DISABLED)) ? kDarkGray : kDarkText;
    HBRUSH b = CreateSolidBrush(bk);
    FillRect(d->um.hdc, &d->dis.rcItem, b);
    DeleteObject(b);
    SetBkMode(d->um.hdc, TRANSPARENT);
    SetTextColor(d->um.hdc, fg);
    RECT r = d->dis.rcItem;
    if (systemIcon) {
        HICON icon = (HICON)SendMessageW(child, WM_GETICON, ICON_SMALL, 0);
        if (!icon) icon = (HICON)GetClassLongPtrW(child, GCLP_HICONSM);
        if (!icon) icon = (HICON)GetClassLongPtrW(child, GCLP_HICON);
        int n = std::min<int>({Dpi(16), r.right-r.left, r.bottom-r.top});
        if (icon && n > 0) DrawIconEx(d->um.hdc,(r.left+r.right-n)/2,(r.top+r.bottom-n)/2,icon,n,n,0,nullptr,DI_NORMAL);
        return true;
    }
    if (glyph) {
        const int side = std::min<int>({Dpi(10), r.right-r.left-2, r.bottom-r.top-2});
        if (side < 4) return true;
        int x = (r.left+r.right-side)/2, y = (r.top+r.bottom-side)/2;
        int right = x+side-1, bottom = y+side-1;
        int dcState = SaveDC(d->um.hdc);
        SelectObject(d->um.hdc, GetStockObject(DC_PEN));
        SetDCPenColor(d->um.hdc, fg);
        SelectObject(d->um.hdc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(d->um.hdc, bk);
        if (glyph == SC_MINIMIZE) {
            MoveToEx(d->um.hdc,x,bottom,nullptr); LineTo(d->um.hdc,right+1,bottom);
        } else if (glyph == SC_RESTORE) {
            int inset = std::max(2,side/4);
            Rectangle(d->um.hdc,x+inset,y,right+1,bottom-inset+1);
            Rectangle(d->um.hdc,x,y+inset,right-inset+1,bottom+1);
        } else {
            MoveToEx(d->um.hdc,x,y,nullptr); LineTo(d->um.hdc,right+1,bottom+1);
            MoveToEx(d->um.hdc,right,y,nullptr); LineTo(d->um.hdc,x-1,bottom+1);
        }
        RestoreDC(d->um.hdc,dcState);
        return true;
    }
    DrawTextW(d->um.hdc, text, -1, &r, DT_CENTER | DT_SINGLELINE | DT_VCENTER | ((st & ODS_NOACCEL) ? DT_HIDEPREFIX : 0));
    return true;
}

// メニューバーとクライアント領域の間に Windows が描く白い 1 本線を塗りつぶす
void DrawDarkMenuBarLine(HWND h) {
    MENUBARINFO mbi{ sizeof(mbi) };
    if (!GetMenu(h) || !GetMenuBarInfo(h, OBJID_MENU, 0, &mbi)) return;
    RECT wr; GetWindowRect(h, &wr);
    RECT cr; GetClientRect(h, &cr);
    MapWindowPoints(h, nullptr, (POINT*)&cr, 2);
    OffsetRect(&cr, -wr.left, -wr.top);
    RECT line{ cr.left, cr.top - 1, cr.right, cr.top };
    HDC dc = GetWindowDC(h);
    FillRect(dc, &line, DarkBarBrush());
    ReleaseDC(h, dc);
}

// ツールバー: 背景と、マウスを乗せた・押した・オンのボタンの背景を暗くする
LRESULT DarkToolbarCustomDraw(NMTBCUSTOMDRAW* cd) {
    switch (cd->nmcd.dwDrawStage) {
    case CDDS_PREPAINT:
        FillRect(cd->nmcd.hdc, &cd->nmcd.rc, DarkBarBrush());
        return CDRF_NOTIFYITEMDRAW;
    case CDDS_ITEMPREPAINT: {
        UINT s = cd->nmcd.uItemState;
        if (s & (CDIS_HOT | CDIS_SELECTED | CDIS_CHECKED)) {
            HBRUSH b = CreateSolidBrush((s & (CDIS_SELECTED | CDIS_CHECKED)) ? kDarkPushed : kDarkHot);
            FillRect(cd->nmcd.hdc, &cd->nmcd.rc, b);
            DeleteObject(b);
        }
        return TBCDRF_NOBACKGROUND | TBCDRF_NOEDGES | TBCDRF_NOOFFSET;
    }
    }
    return CDRF_DODEFAULT;
}
} // namespace

// スクロールバーなどを暗くする（後から作られるウィンドウにも呼ぶ）
void DarkMode_ApplyToWindow(HWND h) {
    if (!h) return;
    InitDarkApi();
    bool dark = g_set.darkMode;
    if (!(GetWindowLongW(h, GWL_STYLE) & WS_CHILD)) SetDarkTitleBar(h, dark);
    if (!s_allowDarkModeForWindow && !dark) return;
    if (s_allowDarkModeForWindow) s_allowDarkModeForWindow(h, dark);
    SetWindowTheme(h, dark ? L"DarkMode_Explorer" : nullptr, nullptr);
    SendMessageW(h, WM_THEMECHANGED, 0, 0);
}

void Toolbar_ApplyImages();

void DarkMode_Apply() {
    if (!g_hFrame) return;
    InitDarkApi();
    bool dark = g_set.darkMode;
    if (s_setPreferredAppMode) {
        s_setPreferredAppMode(dark ? PAM_ForceDark : PAM_Default);   // 右クリックメニュー
        if (s_flushMenuThemes) s_flushMenuThemes();
    }
    if (!s_darkWorkspaceBrush) s_darkWorkspaceBrush = CreateSolidBrush(kDarkWorkspace);
    if (!s_darkWindowBrush) s_darkWindowBrush = CreateSolidBrush(kDarkWindow);
    SetDarkTitleBar(g_hFrame, dark);
    if (g_hToolbar) {
        // ツールバー上端の区切り線（明るい線）はダークモードでは出さない
        LONG_PTR st = GetWindowLongPtrW(g_hToolbar, GWL_STYLE);
        LONG_PTR want = dark ? (st | CCS_NODIVIDER) : (st & ~(LONG_PTR)CCS_NODIVIDER);
        if (want != st) {
            SetWindowLongPtrW(g_hToolbar, GWL_STYLE, want);
            SetWindowPos(g_hToolbar, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            LayoutFrame();
        }
        Toolbar_ApplyImages();
    }
    DrawMenuBar(g_hFrame);
    if (g_hMDIClient) {
        SetClassLongPtrW(g_hMDIClient, GCLP_HBRBACKGROUND, (LONG_PTR)(dark ? s_darkWorkspaceBrush : (HBRUSH)(COLOR_APPWORKSPACE + 1)));
        DarkMode_ApplyToWindow(g_hMDIClient);
    }
    DarkMode_ApplyToWindow(Output_Hwnd());
    DarkMode_ApplyToWindow(BitImage_Hwnd());
    for (HexView* v : g_views) DarkMode_ApplyToWindow(v->hwnd);
    StructPane_ApplySettings();
    RefreshDialogThemes();
    // タイトルバーと各ウィンドウを描き直す
    SetWindowPos(g_hFrame, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    RedrawWindow(g_hFrame, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    BitImage_Update(true);
}

// ---------------------------------------------------------------------------
// ヘルプ (StirForge.chm)。hhctrl.ocx の HtmlHelpW を動的に呼び出す

typedef HWND (WINAPI* HtmlHelpWFn)(HWND, LPCWSTR, UINT, DWORD_PTR);
static HtmlHelpWFn HtmlHelpProc() {
    static HMODULE mod = nullptr;
    static HtmlHelpWFn fn = nullptr;
    if (!mod) {
        wchar_t sys[MAX_PATH];
        GetSystemDirectoryW(sys, MAX_PATH);
        mod = LoadLibraryW((std::wstring(sys) + L"\\hhctrl.ocx").c_str());
        if (mod) fn = (HtmlHelpWFn)GetProcAddress(mod, "HtmlHelpW");
    }
    return fn;
}

std::wstring HelpFilePath() { return ExeDir() + L"\\StirForge.chm"; }

void ShowHelp(const wchar_t* page) {
    std::wstring chm = HelpFilePath();
    if (GetFileAttributesW(chm.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MsgBox(g_hFrame, Fmt(L"ヘルプファイルが見つかりません。\n%s", chm.c_str()), MB_ICONEXCLAMATION);
        return;
    }
    HtmlHelpWFn hh = HtmlHelpProc();
    std::wstring target = chm;
    if (page && *page) target += std::wstring(L"::/") + page;
    HWND w = hh ? hh(GetDesktopWindow(), target.c_str(), HH_DISPLAY_TOPIC, 0) : nullptr;
    if (!w) { ShellExecuteW(g_hFrame, L"open", L"hh.exe", target.c_str(), nullptr, SW_SHOWNORMAL); return; }
    // HTML ヘルプの既定ウィンドウは小さすぎるので、小さいときはメインウィンドウに重ねて広げる
    RECT wr{}; GetWindowRect(w, &wr);
    if (wr.right - wr.left < Dpi(640) || wr.bottom - wr.top < Dpi(480)) {
        RECT fr{}; GetWindowRect(g_hFrame, &fr);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(MonitorFromWindow(g_hFrame, MONITOR_DEFAULTTONEAREST), &mi);
        const RECT& wa = mi.rcWork;
        int cw = std::min(Dpi(960), int(wa.right - wa.left));
        int ch = std::min(std::max(Dpi(640), int(fr.bottom - fr.top) - Dpi(40)), int(wa.bottom - wa.top));
        int x = fr.left + ((fr.right - fr.left) - cw) / 2, y = fr.top + ((fr.bottom - fr.top) - ch) / 2;
        x = std::max(int(wa.left), std::min(x, int(wa.right) - cw));
        y = std::max(int(wa.top), std::min(y, int(wa.bottom) - ch));
        SetWindowPos(w, nullptr, x, y, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void CloseHelp() {
    if (HtmlHelpWFn hh = HtmlHelpProc()) hh(nullptr, nullptr, HH_CLOSE_ALL, 0);
}

void RegisterModeless(HWND h) { s_modeless.push_back(h); }
void UnregisterModeless(HWND h) { s_modeless.erase(std::remove(s_modeless.begin(), s_modeless.end(), h), s_modeless.end()); }

// ---------------------------------------------------------------------------
// Status bar (ステータスバー): part 0 is the message pane, the others follow g_set.statusBar

static void PaintDarkStatus(HWND bar, HDC dc) {
    RECT client{};
    GetClientRect(bar, &client);
    int saved = SaveDC(dc);
    FillRect(dc, &client, DarkBarBrush());
    HFONT font = (HFONT)SendMessageW(bar, WM_GETFONT, 0, 0);
    SelectObject(dc, font ? (HGDIOBJ)font : GetStockObject(DEFAULT_GUI_FONT));
    SetTextColor(dc, kDarkText);
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, GetStockObject(DC_PEN));
    SetDCPenColor(dc, kDarkHot);
    bool grip = (GetWindowLongPtrW(bar, GWL_STYLE) & SBARS_SIZEGRIP) && !IsZoomed(GetAncestor(bar, GA_ROOT));
    int gripWidth = grip ? Dpi(16) : 0;
    int parts = (int)SendMessageW(bar, SB_GETPARTS, 0, 0);
    for (int i = 0; i < parts; ++i) {
        RECT r{};
        if (!SendMessageW(bar, SB_GETRECT, i, (LPARAM)&r)) continue;
        if (i) {
            MoveToEx(dc, r.left, r.top + Dpi(2), nullptr);
            LineTo(dc, r.left, r.bottom - Dpi(2));
        }
        r.left += Dpi(3);
        r.right = std::min<LONG>(r.right, client.right - gripWidth);
        if (r.right <= r.left) continue;
        int len = LOWORD(SendMessageW(bar, SB_GETTEXTLENGTHW, i, 0));
        if (!len) continue;
        std::wstring text(len+1, 0);
        SendMessageW(bar, SB_GETTEXTW, i, (LPARAM)text.data());
        DrawTextW(dc, text.c_str(), len, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    if (grip) {
        SetDCPenColor(dc, kDarkGray);
        for (int i = 1; i <= 3; ++i) {
            int span = Dpi(4*i);
            MoveToEx(dc, client.right-span-2, client.bottom-3, nullptr);
            LineTo(dc, client.right-2, client.bottom-3-span);
        }
    }
    RestoreDC(dc, saved);
}

static LRESULT CALLBACK StatusProc(HWND bar, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (g_set.darkMode) {
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_PAINT) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(bar, &ps);
            PaintDarkStatus(bar, dc);
            EndPaint(bar, &ps);
            return 0;
        }
        if (msg == WM_PRINTCLIENT) { PaintDarkStatus(bar, (HDC)wp); return 0; }
    }
    return DefSubclassProc(bar, msg, wp, lp);
}

void EnableStatusBarTheme(HWND bar) {
    SetWindowSubclass(bar, StatusProc, 1, 0);
}

static void SetupStatusParts() {
    if (!g_hStatus) return;
    HDC dc = GetDC(g_hStatus);
    HFONT f = (HFONT)SendMessageW(g_hStatus, WM_GETFONT, 0, 0);
    HGDIOBJ old = SelectObject(dc, f);
    const auto& items = g_set.statusBar;
    int n = std::max<int>(1, (int)items.size());
    std::vector<int> w(n, 0), widths(n, 0);
    int total = 0;
    for (int i = 1; i < n; i++) {
        const SbDef* d = SbDefOf(items[i]);
        const wchar_t* s = d ? d->sample : L"";
        SIZE sz{}; GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
        w[i] = sz.cx + Dpi(14);
        total += w[i];
    }
    SelectObject(dc, old);
    ReleaseDC(g_hStatus, dc);
    RECT rc; GetClientRect(g_hStatus, &rc);
    int x = std::max<int>(Dpi(100), rc.right - total - Dpi(18));
    widths[0] = n == 1 ? -1 : x;
    for (int i = 1; i < n; i++) { x += w[i]; widths[i] = x; }
    widths[n - 1] = -1;
    SendMessageW(g_hStatus, SB_SETPARTS, n, (LPARAM)widths.data());
}

static void SetStatus(int part, const std::wstring& s) {
    wchar_t cur[512] = {};
    if (SendMessageW(g_hStatus, SB_GETTEXTLENGTHW, part, 0) < 512) {
        SendMessageW(g_hStatus, SB_GETTEXTW, part, (LPARAM)cur);
        if (s == cur) return;   // avoid flicker: this runs on every key and caret move
    }
    SendMessageW(g_hStatus, SB_SETTEXTW, part, (LPARAM)s.c_str());
}

static std::wstring DecimalByteCount(uint64_t count) {
    std::wstring digits = std::to_wstring(count);
    for (size_t pos = digits.size(); pos > 3; pos -= 3)
        digits.insert(pos - 3, 1, L',');
    return digits;
}

static std::wstring StatusItemText(uint32_t id, HexView* v) {
    auto lock = [](int vk, const wchar_t* s) { return (GetKeyState(vk) & 1) ? std::wstring(s) : std::wstring(); };
    switch (id) {
    case SBI_CAPS: return lock(VK_CAPITAL, L"CAP");
    case SBI_NUM: return lock(VK_NUMLOCK, L"NUM");
    case SBI_SCRL: return lock(VK_SCROLL, L"SCRL");
    }
    if (!v) return L"";
    Document* d = v->doc.get();
    unsigned long long caret = v->caret, size = d->Size();
    bool ok = false;
    auto val = [&](int n) { return d->ReadValue(v->caret, n, &ok); };
    switch (id) {
    case SBI_OVR: return v->insertMode ? L"挿入" : L"上書";
    case SBI_READONLY: return d->readOnly ? L"編禁" : L"";
    case SBI_MODIFIED: return d->IsModified() ? L"更新" : L"";
    case SBI_ADDR16: return Fmt(L"0x%08llX", caret);
    case SBI_ADDR10: return Fmt(L"%llu", caret);
    case SBI_SIZE10: return DecimalByteCount(size) + L" Bytes";
    case SBI_SIZE16: return Fmt(L"0x%08llX Bytes", size);
    case SBI_BYTE10: { uint64_t x = val(1); return ok ? Fmt(L"B : %u", (unsigned)x) : L"B :"; }
    case SBI_BYTE16: { uint64_t x = val(1); return ok ? Fmt(L"B : 0x%02X", (unsigned)x) : L"B :"; }
    case SBI_WORD10: { uint64_t x = val(2); return ok ? Fmt(L"W : %u", (unsigned)x) : L"W :"; }
    case SBI_WORD16: { uint64_t x = val(2); return ok ? Fmt(L"W : 0x%04X", (unsigned)x) : L"W :"; }
    case SBI_DWORD10: { uint64_t x = val(4); return ok ? Fmt(L"DW : %u", (unsigned)x) : L"DW :"; }
    case SBI_DWORD16: { uint64_t x = val(4); return ok ? Fmt(L"DW : 0x%08X", (unsigned)x) : L"DW :"; }
    case SBI_FLOAT: {
        uint32_t x = (uint32_t)val(4); if (!ok) return L"f :";
        float fv; memcpy(&fv, &x, 4); return Fmt(L"f : %.6e", (double)fv);
    }
    case SBI_DOUBLE: {
        uint64_t x = val(8); if (!ok) return L"d :";
        double dv; memcpy(&dv, &x, 8); return Fmt(L"d : %.15e", dv);
    }
    case SBI_CHARSET: return CharsetName(d->charset);
    case SBI_BYTEORDER: return d->byteOrder == BO_BIG ? L"Big Endian" : L"Little Endian";
    }
    return L"";
}

void RebuildStatusBar() {
    if (!g_hStatus) return;
    SetupStatusParts();
    for (size_t i = 1; i < g_set.statusBar.size(); i++) SendMessageW(g_hStatus, SB_SETTEXTW, i, (LPARAM)L"");
    UpdateStatusBar();
}

void UpdateStatusBar() {
    if (!g_hStatus) return;
    HexView* v = ActiveView();
    if (!v) SetStatus(0, L"レディ");
    else if (v->HasSel()) {
        size_t s = v->SelStart(), e = v->SelEnd();
        SetStatus(0, Fmt(L"選択 : 0x%08llX～0x%08llX  0x%llX(%ls)Bytes", (unsigned long long)s,
            (unsigned long long)(e - 1), (unsigned long long)(e - s), DecimalByteCount(e - s).c_str()));
    } else SetStatus(0, v->selMode ? L"選択モード" : L"レディ");
    for (size_t i = 1; i < g_set.statusBar.size(); i++) SetStatus((int)i, StatusItemText(g_set.statusBar[i], v));
    StructPane_UpdateStatus();
}

void OnViewCaretChanged(HexView* v) {
    UpdateStatusBar();
    StructPane_OnCaret(v ? v : ActiveView());
    BitImage_Update(false);
}
void OnViewScrolled(HexView*) { BitImage_Update(false); }
void OnDocumentEdited(Document* doc) {
    UpdateStatusBar();
    StructPane_OnEdited(doc);
    if (g_set.realTimeImage) BitImage_Update(false);
}

// ---------------------------------------------------------------------------
// Layout of frame children (toolbar / status / panes / MDI client)

void LayoutFrame() {
    if (!g_hFrame || !g_hMDIClient) return;
    RECT rc; GetClientRect(g_hFrame, &rc);
    const int gap = Dpi(4);
    if (g_hToolbar && IsWindowVisible(g_hToolbar)) {
        SendMessageW(g_hToolbar, TB_AUTOSIZE, 0, 0);
        RECT r; GetWindowRect(g_hToolbar, &r);
        rc.top += r.bottom - r.top;
    }
    if (g_hStatus && IsWindowVisible(g_hStatus)) {
        SendMessageW(g_hStatus, WM_SIZE, 0, 0);
        RECT r; GetWindowRect(g_hStatus, &r);
        rc.bottom -= r.bottom - r.top;
        SetupStatusParts();
    }
    s_splitOut = s_splitStruct = s_splitBit = RECT{};
    HWND out = Output_Hwnd();
    if (out && IsWindowVisible(out)) {
        if (!s_outH) s_outH = Dpi(120);
        int h = std::min<int>(s_outH, std::max<int>(Dpi(40), (rc.bottom - rc.top) / 2));
        MoveWindow(out, rc.left, rc.bottom - h, rc.right - rc.left, h, TRUE);
        rc.bottom -= h;
        s_splitOut = { rc.left, rc.bottom - gap, rc.right, rc.bottom };
        rc.bottom -= gap;
    }
    HWND st = StructPane_Hwnd();
    if (st && IsWindowVisible(st)) {
        if (!s_structH) s_structH = Dpi(190);
        int h = std::min<int>(s_structH, std::max<int>(Dpi(60), (rc.bottom - rc.top) * 2 / 3));
        if (g_set.structBarTop) {
            MoveWindow(st, rc.left, rc.top, rc.right - rc.left, h, TRUE);
            rc.top += h;
            s_splitStruct = { rc.left, rc.top, rc.right, rc.top + gap };
            rc.top += gap;
        } else {
            MoveWindow(st, rc.left, rc.bottom - h, rc.right - rc.left, h, TRUE);
            rc.bottom -= h;
            s_splitStruct = { rc.left, rc.bottom - gap, rc.right, rc.bottom };
            rc.bottom -= gap;
        }
    }
    HWND bi = BitImage_Hwnd();
    if (bi && IsWindowVisible(bi) && BitImage_IsDocked()) {
        if (!s_bitW) s_bitW = BitImage_Width();
        int w = std::min<int>(s_bitW, std::max<int>(Dpi(40), (rc.right - rc.left) / 2));
        if (g_set.bitImageSide == 0) {
            MoveWindow(bi, rc.left, rc.top, w, rc.bottom - rc.top, TRUE);
            rc.left += w;
            s_splitBit = { rc.left, rc.top, rc.left + gap, rc.bottom };
            rc.left += gap;
        } else {
            MoveWindow(bi, rc.right - w, rc.top, w, rc.bottom - rc.top, TRUE);
            rc.right -= w;
            s_splitBit = { rc.right - gap, rc.top, rc.right, rc.bottom };
            rc.right -= gap;
        }
    }
    MoveWindow(g_hMDIClient, rc.left, rc.top, std::max<LONG>(0, rc.right - rc.left), std::max<LONG>(0, rc.bottom - rc.top), TRUE);
    // not while minimized: the client area is empty then
    if (!IsIconic(g_hFrame) && rc.right - rc.left > Dpi(50) && rc.bottom - rc.top > Dpi(50)) KeepViewsInside();
}

// ---------------------------------------------------------------------------
// Menus

static void UpdateFrameMenu() {
    HMENU want = g_views.empty() ? s_menuMain : s_menuDoc;
    if (GetMenu(g_hFrame) != want) {
        HMENU winMenu = g_views.empty() ? nullptr : s_windowMenu;
        SendMessageW(g_hMDIClient, WM_MDISETMENU, (WPARAM)want, (LPARAM)winMenu);
        DrawMenuBar(g_hFrame);
    }
}

static void RebuildMRU(HMENU menu) {
    int pos = -1;
    for (int i = 0, n = GetMenuItemCount(menu); i < n; i++) {
        UINT id = GetMenuItemID(menu, i);
        if (id >= ID_FILE_MRU_FIRST && id <= ID_FILE_MRU_LAST) { if (pos < 0) pos = i; DeleteMenu(menu, i, MF_BYPOSITION); i--; n--; }
    }
    if (pos < 0) return;
    int count = std::min<int>((int)g_set.mru.size(), g_set.mruNum);
    if (count == 0) {
        InsertMenuW(menu, pos, MF_BYPOSITION | MF_STRING | MF_GRAYED, ID_FILE_MRU_FIRST, L"最新のファイル");
        return;
    }
    for (int i = 0; i < count; i++) {
        std::wstring s = Fmt(L"&%d %s", (i + 1) % 10, g_set.mru[i].c_str());
        InsertMenuW(menu, pos + i, MF_BYPOSITION | MF_STRING, ID_FILE_MRU_FIRST + i, s.c_str());
    }
}

void AddToMRU(const std::wstring& path) {
    AddHistory(g_set.mru, path, 16);
}

static bool FrameCommandState(int id, bool& checked) {
    checked = false;
    switch (id) {
    case ID_VIEW_TOOLBAR: checked = g_hToolbar && IsWindowVisible(g_hToolbar); return true;
    case ID_VIEW_STATUSBAR: checked = g_hStatus && IsWindowVisible(g_hStatus); return true;
    case ID_VIEW_OUTPUT: checked = Output_Hwnd() && IsWindowVisible(Output_Hwnd()); return true;
    case ID_VIEW_BITIMAGE: checked = BitImage_Hwnd() && IsWindowVisible(BitImage_Hwnd()); return true;
    case ID_BITIMAGE_1BPP: case ID_BITIMAGE_2BPP: case ID_BITIMAGE_4BPP: case ID_BITIMAGE_8BPP:
        checked = g_set.bitImageDepth == (1 << (id - ID_BITIMAGE_1BPP));
        return true;
    case ID_BITIMAGE_FLOAT: checked = !BitImage_IsDocked(); return g_set.dockBitImage;
    case ID_BITIMAGE_DOCKLEFT: checked = BitImage_IsDocked() && g_set.bitImageSide == 0; return g_set.dockBitImage;
    case ID_BITIMAGE_DOCKRIGHT: checked = BitImage_IsDocked() && g_set.bitImageSide == 1; return g_set.dockBitImage;
    case ID_VIEW_STRUCT: case ID_EDIT_STRUCT: checked = StructPane_Visible(); return true;
    case ID_SEARCH_NEXT: case ID_SEARCH_PREV: return !g_set.searchHist.empty();
    case ID_FILE_SAVE: { HexView* v = ActiveView(); return v != nullptr; }
    }
    return true;
}

static void OnInitMenuPopup(HMENU menu);

bool IsCommandEnabledNow(int id) {
    bool checked = false;
    bool en = FrameCommandState(id, checked);
    HexView* v = ActiveView();
    if (en && v) { bool c2 = false; en = v->IsCommandEnabled(id, c2); }
    return en;
}

void RefreshMenuShortcuts() {
    KeyMap_UpdateMenuText(s_menuMain);
    KeyMap_UpdateMenuText(s_menuDoc);
    if (g_hFrame) DrawMenuBar(g_hFrame);
}

static void TrackResourcePopup(int menuId) {
    HMENU m = LoadMenuW(g_hInst, MAKEINTRESOURCEW(menuId));
    HMENU sub = GetSubMenu(m, 0);
    OnInitMenuPopup(sub);
    POINT pt;
    HexView* v = ActiveView();
    if (v && GetCaretPos(&pt)) { pt.y += g_cellH; ClientToScreen(v->hwnd, &pt); }
    else GetCursorPos(&pt);
    TrackPopupMenu(sub, TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hFrame, nullptr);
    DestroyMenu(m);
}

static void OnInitMenuPopup(HMENU menu) {
    HexView* v = ActiveView();
    RebuildMRU(menu);
    for (int i = 0, n = GetMenuItemCount(menu); i < n; i++) {
        UINT id = GetMenuItemID(menu, i);
        if (id == (UINT)-1 || id == 0) continue;
        if (id >= ID_FILE_MRU_FIRST && id <= ID_FILE_MRU_LAST) continue;
        bool checked = false, en = FrameCommandState((int)id, checked);
        if (en && v) { bool c2 = false; en = v->IsCommandEnabled((int)id, c2); checked = checked || c2; }
        EnableMenuItem(menu, id, MF_BYCOMMAND | (en ? MF_ENABLED : MF_GRAYED));
        CheckMenuItem(menu, id, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
    }
}

// ---------------------------------------------------------------------------
// File handling

static std::wstring ResolveLink(const std::wstring& path) {
    if (lstrcmpiW(PathFindExtensionW(path.c_str()), L".lnk") != 0 || g_set.openLinkFile) return path;
    std::wstring result = path;
    IShellLinkW* sl = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) {
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf)))) {
            if (SUCCEEDED(pf->Load(path.c_str(), STGM_READ))) {
                wchar_t target[MAX_PATH];
                if (SUCCEEDED(sl->GetPath(target, MAX_PATH, nullptr, 0)) && target[0]) result = target;
            }
            pf->Release();
        }
        sl->Release();
    }
    return result;
}

static std::wstring s_lastDir;

bool GetOpenFile(HWND owner, std::wstring& path, const wchar_t* title) {
    wchar_t buf[32768] = {};
    OPENFILENAMEW ofn{ sizeof(ofn) };
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"すべてのファイル (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = _countof(buf);
    ofn.lpstrTitle = title;
    std::wstring init = g_set.useHomeFolder && !g_set.homeFolder.empty() && s_lastDir.empty() ? g_set.homeFolder : s_lastDir;
    ofn.lpstrInitialDir = init.empty() ? nullptr : init.c_str();
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER | (g_set.openLinkFile ? OFN_NODEREFERENCELINKS : 0);
    if (!GetOpenFileNameW(&ofn)) return false;
    path = buf;
    s_lastDir = path.substr(0, ofn.nFileOffset);
    return true;
}

bool GetSaveFile(HWND owner, std::wstring& path, const wchar_t* title, const wchar_t* defExt) {
    wchar_t buf[MAX_PATH * 4] = {};
    wcsncpy_s(buf, path.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{ sizeof(ofn) };
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"すべてのファイル (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = _countof(buf);
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = defExt;
    std::wstring init = g_set.useHomeFolder && !g_set.homeFolder.empty() && s_lastDir.empty() ? g_set.homeFolder : s_lastDir;
    ofn.lpstrInitialDir = init.empty() ? nullptr : init.c_str();
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_EXPLORER | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return false;
    path = buf;
    s_lastDir = path.substr(0, ofn.nFileOffset);
    return true;
}

void ActivateView(HexView* v) {
    if (!v) return;
    SendMessageW(g_hMDIClient, WM_MDIACTIVATE, (WPARAM)v->hwnd, 0);
    if (IsIconic(v->hwnd)) SendMessageW(g_hMDIClient, WM_MDIRESTORE, (WPARAM)v->hwnd, 0);
    SetFocus(v->hwnd);
}

HexView* OpenFile(const std::wstring& pathIn, bool allowDuplicate) {
    wchar_t full[MAX_PATH * 4];
    GetFullPathNameW(pathIn.c_str(), _countof(full), full, nullptr);
    std::wstring path = ResolveLink(full);
    if (!allowDuplicate) {
        for (auto& d : g_docs) {
            if (!d->path.empty() && lstrcmpiW(d->path.c_str(), path.c_str()) == 0) {
                auto vs = ViewsOf(d.get());
                if (!vs.empty()) { ActivateView(vs[0]); return vs[0]; }
            }
        }
    }
    auto doc = std::make_shared<Document>();
    if (!doc->Load(path, g_hFrame)) return nullptr;
    HexView* v = CreateView(doc);
    if (!v) return nullptr;
    uint64_t addr;
    if (g_set.restoreCaret && LoadCaretMemory(path, addr) && addr <= doc->Size()) v->SetCaret((size_t)addr);
    AddToMRU(path);
    UpdateFrameMenu();
    UpdateStatusBar();
    return v;
}

HexView* NewDocument() {
    auto doc = std::make_shared<Document>();
    doc->readOnly = g_set.alwaysEditNew ? false : g_set.disableOpen;
    doc->openInsert = true;
    doc->openChar = g_set.charOpen;
    HexView* v = CreateView(doc);
    UpdateFrameMenu();
    UpdateStatusBar();
    return v;
}

bool SaveDocument(Document* doc, bool saveAs, HWND owner) {
    std::wstring path = doc->path;
    if (saveAs || path.empty()) {
        if (path.empty()) path = doc->untitledName;
        if (!GetSaveFile(owner, path, L"名前を付けて保存")) return false;
    }
    if (!doc->Save(path, owner)) return false;
    AddToMRU(path);
    UpdateViewTitles(doc);
    InvalidateDocViews(doc);
    UpdateStatusBar();
    return true;
}

bool QueryCloseDocument(Document* doc, HWND owner) {
    if (!doc->IsModified()) return true;
    for (HexView* v : ViewsOf(doc)) { ActivateView(v); break; }
    int r = MsgBox(owner, Fmt(L"%s への変更を保存しますか?", doc->DisplayName(true).c_str()), MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) return SaveDocument(doc, false, owner);
    return true;
}

static void DestroyAllViews() {
    while (!g_views.empty()) SendMessageW(g_hMDIClient, WM_MDIDESTROY, (WPARAM)g_views.back()->hwnd, 0);
    UpdateFrameMenu();
}

static bool CloseAll(int mode /*0:ask 1:save 2:discard*/) {
    for (auto d : std::vector<std::shared_ptr<Document>>(g_docs)) {
        if (mode == 0 && !QueryCloseDocument(d.get(), g_hFrame)) return false;
        if (mode == 1 && d->IsModified() && !SaveDocument(d.get(), false, g_hFrame)) return false;
    }
    DestroyAllViews();
    return true;
}

// ウィンドウサイズ補正: width to the content, height to whole rows. Also used when a view opens,
// as the original sizes a new window to its content width.
void FitViewWindow(HexView* v) {
    if (!v || IsIconic(v->hwnd)) return;
    // 最大化中は、元に戻したときの位置・サイズ（復元位置）を内容に合わせる。
    // 最大化中に開いたウィンドウの復元サイズは既定値（MDI クライアントの大部分）のままなので、
    // ここで直さないと最大化を解除したときに大きすぎるウィンドウになる。
    bool zoomed = IsZoomed(v->hwnd) != FALSE;
    DWORD style = (DWORD)GetWindowLongW(v->hwnd, GWL_STYLE) & ~WS_MAXIMIZE, ex = (DWORD)GetWindowLongW(v->hwnd, GWL_EXSTYLE);
    RECT nc{ 0, 0, 0, 0 };
    AdjustWindowRectEx(&nc, style, FALSE, ex);
    WINDOWPLACEMENT wp{ sizeof(wp) };
    RECT win;                                   // 通常表示時の位置（MDI クライアント座標）
    if (zoomed) { GetWindowPlacement(v->hwnd, &wp); win = wp.rcNormalPosition; }
    else { GetWindowRect(v->hwnd, &win); MapWindowPoints(nullptr, g_hMDIClient, (POINT*)&win, 2); }
    int clientH = (int)(win.bottom - win.top) - (int)(nc.bottom - nc.top);
    int wantW = v->TotalCols() * g_cellW;
    int rows = std::max(1, (clientH - g_cellH) / g_cellH);
    int wantH = g_cellH + rows * g_cellH;
    RECT wr{ 0, 0, wantW, wantH };
    AdjustWindowRectEx(&wr, style, FALSE, ex);
    wr.right += GetSystemMetrics(SM_CXVSCROLL);
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    // keep the window inside the MDI client area
    RECT client; GetClientRect(g_hMDIClient, &client);
    w = std::min(w, (int)client.right - std::max(0, (int)win.left));
    if (zoomed) {
        wp.rcNormalPosition.right = wp.rcNormalPosition.left + w;
        wp.rcNormalPosition.bottom = wp.rcNormalPosition.top + h;
        wp.flags = 0;
        wp.showCmd = SW_SHOWMAXIMIZED;
        SetWindowPlacement(v->hwnd, &wp);
        return;
    }
    SetWindowPos(v->hwnd, nullptr, 0, 0, w, h, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void AdjustWindowSize() { FitViewWindow(ActiveView()); }

// ---------------------------------------------------------------------------
// Toolbar (ツールバー): built from g_set.toolBar with the original's button images

// Button images: 64x60 full-color vector drawings of the original's 54 buttons (IDB_TOOLBAR_COLOR,
// made by tools\MakeToolbar.ps1), scaled down with an area average to 16x15 times the
// whole-number scale below (2x at 175%, i.e. 32x30: a little larger than the original looks).
SIZE ToolbarImageSize() { int width = Dpi(g_set.toolbarIconWidth); return { width, MulDiv(width, 15, 16) }; }

// Area-average resampling of one BGRA (straight alpha) image; works for enlarging too.
static void ResampleBgra(const uint8_t* src, int sw, int sh, int sstride, uint8_t* dst, int dw, int dh) {
    const double fx = (double)sw / dw, fy = (double)sh / dh;
    for (int ty = 0; ty < dh; ty++) {
        double y0 = ty * fy, y1 = y0 + fy;
        for (int tx = 0; tx < dw; tx++) {
            double x0 = tx * fx, x1 = x0 + fx;
            double acc[4] = {}, area = 0;
            for (int sy = (int)y0; sy < (int)std::ceil(y1) && sy < sh; sy++) {
                double wy = std::min<double>(y1, sy + 1) - std::max<double>(y0, sy);
                for (int sx = (int)x0; sx < (int)std::ceil(x1) && sx < sw; sx++) {
                    double w = wy * (std::min<double>(x1, sx + 1) - std::max<double>(x0, sx));
                    const uint8_t* p = src + sy * sstride + sx * 4;
                    double a = p[3] / 255.0 * w;   // premultiply while averaging
                    acc[0] += p[0] * a; acc[1] += p[1] * a; acc[2] += p[2] * a; acc[3] += a;
                    area += w;
                }
            }
            uint8_t* q = dst + (ty * dw + tx) * 4;
            if (acc[3] <= 0) { q[0] = q[1] = q[2] = q[3] = 0; continue; }
            for (int c = 0; c < 3; c++) q[c] = (uint8_t)std::min(255.0, acc[c] / acc[3] + 0.5);
            q[3] = (uint8_t)std::min(255.0, acc[3] / area * 255.0 + 0.5);
        }
    }
}

// ダークモード用: 暗い色 (輪郭など) を明るく持ち上げ、絵の周りに薄い明るい縁取りを付けて、暗い背景でも形が分かるようにする
static void DarkenFriendly(std::vector<uint8_t>& px, int cx, int cy) {
    for (size_t k = 0; k < px.size(); k += 4) {
        int lum = (px[k] * 29 + px[k + 1] * 150 + px[k + 2] * 77) >> 8;
        if (lum < 130) {
            int f = (130 - lum) * 50 / 130;   // 0～50 %
            for (int c = 0; c < 3; c++) px[k + c] = (uint8_t)(px[k + c] + (255 - px[k + c]) * f / 100);
        }
    }
    std::vector<uint8_t> out(px);
    for (int y = 0; y < cy; y++)
        for (int x = 0; x < cx; x++) {
            int amax = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int sx = x + dx, sy = y + dy;
                    if (sx >= 0 && sy >= 0 && sx < cx && sy < cy) amax = std::max<int>(amax, px[((size_t)sy * cx + sx) * 4 + 3]);
                }
            const uint8_t* s = &px[((size_t)y * cx + x) * 4];
            uint8_t* d = &out[((size_t)y * cx + x) * 4];
            double fa = s[3] / 255.0, ha = amax / 255.0 * 0.30 * (1 - fa), oa = fa + ha;   // 縁取り (明るい灰青) の上に絵を重ねる
            if (oa <= 0) { d[0] = d[1] = d[2] = d[3] = 0; continue; }
            const double halo[3] = { 245, 232, 225 };   // B, G, R
            for (int c = 0; c < 3; c++) d[c] = (uint8_t)std::min(255.0, (s[c] * fa + halo[c] * ha) / oa + 0.5);
            d[3] = (uint8_t)std::min(255.0, oa * 255 + 0.5);
        }
    px.swap(out);
}

HIMAGELIST CreateToolbarImageList(SIZE size, bool disabled, bool dark) {
    HBITMAP src = (HBITMAP)LoadImageW(g_hInst, MAKEINTRESOURCEW(IDB_TOOLBAR_COLOR), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
    if (!src) return nullptr;
    DIBSECTION ds{};
    if (GetObjectW(src, sizeof(ds), &ds) != sizeof(ds) || ds.dsBm.bmBitsPixel != 32 || !ds.dsBm.bmBits) { DeleteObject(src); return nullptr; }
    const int W = ds.dsBm.bmWidth, H = ds.dsBm.bmHeight, n = W / 64;
    // copy to top-down rows
    std::vector<uint8_t> all((size_t)W * H * 4);
    const uint8_t* bits = (const uint8_t*)ds.dsBm.bmBits;
    bool bottomUp = ds.dsBmih.biHeight > 0;
    for (int y = 0; y < H; y++) memcpy(&all[(size_t)y * W * 4], bits + (size_t)(bottomUp ? H - 1 - y : y) * ds.dsBm.bmWidthBytes, (size_t)W * 4);
    DeleteObject(src);

    const int cx = size.cx, cy = size.cy;
    HIMAGELIST il = ImageList_Create(cx, cy, ILC_COLOR32, n, 0);
    std::vector<uint8_t> one((size_t)cx * cy * 4);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = cx;
    bi.bmiHeader.biHeight = -cy;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    HBITMAP mask = CreateBitmap(cx, cy, 1, 1, nullptr);
    {   // all-zero mask: the alpha channel decides
        HDC mdc = CreateCompatibleDC(nullptr);
        HGDIOBJ o = SelectObject(mdc, mask);
        PatBlt(mdc, 0, 0, cx, cy, BLACKNESS);
        SelectObject(mdc, o);
        DeleteDC(mdc);
    }
    for (int i = 0; i < n; i++) {
        ResampleBgra(&all[(size_t)i * 64 * 4], 64, H, W * 4, one.data(), cx, cy);
        if (disabled) {
            for (size_t k = 0; k < one.size(); k += 4) {
                int lum = (one[k] * 29 + one[k + 1] * 150 + one[k + 2] * 77) >> 8;
                uint8_t v = dark ? (uint8_t)(80 + lum * 90 / 255) : (uint8_t)(110 + lum * 120 / 255);
                one[k] = one[k + 1] = one[k + 2] = v;
                one[k + 3] = (uint8_t)(one[k + 3] * (dark ? 50 : 45) / 100);
            }
        } else if (dark) {
            DarkenFriendly(one, cx, cy);
        }
        void* p = nullptr;
        HBITMAP color = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &p, nullptr, 0);
        if (!color) continue;
        memcpy(p, one.data(), one.size());
        ICONINFO ii{ TRUE, 0, 0, mask, color };
        HICON ic = CreateIconIndirect(&ii);
        ImageList_AddIcon(il, ic);
        DestroyIcon(ic);
        DeleteObject(color);
    }
    DeleteObject(mask);
    return il;
}

// Plain function name for a command ("切り取り(&T)" -> "切り取り").
std::wstring CommandTitle(UINT cmd) {
    std::wstring s = FuncName(CommandFunc(cmd));
    size_t p = s.find(L"(&");
    if (p != std::wstring::npos) s.erase(p);
    s.erase(std::remove(s.begin(), s.end(), L'&'), s.end());
    while (!s.empty() && (s.back() == L'.' || s.back() == L'…' || s.back() == L' ')) s.pop_back();
    return s;
}

void RebuildToolbar() {
    if (!g_hToolbar) return;
    SendMessageW(g_hToolbar, WM_SETREDRAW, FALSE, 0);
    while (SendMessageW(g_hToolbar, TB_BUTTONCOUNT, 0, 0) > 0) SendMessageW(g_hToolbar, TB_DELETEBUTTON, 0, 0);
    SIZE icon = ToolbarImageSize();
    SendMessageW(g_hToolbar, TB_SETBITMAPSIZE, 0, MAKELPARAM(icon.cx, icon.cy));
    std::vector<TBBUTTON> btns;
    for (uint32_t cmd : g_set.toolBar) {
        TBBUTTON t{};
        int img = TbImageOf(cmd);
        if (cmd == 0 || img < 0) { t.fsStyle = BTNS_SEP; }
        else { t.iBitmap = img; t.idCommand = (int)cmd; t.fsState = TBSTATE_ENABLED; t.fsStyle = BTNS_BUTTON; }
        btns.push_back(t);
    }
    if (!btns.empty()) SendMessageW(g_hToolbar, TB_ADDBUTTONS, btns.size(), (LPARAM)btns.data());
    SendMessageW(g_hToolbar, TB_AUTOSIZE, 0, 0);
    SendMessageW(g_hToolbar, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_hToolbar, nullptr, TRUE);
}

// ツールバーの画像を現在の表示モード (通常/ダーク) 用に作り直す。古い画像リストは破棄する
void Toolbar_ApplyImages() {
    if (!g_hToolbar) return;
    SIZE s = ToolbarImageSize();
    bool dark = g_set.darkMode;
    HIMAGELIST oldN = (HIMAGELIST)SendMessageW(g_hToolbar, TB_SETIMAGELIST, 0, (LPARAM)CreateToolbarImageList(s, false, dark));
    HIMAGELIST oldD = (HIMAGELIST)SendMessageW(g_hToolbar, TB_SETDISABLEDIMAGELIST, 0, (LPARAM)CreateToolbarImageList(s, true, dark));
    if (oldN) ImageList_Destroy(oldN);
    if (oldD) ImageList_Destroy(oldD);
    InvalidateRect(g_hToolbar, nullptr, TRUE);
}

static void CreateToolbar(HWND parent) {
    g_hToolbar = CreateWindowExW(0, TOOLBARCLASSNAMEW, nullptr,
        WS_CHILD | TBSTYLE_FLAT | TBSTYLE_TOOLTIPS | CCS_TOP | (g_set.darkMode ? CCS_NODIVIDER : 0), 0, 0, 0, 0, parent, (HMENU)1001, g_hInst, nullptr);
    SendMessageW(g_hToolbar, TB_BUTTONSTRUCTSIZE, sizeof(TBBUTTON), 0);
    SIZE s = ToolbarImageSize();
    SendMessageW(g_hToolbar, TB_SETBITMAPSIZE, 0, MAKELPARAM(s.cx, s.cy));
    RebuildToolbar();
    if (g_set.showToolBar) ShowWindow(g_hToolbar, SW_SHOW);
}

static void UpdateToolbarState() {
    if (!g_hToolbar || !IsWindowVisible(g_hToolbar)) return;
    HexView* v = ActiveView();
    for (uint32_t cmd : g_set.toolBar) {
        if (!cmd) continue;
        bool checked = false, en = FrameCommandState((int)cmd, checked);
        bool global = cmd == ID_FILE_NEW || cmd == ID_FILE_OPEN || cmd == ID_APP_EXIT || cmd == ID_HELP_TOPICS ||
                      cmd == ID_SEARCH_BGREP || cmd == ID_TOOL_RUN;
        if (v) { bool c = false; en = en && v->IsCommandEnabled((int)cmd, c); checked = checked || c; }
        else if (!global) en = false;
        SendMessageW(g_hToolbar, TB_ENABLEBUTTON, cmd, MAKELONG(en ? TRUE : FALSE, 0));
        SendMessageW(g_hToolbar, TB_CHECKBUTTON, cmd, MAKELONG(checked ? TRUE : FALSE, 0));
    }
}

// ---------------------------------------------------------------------------
// Commands

static void ShowPane(HWND h, bool show) {
    if (!h) return;
    ShowWindow(h, show ? SW_SHOW : SW_HIDE);
    LayoutFrame();
}

static void OnFrameCommand(int id) {
    HexView* v = ActiveView();
    switch (id) {
    case ID_FILE_NEW: NewDocument(); return;
    case ID_FILE_OPEN: {
        std::wstring p;
        if (GetOpenFile(g_hFrame, p)) OpenFile(p);
        return;
    }
    case ID_FILE_CLOSE: if (v) SendMessageW(v->hwnd, WM_CLOSE, 0, 0); return;
    case ID_FILE_SAVE: if (v) SaveDocument(v->doc.get(), false, g_hFrame); return;
    case ID_FILE_SAVE_AS: if (v) SaveDocument(v->doc.get(), true, g_hFrame); return;
    case ID_FILE_SAVECLOSE:
        if (v && (!v->doc->IsModified() || SaveDocument(v->doc.get(), false, g_hFrame)))
            for (HexView* x : ViewsOf(v->doc.get())) SendMessageW(g_hMDIClient, WM_MDIDESTROY, (WPARAM)x->hwnd, 0);
        UpdateFrameMenu();
        return;
    case ID_FILE_CLOSEALL: CloseAll(0); return;
    case ID_FILE_SAVEALL:
        for (auto& d : std::vector<std::shared_ptr<Document>>(g_docs))
            if (d->IsModified() && !SaveDocument(d.get(), false, g_hFrame)) break;
        return;
    case ID_FILE_DISCARDALL:
        if (MsgBox(g_hFrame, L"現在開いている全てのファイルを破棄します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) DestroyAllViews();
        return;
    case ID_FILE_SAVEALL_EXIT: if (CloseAll(1)) PostMessageW(g_hFrame, WM_CLOSE, 0, 0); return;
    case ID_FILE_DISCARDALL_EXIT:
        if (MsgBox(g_hFrame, L"現在開いている全てのファイルを破棄します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) { DestroyAllViews(); PostMessageW(g_hFrame, WM_CLOSE, 0, 0); }
        return;
    case ID_FILE_DUMP: DoDumpSave(); return;
    case ID_EDIT_SAVESEL: DoSaveSelection(); return;
    case ID_APP_EXIT: PostMessageW(g_hFrame, WM_CLOSE, 0, 0); return;
    case ID_APP_ABOUT: DoAbout(); return;
    case ID_HELP_TOPICS: ShowHelp(); return;
    case ID_EDIT_FIND: DoFindDialog(0); return;
    case ID_EDIT_REPLACE: DoFindDialog(1); return;
    case ID_SEARCH_MISMATCH: DoFindDialog(2); return;
    case ID_SEARCH_PREV_DLG: DoFindDialog(0, true); return;
    case ID_SEARCH_MODAL: DoFindDialog(0, false, true); return;
    case ID_SEARCH_MODAL_PREV: DoFindDialog(0, true, true); return;
    case ID_SEARCH_MISMATCH_PREV: DoFindDialog(2, true); return;
    case ID_SEARCH_MISMATCH_MODAL: DoFindDialog(2, false, true); return;
    case ID_SEARCH_MISMATCH_MODAL_PREV: DoFindDialog(2, true, true); return;
    case ID_CS_MENU: if (v) TrackResourcePopup(IDR_POPUP_CHARSET); return;
    case ID_BO_MENU: if (v) TrackResourcePopup(IDR_POPUP_BYTEORDER); return;
    case ID_SEARCH_NEXT: SearchAgain(true); return;
    case ID_SEARCH_PREV: SearchAgain(false); return;
    case ID_SEARCH_COMPARE: DoCompareDialog(); return;
    case ID_SEARCH_BGREP: DoBgrep(); return;
    case ID_SEARCH_SYNC: DoSyncScroll(); return;
    case ID_JUMP_ADDRESS: DoGotoDialog(); return;
    case ID_EDIT_FILL: DoFillDialog(); return;
    case ID_MARK_LIST: DoMarkList(); return;
    case ID_SEL_RANGE: DoSelectRange(); return;
    case ID_EDIT_STRUCT: case ID_VIEW_STRUCT:
        StructPane_Show(!StructPane_Visible());
        LayoutFrame();
        return;
    case ID_EDIT_STRUCT_CARET:
        if (v) { StructPane_Show(true); LayoutFrame(); StructPane_SetAddress(v->doc.get(), v->caret); }
        return;
    case ID_WINDOW_NEW:
        if (v) { CreateView(v->doc); UpdateViewTitles(v->doc.get()); }
        return;
    case ID_WINDOW_CASCADE: SendMessageW(g_hMDIClient, WM_MDICASCADE, 0, 0); return;
    case ID_WINDOW_TILE_HORZ: SendMessageW(g_hMDIClient, WM_MDITILE, MDITILE_HORIZONTAL, 0); return;
    case ID_WINDOW_TILE_VERT: SendMessageW(g_hMDIClient, WM_MDITILE, MDITILE_VERTICAL, 0); return;
    case ID_WINDOW_ARRANGE: SendMessageW(g_hMDIClient, WM_MDIICONARRANGE, 0, 0); return;
    case ID_WINDOW_NEXT: if (v) SendMessageW(g_hMDIClient, WM_MDINEXT, (WPARAM)v->hwnd, 0); return;
    case ID_WINDOW_LIST: DoWindowList(); return;
    case ID_WINDOW_ADJUST: AdjustWindowSize(); return;
    case ID_OPT_SETTINGS: DoSettings(); return;
    case ID_OPT_EXT: DoExtSettings(); return;
    case ID_TOOL_RUN: DoRunDialog(); return;
    case ID_VIEW_TOOLBAR:
        g_set.showToolBar = !IsWindowVisible(g_hToolbar);
        ShowPane(g_hToolbar, g_set.showToolBar);
        return;
    case ID_VIEW_STATUSBAR:
        g_set.showStatusBar = !IsWindowVisible(g_hStatus);
        ShowPane(g_hStatus, g_set.showStatusBar);
        return;
    case ID_VIEW_OUTPUT:
        g_set.showOutput = !IsWindowVisible(Output_Hwnd());
        ShowPane(Output_Hwnd(), g_set.showOutput);
        return;
    case ID_VIEW_BITIMAGE:
        g_set.showBitImage = !IsWindowVisible(BitImage_Hwnd());
        if (g_set.showBitImage && !BitImage_IsDocked()) { ShowWindow(BitImage_Hwnd(), SW_SHOWNOACTIVATE); LayoutFrame(); }
        else ShowPane(BitImage_Hwnd(), g_set.showBitImage);
        BitImage_Update(true);
        return;
    case ID_BITIMAGE_FLOAT: BitImage_SetDock(false, g_set.bitImageSide); return;
    case ID_BITIMAGE_DOCKLEFT: BitImage_SetDock(true, 0); return;
    case ID_BITIMAGE_DOCKRIGHT: BitImage_SetDock(true, 1); return;
    case ID_BITIMAGE_1BPP: case ID_BITIMAGE_2BPP: case ID_BITIMAGE_4BPP: case ID_BITIMAGE_8BPP:
        g_set.bitImageDepth = 1 << (id - ID_BITIMAGE_1BPP);
        BitImage_Update(true);
        return;
    case ID_BITIMAGE_REFRESH: BitImage_Update(true); return;
    case ID_OUTPUT_CLEAR: case ID_OUTPUT_COPY: case ID_OUTPUT_TAGJUMP: Output_Command(id); return;
    case ID_SE_EDIT: case ID_SE_ITEM_DEFAULT: case ID_SE_ITEM_SDEC: case ID_SE_ITEM_UDEC: case ID_SE_ITEM_HEX:
    case ID_SE_ALL_DEFAULT: case ID_SE_ALL_SDEC: case ID_SE_ALL_UDEC: case ID_SE_ALL_HEX:
        StructPane_Command(id); return;
    }
    if (id >= ID_USERMENU_FIRST && id < ID_USERMENU_FIRST + 10) { KeyMap_ShowUserMenu(id - ID_USERMENU_FIRST); return; }
    if (id >= ID_TWOSTROKE_FIRST && id < ID_TWOSTROKE_FIRST + 3) { KeyMap_StartTwoStroke(id - ID_TWOSTROKE_FIRST); return; }
    if (id >= ID_FILE_MRU_FIRST && id <= ID_FILE_MRU_LAST) {
        size_t i = id - ID_FILE_MRU_FIRST;
        if (i < g_set.mru.size()) {
            std::wstring p = g_set.mru[i];
            if (!OpenFile(p)) {
                g_set.mru.erase(g_set.mru.begin() + i);
            }
        }
        return;
    }
    if (v) v->OnCommand(id);
}

static void OnSplitterDrag(POINT pt) {
    RECT rc; GetClientRect(g_hFrame, &rc);
    if (s_dragSplit == 1) {
        RECT r; GetWindowRect(Output_Hwnd(), &r); MapWindowPoints(nullptr, g_hFrame, (POINT*)&r, 2);
        s_outH = std::max<int>(Dpi(30), r.bottom - pt.y);
    } else if (s_dragSplit == 2) {
        RECT r; GetWindowRect(StructPane_Hwnd(), &r); MapWindowPoints(nullptr, g_hFrame, (POINT*)&r, 2);
        s_structH = g_set.structBarTop ? std::max<int>(Dpi(40), pt.y - r.top) : std::max<int>(Dpi(40), r.bottom - pt.y);
    } else if (s_dragSplit == 3) {
        RECT r; GetWindowRect(BitImage_Hwnd(), &r); MapWindowPoints(nullptr, g_hFrame, (POINT*)&r, 2);
        s_bitW = g_set.bitImageSide == 0 ? std::max<int>(Dpi(30), pt.x - r.left) : std::max<int>(Dpi(30), r.right - pt.x);
    }
    LayoutFrame();
}

static LRESULT CALLBACK FrameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        g_hFrame = hwnd;
        CLIENTCREATESTRUCT ccs{};
        ccs.hWindowMenu = nullptr;
        ccs.idFirstChild = 0xFF00;
        g_hMDIClient = CreateWindowExW(WS_EX_CLIENTEDGE, L"MDICLIENT", nullptr,
            WS_CHILD | WS_CLIPCHILDREN | WS_VSCROLL | WS_HSCROLL | WS_VISIBLE, 0, 0, 0, 0, hwnd, (HMENU)0xCAC, g_hInst, &ccs);
        CreateToolbar(hwnd);
        g_hStatus = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr, WS_CHILD | SBARS_SIZEGRIP, 0, 0, 0, 0, hwnd, (HMENU)1002, g_hInst, nullptr);
        EnableStatusBarTheme(g_hStatus);
        if (g_set.showStatusBar) ShowWindow(g_hStatus, SW_SHOW);
        Output_Create(hwnd);
        if (g_set.showOutput) ShowWindow(Output_Hwnd(), SW_SHOW);
        StructPane_Create(hwnd);
        BitImage_Create(hwnd);
        if (g_set.showBitImage) {
            if (BitImage_IsDocked()) ShowWindow(BitImage_Hwnd(), SW_SHOW);
            else PostMessageW(hwnd, WM_APP_SHOWBITIMAGE, 0, 0);   // the floating window waits until the frame is shown
        }
        DragAcceptFiles(hwnd, TRUE);
        DarkMode_Apply();
        SetupStatusParts();
        UpdateStatusBar();
        return 0;
    }
    case WM_SIZE:
        LayoutFrame();
        return 0;
    case WM_SETCURSOR:
        if ((HWND)wp == hwnd && LOWORD(lp) == HTCLIENT) {
            POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
            if (PtInRect(&s_splitOut, pt) || PtInRect(&s_splitStruct, pt)) { SetCursor(LoadCursorW(nullptr, IDC_SIZENS)); return TRUE; }
            if (PtInRect(&s_splitBit, pt)) { SetCursor(LoadCursorW(nullptr, IDC_SIZEWE)); return TRUE; }
        }
        break;
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        s_dragSplit = PtInRect(&s_splitOut, pt) ? 1 : PtInRect(&s_splitStruct, pt) ? 2 : PtInRect(&s_splitBit, pt) ? 3 : 0;
        if (s_dragSplit) SetCapture(hwnd);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (s_dragSplit && GetCapture() == hwnd) OnSplitterDrag(POINT{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
        return 0;
    case WM_LBUTTONUP:
        if (s_dragSplit) { s_dragSplit = 0; ReleaseCapture(); }
        return 0;
    case WM_INITMENUPOPUP:
        if (!HIWORD(lp)) OnInitMenuPopup((HMENU)wp);
        break;
    case WM_COMMAND:
        // 0xF000 以上は DefFrameProc に任せる: 最大化したドキュメントのメニューバー上のボタン・システムメニュー
        // (SC_MINIMIZE / SC_RESTORE / SC_CLOSE など) と、ウィンドウメニューのドキュメント一覧 (0xFF00～)
        if (LOWORD(wp) >= 0xF000) break;
        if (lp && (HWND)lp != g_hToolbar) return 0; // control notifications (output list etc.)
        OnFrameCommand(LOWORD(wp));
        UpdateToolbarState();
        return 0;
    case WM_NOTIFY: {
        auto nm = (NMHDR*)lp;
        if (nm->code == NM_CUSTOMDRAW && nm->hwndFrom == g_hToolbar && g_set.darkMode)
            return DarkToolbarCustomDraw((NMTBCUSTOMDRAW*)lp);
        if (nm->code == TTN_GETDISPINFOW) {
            auto di = (NMTTDISPINFOW*)lp;
            static std::wstring tip;
            tip = CommandTitle((UINT)di->hdr.idFrom);
            di->lpszText = (LPWSTR)tip.c_str();
            return 0;
        }
        break;
    }
    case WM_DROPFILES: {
        HDROP h = (HDROP)wp;
        UINT n = DragQueryFileW(h, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) {
            wchar_t p[MAX_PATH * 4];
            DragQueryFileW(h, i, p, _countof(p));
            if (!(GetFileAttributesW(p) & FILE_ATTRIBUTE_DIRECTORY)) OpenFile(p);
        }
        DragFinish(h);
        SetForegroundWindow(hwnd);
        return 0;
    }
    case WM_ACTIVATEAPP:
        if (wp) PostMessageW(hwnd, WM_APP_CHECKFILES, 0, 0);
        break;
    case WM_APP_CHECKFILES:
        CheckFileChanged();
        return 0;
    case WM_APP_SHOWBITIMAGE:
        BitImage_ShowDeferred();
        return 0;
    case WM_COPYDATA: {
        // 別に起動された StirForge (「送る」など) からのファイル。送り手を待たせないよう、開くのは後で行う
        auto cds = (const COPYDATASTRUCT*)lp;
        if (!cds || cds->dwData != kCopyDataOpenFiles || !cds->lpData) break;
        if (!IsWindowEnabled(hwnd)) return FALSE;   // モーダルダイアログ表示中: 送り手が自分で起動する
        const wchar_t* p = (const wchar_t*)cds->lpData;
        size_t n = cds->cbData / sizeof(wchar_t), i = 0;
        while (i < n) {
            size_t j = i;
            while (j < n && p[j]) j++;
            if (j > i) s_pendingOpen.emplace_back(p + i, j - i);
            i = j + 1;
        }
        PostMessageW(hwnd, WM_APP_OPENFILES, 0, 0);
        return TRUE;
    }
    case WM_APP_OPENFILES: {
        std::vector<std::wstring> files;
        files.swap(s_pendingOpen);
        if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        SetForegroundWindow(hwnd);
        for (auto& f : files) OpenFile(f);
        return 0;
    }
    case WM_ERASEBKGND:
        if (g_set.darkMode) {   // ペインの間の分割バーなど、フレームの地の部分
            RECT r; GetClientRect(hwnd, &r);
            FillRect((HDC)wp, &r, DarkBarBrush());
            return 1;
        }
        break;
    case WM_UAHDRAWMENU:
        if (g_set.darkMode) { DrawDarkMenuBar(hwnd, (UahMenu*)lp); return TRUE; }
        break;
    case WM_UAHDRAWMENUITEM:
        if (g_set.darkMode && DrawDarkMenuItem((UahDrawMenuItem*)lp)) return TRUE;
        break;
    case WM_NCPAINT:
    case WM_NCACTIVATE: {
        LRESULT r = DefFrameProcW(hwnd, g_hMDIClient, msg, wp, lp);
        if (g_set.darkMode) DrawDarkMenuBarLine(hwnd);
        return r;
    }
    case WM_CTLCOLORLISTBOX:
        if (g_set.darkMode && (HWND)lp == Output_Hwnd()) {   // 出力ペイン
            SetTextColor((HDC)wp, kDarkText);
            SetBkColor((HDC)wp, kDarkWindow);
            return (LRESULT)s_darkWindowBrush;
        }
        break;
    case WM_ENTERIDLE:
        break;
    case WM_CLOSE: {
        if (!CloseAll(0)) return 0;
        WINDOWPLACEMENT wpl{ sizeof(wpl) };
        GetWindowPlacement(hwnd, &wpl);
        if (g_set.placementMode == 1) {
            g_set.windowRect = wpl.rcNormalPosition;
            g_set.windowMaximized = wpl.showCmd == SW_SHOWMAXIMIZED;
        }
        SaveSettings();
        DestroyWindow(hwnd);
        return 0;
    }
    case WM_DESTROY:
        CloseHelp();
        PostQuitMessage(0);
        return 0;
    }
    return DefFrameProcW(hwnd, g_hMDIClient, msg, wp, lp);
}

static void OnMdiChanged() {
    static size_t lastCount = (size_t)-1;
    if (g_views.size() != lastCount) {
        if ((g_views.empty()) != (lastCount == 0)) UpdateFrameMenu();
        lastCount = g_views.size();
    }
}

// ---------------------------------------------------------------------------
// 起動 (src\Main.cpp の wWinMain から呼ぶ)

// ウィンドウクラスを登録し、メインウィンドウを作って表示する
HWND Frame_Create(int nShow) {
    HINSTANCE hInst = g_hInst;
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = FrameProc;
    wc.hInstance = hInst;
    wc.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_MAINFRAME), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_MAINFRAME), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = kFrameClass;
    RegisterClassExW(&wc);
    RegisterViewClass();

    s_menuMain = LoadMenuW(hInst, MAKEINTRESOURCEW(IDR_MAINFRAME));
    s_menuDoc = LoadMenuW(hInst, MAKEINTRESOURCEW(IDR_STIRTYPE));
    s_windowMenu = GetSubMenu(s_menuDoc, 4);
    KeyMap_UpdateMenuText(s_menuMain);
    KeyMap_UpdateMenuText(s_menuDoc);

    int x = CW_USEDEFAULT, y = CW_USEDEFAULT, w = CW_USEDEFAULT, h = CW_USEDEFAULT;
    if ((g_set.placementMode == 1 || g_set.placementMode == 3) && g_set.windowRect.right > g_set.windowRect.left) {
        x = g_set.windowRect.left; y = g_set.windowRect.top;
        w = g_set.windowRect.right - g_set.windowRect.left; h = g_set.windowRect.bottom - g_set.windowRect.top;
    }
    HWND frame = CreateWindowExW(WS_EX_ACCEPTFILES, kFrameClass, L"StirForge", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        x, y, w, h, nullptr, s_menuMain, hInst, nullptr);
    if (!frame) return nullptr;
    if (g_set.placementMode == 2 || (g_set.placementMode == 1 && g_set.windowMaximized)) nShow = SW_SHOWMAXIMIZED;
    ShowWindow(frame, nShow);
    UpdateWindow(frame);
    LayoutFrame();
    return frame;
}

// 起動中の StirForge (最前面に近いもの) にファイルを渡す。渡せたら true (この StirForge は起動しないで終わる)。
// 応答しない・モーダルダイアログを表示中・管理者権限の違いで受け取れない場合は、次の StirForge を試し、
// どれにも渡せなければ false (新しく起動する)
bool Frame_PassToRunning(const std::vector<std::wstring>& files) {
    if (files.empty()) return false;
    std::wstring buf;
    for (auto& f : files) {
        std::vector<wchar_t> full(32768);
        DWORD n = GetFullPathNameW(f.c_str(), (DWORD)full.size(), full.data(), nullptr);   // 相対パスはこちらの作業フォルダで解決
        buf.append(n && n < full.size() ? std::wstring(full.data(), n) : f);
        buf.push_back(L'\0');
    }
    COPYDATASTRUCT cds{ kCopyDataOpenFiles, (DWORD)(buf.size() * sizeof(wchar_t)), (PVOID)buf.data() };
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, kFrameClass, nullptr)) != nullptr) {   // 前面にあるものから順に
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId()) continue;
        AllowSetForegroundWindow(pid);   // 受け手が前面に出られるように
        DWORD_PTR res = 0;
        if (SendMessageTimeoutW(h, WM_COPYDATA, 0, (LPARAM)&cds, SMTO_ABORTIFHUNG | SMTO_BLOCK, 5000, &res) && res == TRUE)
            return true;
    }
    return false;
}

// メッセージを配る前の処理。ここで処理したら true (TranslateMessage / DispatchMessage しない)
bool Frame_PreTranslateMessage(MSG& m) {
    for (HWND d : s_modeless) if (IsWindow(d) && IsDialogMessageW(d, &m)) return true;
    // key assignment table (キーアサイン) and 2-stroke keys replace the accelerator table
    if (KeyMap_PreTranslate(m)) { UpdateToolbarState(); return true; }
    if (TranslateMDISysAccel(g_hMDIClient, &m)) return true;
    return false;
}

// メッセージを配った後の処理 (メニュー・ツールバー・ステータスバーの更新)
void Frame_AfterDispatch(const MSG& m) {
    OnMdiChanged();
    if (m.message == WM_KEYUP || m.message == WM_LBUTTONUP) UpdateToolbarState();
    if (m.message == WM_KEYUP && (m.wParam == VK_CAPITAL || m.wParam == VK_NUMLOCK || m.wParam == VK_SCROLL)) UpdateStatusBar();
}