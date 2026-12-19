// StirForge re-implementation - output pane and bit image pane
#include "Frame.h"

int Dpi(int v);
size_t g_bgrepPatternLen = 0;

// ---------------------------------------------------------------------------
// Output pane (アウトプット)

static HWND s_output = nullptr;
static int s_outputExtent = 0;

static LRESULT CALLBACK OutputSubclass(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    switch (msg) {
    case WM_LBUTTONDBLCLK:
        DefSubclassProc(h, msg, wp, lp);
        Output_Command(ID_OUTPUT_TAGJUMP);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_RETURN) { Output_Command(ID_OUTPUT_TAGJUMP); return 0; }
        break;
    case WM_CONTEXTMENU: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (pt.x == -1) { RECT r; GetWindowRect(h, &r); pt = { r.left + 10, r.top + 10 }; }
        else {
            POINT cp = pt; ScreenToClient(h, &cp);
            LRESULT item = SendMessageW(h, LB_ITEMFROMPOINT, 0, MAKELPARAM(cp.x, cp.y));
            if (!HIWORD(item)) SendMessageW(h, LB_SETCURSEL, LOWORD(item), 0);
        }
        HMENU m = LoadMenuW(g_hInst, MAKEINTRESOURCEW(IDR_POPUP_OUTPUT));
        TrackPopupMenu(GetSubMenu(m, 0), TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hFrame, nullptr);
        DestroyMenu(m);
        return 0;
    }
    }
    return DefSubclassProc(h, msg, wp, lp);
}

HWND Output_Create(HWND parent) {
    s_output = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
        WS_CHILD | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_EXTENDEDSEL,
        0, 0, 0, 0, parent, (HMENU)1003, g_hInst, nullptr);
    SendMessageW(s_output, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), 0);
    SetWindowSubclass(s_output, OutputSubclass, 1, 0);
    return s_output;
}
HWND Output_Hwnd() { return s_output; }

void OutputAdd(const std::wstring& line) {
    if (!s_output) return;
    LRESULT i = SendMessageW(s_output, LB_ADDSTRING, 0, (LPARAM)line.c_str());
    SendMessageW(s_output, LB_SETTOPINDEX, i, 0);
    HDC dc = GetDC(s_output);
    HGDIOBJ old = SelectObject(dc, (HFONT)SendMessageW(s_output, WM_GETFONT, 0, 0));
    SIZE sz; GetTextExtentPoint32W(dc, line.c_str(), (int)line.size(), &sz);
    SelectObject(dc, old);
    ReleaseDC(s_output, dc);
    if (sz.cx + 8 > s_outputExtent) { s_outputExtent = sz.cx + 8; SendMessageW(s_output, LB_SETHORIZONTALEXTENT, s_outputExtent, 0); }
}

void OutputClear() {
    if (!s_output) return;
    SendMessageW(s_output, LB_RESETCONTENT, 0, 0);
    s_outputExtent = 0;
    SendMessageW(s_output, LB_SETHORIZONTALEXTENT, 0, 0);
}

void OutputShow(bool show) {
    g_set.showOutput = show;
    ShowWindow(s_output, show ? SW_SHOW : SW_HIDE);
    LayoutFrame();
}

static std::wstring LbText(int i) {
    int n = (int)SendMessageW(s_output, LB_GETTEXTLEN, i, 0);
    if (n < 0) return L"";
    std::wstring s(n + 1, 0);
    SendMessageW(s_output, LB_GETTEXT, i, (LPARAM)&s[0]);
    s.resize(n);
    return s;
}

void Output_Command(int id) {
    switch (id) {
    case ID_OUTPUT_CLEAR: OutputClear(); break;
    case ID_OUTPUT_COPY: {
        int n = (int)SendMessageW(s_output, LB_GETCOUNT, 0, 0);
        int sc = (int)SendMessageW(s_output, LB_GETSELCOUNT, 0, 0);
        std::wstring all;
        for (int i = 0; i < n; i++) {
            if (sc > 0 && !SendMessageW(s_output, LB_GETSEL, i, 0)) continue;
            all += LbText(i) + L"\r\n";
        }
        if (all.empty() || !OpenClipboard(g_hFrame)) break;
        EmptyClipboard();
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (all.size() + 1) * sizeof(wchar_t));
        memcpy(GlobalLock(h), all.c_str(), (all.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(h);
        SetClipboardData(CF_UNICODETEXT, h);
        CloseClipboard();
        break;
    }
    case ID_OUTPUT_TAGJUMP: {
        int i = (int)SendMessageW(s_output, LB_GETCARETINDEX, 0, 0);
        if (i < 0) break;
        std::wstring line = LbText(i);
        size_t p = line.rfind(L" : ");
        if (p == std::wstring::npos) { MessageBeep(MB_ICONASTERISK); break; }
        std::wstring path = line.substr(0, p);
        uint64_t addr;
        if (!ParseNumber(line.substr(p + 3), 16, addr)) { MessageBeep(MB_ICONASTERISK); break; }
        HexView* v = OpenFile(path);
        if (!v) break;
        if (addr <= v->doc->Size()) {
            size_t e = std::min<size_t>((size_t)addr + std::max<size_t>(g_bgrepPatternLen, 1), v->doc->Size());
            v->Select((size_t)addr, e);
        }
        SetFocus(v->hwnd);
        break;
    }
    }
}

// ---------------------------------------------------------------------------
// Bit image pane (ビットイメージ)

static HWND s_bit = nullptr;
static const int kBitScale = 2;
static int PixelsPerByte() { return 8 / g_set.bitImageDepth; }
static bool s_bitMoved = false;

static HexView* BitView() { return ActiveView(); }

static void BitPaint(HWND h, HDC hdc) {
    RECT rc; GetClientRect(h, &rc);
    HBRUSH bk = CreateSolidBrush(WorkspaceColor());
    FillRect(hdc, &rc, bk);
    DeleteObject(bk);
    HexView* v = BitView();
    if (!v) return;
    int L = v->LineSize();
    const int depth = g_set.bitImageDepth, pixelsPerByte = PixelsPerByte();
    int w = L * pixelsPerByte, rows = std::max<int>(1, rc.bottom / kBitScale);
    COLORREF one = g_set.reflectBitImage ? g_set.colors[CK_DATA].text : RGB(0, 0, 0);
    COLORREF zero = g_set.reflectBitImage ? g_set.colors[CK_DATA].back : RGB(255, 255, 255);
    auto toDib = [](COLORREF c) { return (uint32_t)((GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c)); };
    const int mask = (1 << depth) - 1;
    uint32_t palette[256]{};
    for (int level = 0; level <= mask; ++level) {
        auto blend = [&](int a, int b) { return (a * (mask - level) + b * level + mask / 2) / mask; };
        palette[level] = toDib(RGB(blend(GetRValue(zero), GetRValue(one)),
                                   blend(GetGValue(zero), GetGValue(one)),
                                   blend(GetBValue(zero), GetBValue(one))));
    }
    uint32_t cEof = toDib(WorkspaceColor());
    std::vector<uint32_t> px((size_t)w * rows, cEof);
    // start a little before the view so that the caret area is centred
    int64_t start = (int64_t)v->topLine;
    const auto& d = v->doc->data;
    for (int r = 0; r < rows; r++) {
        uint64_t base = (uint64_t)(start + r) * L;
        for (int i = 0; i < L; i++) {
            uint64_t p = base + i;
            if (p >= d.size()) break;
            uint8_t b = d[(size_t)p];
            size_t dest = (size_t)r * w + i * pixelsPerByte;
            for (int shift = 8 - depth; shift >= 0; shift -= depth)
                px[dest++] = palette[(b >> shift) & mask];
        }
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -rows;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    int x0 = 2;
    StretchDIBits(hdc, x0, 0, w * kBitScale, rows * kBitScale, 0, 0, w, rows, px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
    // frame the region visible in the hex view and the caret line
    int vr = v->VisibleRows();
    RECT fr{ x0 - 1, 0, x0 + w * kBitScale + 1, std::min<int>(rows, vr) * kBitScale };
    HBRUSH red = CreateSolidBrush(RGB(255, 0, 0));
    FrameRect(hdc, &fr, red);
    int64_t cl = (int64_t)(v->caret / L) - start;
    if (cl >= 0 && cl < rows) {
        RECT cr{ x0 + (int)(v->caret % L) * PixelsPerByte() * kBitScale, (int)cl * kBitScale, x0 + ((int)(v->caret % L) + 1) * PixelsPerByte() * kBitScale, (int)(cl + 1) * kBitScale };
        InflateRect(&cr, 0, 1);
        FrameRect(hdc, &cr, red);
    }
    DeleteObject(red);
}

static LRESULT CALLBACK BitProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, std::max<LONG>(1, rc.right), std::max<LONG>(1, rc.bottom));
        HGDIOBJ old = SelectObject(mem, bmp);
        BitPaint(h, mem);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        HexView* v = BitView();
        if (!v) return 0;
        int x = GET_X_LPARAM(lp) - 2, y = GET_Y_LPARAM(lp);
        int L = v->LineSize();
        int i = std::clamp(x / (PixelsPerByte() * kBitScale), 0, L - 1);
        uint64_t line = v->topLine + y / kBitScale;
        uint64_t pos = std::min<uint64_t>(line * L + i, v->doc->Size());
        v->ClearSel();
        v->SetCaret((size_t)pos);
        SetFocus(v->hwnd);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        HexView* v = BitView();
        if (v) v->ScrollLines(-(GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA) * g_set.scrollLines * 4);
        return 0;
    }
    case WM_CONTEXTMENU: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (pt.x == -1 && pt.y == -1) { pt = { 0, 0 }; ClientToScreen(h, &pt); }
        else if (SendMessageW(h, WM_NCHITTEST, 0, lp) != HTCLIENT) break;   // caption: system menu
        HMENU m = LoadMenuW(g_hInst, MAKEINTRESOURCEW(IDR_POPUP_BITIMAGE));
        TrackPopupMenu(GetSubMenu(m, 0), TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hFrame, nullptr);
        DestroyMenu(m);
        return 0;
    }
    // ---- floating window only
    case WM_MOUSEACTIVATE:
        if (!(GetWindowLongW(h, GWL_STYLE) & WS_CHILD) && LOWORD(lp) == HTCLIENT) return MA_NOACTIVATE;
        break;
    case WM_CLOSE:
        PostMessageW(g_hFrame, WM_COMMAND, ID_VIEW_BITIMAGE, 0);   // hides it like the menu command
        return 0;
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTCAPTION) {           // as MFC control bars: double-clicking the caption docks the window
            if (g_set.dockBitImage) PostMessageW(g_hFrame, WM_COMMAND, g_set.bitImageSide ? ID_BITIMAGE_DOCKRIGHT : ID_BITIMAGE_DOCKLEFT, 0);
            return 0;
        }
        break;
    case WM_ENTERSIZEMOVE: s_bitMoved = false; break;
    case WM_MOVING: s_bitMoved = true; break;
    case WM_SIZE: if (!(GetWindowLongW(h, GWL_STYLE) & WS_CHILD)) InvalidateRect(h, nullptr, FALSE); break;
    case WM_EXITSIZEMOVE: {
        GetWindowRect(h, &g_set.bitImageFloat);
        // dropped on the left or right edge of the frame: dock there (Ctrl held: keep floating)
        if (s_bitMoved && g_set.dockBitImage && GetKeyState(VK_CONTROL) >= 0) {
            POINT pt; GetCursorPos(&pt);
            RECT fc; GetClientRect(g_hMDIClient ? GetParent(g_hMDIClient) : g_hFrame, &fc);
            MapWindowPoints(g_hFrame, nullptr, (POINT*)&fc, 2);
            int zone = Dpi(32);
            if (pt.y >= fc.top && pt.y < fc.bottom) {
                if (pt.x >= fc.left - zone / 2 && pt.x < fc.left + zone) PostMessageW(g_hFrame, WM_COMMAND, ID_BITIMAGE_DOCKLEFT, 0);
                else if (pt.x > fc.right - zone && pt.x <= fc.right + zone / 2) PostMessageW(g_hFrame, WM_COMMAND, ID_BITIMAGE_DOCKRIGHT, 0);
            }
        }
        break;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static int BitContentWidth() {
    HexView* v = ActiveView();
    int L = v ? v->LineSize() : g_set.lineSize;
    return L * PixelsPerByte() * kBitScale + 4;
}

static const DWORD kFloatStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN;
static const DWORD kFloatExStyle = WS_EX_TOOLWINDOW;

static RECT DefaultFloatRect() {
    RECT fr; GetWindowRect(g_hFrame, &fr);
    RECT r{ 0, 0, BitContentWidth(), std::max<LONG>(Dpi(200), (fr.bottom - fr.top) * 2 / 3) };
    AdjustWindowRectEx(&r, kFloatStyle, FALSE, kFloatExStyle);
    int w = r.right - r.left, hh = r.bottom - r.top;
    int x = fr.right - w - Dpi(32), y = fr.top + Dpi(96);
    return { x, y, x + w, y + hh };
}

static void BitCreate(bool docked) {
    bool visible = s_bit && IsWindowVisible(s_bit);
    if (s_bit) {
        if (!(GetWindowLongW(s_bit, GWL_STYLE) & WS_CHILD)) GetWindowRect(s_bit, &g_set.bitImageFloat);
        DestroyWindow(s_bit);
        s_bit = nullptr;
    }
    if (docked) {
        s_bit = CreateWindowExW(WS_EX_CLIENTEDGE, L"StirForgeBitImage", nullptr, WS_CHILD, 0, 0, 0, 0, g_hFrame, nullptr, g_hInst, nullptr);
    } else {
        RECT r = g_set.bitImageFloat;
        // no stored position, a bad size, or not on any monitor any more: put it near the right edge of the frame
        if (r.right - r.left < Dpi(40) || r.bottom - r.top < Dpi(40) || !MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) r = DefaultFloatRect();
        s_bit = CreateWindowExW(kFloatExStyle, L"StirForgeBitImage", L"ビットイメージ", kFloatStyle,
            r.left, r.top, r.right - r.left, r.bottom - r.top, g_hFrame, nullptr, g_hInst, nullptr);
        g_set.bitImageFloat = r;
    }
    DarkMode_ApplyToWindow(s_bit);
    if (visible) ShowWindow(s_bit, docked ? SW_SHOW : SW_SHOWNOACTIVATE);
}

HWND BitImage_Create(HWND) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = BitProc;
    wc.style = CS_DBLCLKS;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    wc.hIcon = wc.hIconSm = nullptr;
    wc.lpszClassName = L"StirForgeBitImage";
    RegisterClassExW(&wc);
    BitCreate(BitImage_IsDocked());
    return s_bit;
}
HWND BitImage_Hwnd() { return s_bit; }
bool BitImage_IsDocked() {
    if (s_bit) return (GetWindowLongW(s_bit, GWL_STYLE) & WS_CHILD) != 0;
    return g_set.dockBitImage && g_set.bitImageDocked;
}
int BitImage_Width() { return BitContentWidth() + GetSystemMetrics(SM_CXEDGE) * 2; }
void BitImage_SetDock(bool docked, int side) {
    if (!g_set.dockBitImage) docked = false;       // ドッキング不可: always floating
    g_set.bitImageDocked = docked;
    if (docked) g_set.bitImageSide = side ? 1 : 0;
    if (s_bit && BitImage_IsDocked() != docked) BitCreate(docked);
    LayoutFrame();
    // the panes moved over each other: the MDI area may keep stale pixels of the old position
    RedrawWindow(g_hFrame, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_FRAME);
    BitImage_Update(true);
}
void BitImage_ApplyDockMode() {
    if (g_set.dockBitImage) g_set.bitImageDocked = true;   // made dockable: dock it again
    BitImage_SetDock(g_set.bitImageDocked, g_set.bitImageSide);
}
void BitImage_ShowDeferred() {
    if (s_bit && g_set.showBitImage && !IsWindowVisible(s_bit)) { ShowWindow(s_bit, BitImage_IsDocked() ? SW_SHOW : SW_SHOWNOACTIVATE); LayoutFrame(); }
}
void BitImage_Update(bool) {
    if (s_bit && IsWindowVisible(s_bit)) InvalidateRect(s_bit, nullptr, FALSE);
}
