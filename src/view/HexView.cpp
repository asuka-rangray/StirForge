// StirForge re-implementation - hex/char view
#include "HexView.h"
#include "KeyMap.h"
#include <d2d1.h>
#include <dwrite.h>
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

int Dpi(int v);                                   // Frame.cpp
void DarkMode_ApplyToWindow(HWND h);              // Frame.cpp
static void OnViewMoving(HWND self, RECT* r);     // MDI window snapping (below)
static void OnViewSizing(HWND self, WPARAM edge, RECT* r);

// ---------------------------------------------------------------------------
// Glyphs the display font does not have (emoji and other characters outside the BMP, symbols
// missing from the font) are drawn with DirectWrite on top of the GDI drawing: it renders color
// emoji ("Segoe UI Emoji") and finds a fallback font for any other script. Without Direct2D they
// are drawn monochrome with GDI.
namespace {
struct FallbackGlyph { int x, y, w; uint32_t cp; COLORREF fg; bool vs16; };   // vs16: followed by U+FE0F

bool IsEmojiCodePoint(uint32_t cp) {
    return (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2300 && cp <= 0x23FF) || (cp >= 0x2600 && cp <= 0x27BF) ||
           (cp >= 0x2B00 && cp <= 0x2BFF);
}

ID2D1Factory* s_d2d = nullptr;
IDWriteFactory* s_dw = nullptr;
ID2D1DCRenderTarget* s_rt = nullptr;
IDWriteTextFormat* s_fmt = nullptr;       // emoji
IDWriteTextFormat* s_fmtText = nullptr;   // other characters: display font face, same em size
int s_fmtCellH = 0, s_fmtEm = 0;
HFONT s_fmtFont = nullptr;
bool s_d2dFailed = false;

template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

bool EnsureFactories() {
    if (s_d2dFailed) return false;
    if (!s_d2d && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &s_d2d))) { s_d2dFailed = true; return false; }
    if (!s_dw && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&s_dw))) { s_d2dFailed = true; return false; }
    return true;
}

bool EnsureFormats(int cellH, int em);

bool EnsureD2D(int cellH, int em) {
    if (!EnsureFactories()) return false;
    if (!s_rt) {
        // 96 DPI: Direct2D units are then device pixels, like the GDI drawing
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        if (FAILED(s_d2d->CreateDCRenderTarget(&props, &s_rt))) { s_d2dFailed = true; return false; }
    }
    return EnsureFormats(cellH, em);
}

bool EnsureFormats(int cellH, int em) {
    if (!EnsureFactories()) return false;
    if (!s_fmt || !s_fmtText || s_fmtCellH != cellH || s_fmtEm != em || s_fmtFont != g_hFont) {
        SafeRelease(s_fmt);
        SafeRelease(s_fmtText);
        LOGFONTW lf{};
        GetObjectW(g_hFont, sizeof(lf), &lf);
        auto make = [&](const wchar_t* face, float size, IDWriteTextFormat** out) {
            if (FAILED(s_dw->CreateTextFormat(face, nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, size, L"ja-jp", out))) return false;
            (*out)->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            (*out)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            (*out)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            return true;
        };
        if (!make(L"Segoe UI Emoji", cellH * 0.78f, &s_fmt) ||
            !make(lf.lfFaceName[0] ? lf.lfFaceName : L"MS Gothic", (float)em, &s_fmtText)) { s_d2dFailed = true; return false; }
        s_fmtCellH = cellH; s_fmtEm = em; s_fmtFont = g_hFont;
    }
    return true;
}

D2D1_COLOR_F ToD2D(COLORREF c) { return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f); }

// フォントに無い文字を DirectWrite で描く (描画先は GDI 用の DC 描画先でも、ハードウェア描画先でもよい)
void DrawFallbackD2D(ID2D1RenderTarget* t, ID2D1SolidColorBrush* brush, const std::vector<FallbackGlyph>& glyphs, int cw, int ch) {
    for (auto& g : glyphs) {
        brush->SetColor(ToD2D(g.fg));
        std::wstring s = CodePointToString(g.cp);
        if (g.vs16) s += L'\xFE0F';   // emoji presentation (color) as the data asks
        D2D1_RECT_F r = D2D1::RectF((float)g.x, (float)g.y, (float)(g.x + g.w * cw), (float)(g.y + ch));
        bool emoji = g.vs16 || IsEmojiCodePoint(g.cp);
        t->DrawText(s.c_str(), (UINT32)s.size(), emoji ? s_fmt : s_fmtText, r, brush,
                    D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT | D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
}

void DrawFallbackGlyphs(HDC dc, const RECT& client, const RECT& clip, const std::vector<FallbackGlyph>& glyphs, int cw, int ch) {
    if (glyphs.empty()) return;
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    int em = std::max(1, (int)(tm.tmHeight - tm.tmInternalLeading));
    if (EnsureD2D(ch, em)) {
        GdiFlush();
        if (SUCCEEDED(s_rt->BindDC(dc, &client))) {
            ID2D1SolidColorBrush* brush = nullptr;
            s_rt->BeginDraw();
            s_rt->SetTransform(D2D1::Matrix3x2F::Identity());
            s_rt->PushAxisAlignedClip(D2D1::RectF((float)clip.left, (float)clip.top, (float)clip.right, (float)clip.bottom),
                                      D2D1_ANTIALIAS_MODE_ALIASED);
            s_rt->CreateSolidColorBrush(D2D1::ColorF(0), &brush);
            if (brush) DrawFallbackD2D(s_rt, brush, glyphs, cw, ch);
            s_rt->PopAxisAlignedClip();
            HRESULT hr = s_rt->EndDraw();
            SafeRelease(brush);
            if (hr == D2DERR_RECREATE_TARGET) SafeRelease(s_rt);
            if (SUCCEEDED(hr)) return;
        }
    }
    // GDI fallback: monochrome glyphs
    LOGFONTW lf{};
    lf.lfHeight = -(int)(ch * 0.78f);
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, L"Segoe UI Emoji");
    HFONT f = CreateFontIndirectW(&lf);
    HGDIOBJ old = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    for (auto& g : glyphs) {
        std::wstring s = CodePointToString(g.cp);
        RECT r{ g.x, g.y, g.x + g.w * cw, g.y + ch };
        SetTextColor(dc, g.fg);
        DrawTextW(dc, s.c_str(), (int)s.size(), &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
    }
    SetBkMode(dc, OPAQUE);
    SelectObject(dc, old);
    DeleteObject(f);
}

// True when the display font (selected in dc) has no glyph for a BMP character. Cached per font.
bool GlyphMissing(HDC dc, wchar_t c) {
    static std::vector<uint8_t> cache;   // 0: unknown, 1: present, 2: missing
    static HFONT cachedFont = nullptr;
    if (cachedFont != g_hFont) { cache.assign(65536, 0); cachedFont = g_hFont; }
    uint8_t& e = cache[c];
    if (!e) {
        WORD idx = 0;
        DWORD r = GetGlyphIndicesW(dc, &c, 1, &idx, GGI_MARK_NONEXISTING_GLYPHS);
        e = (r != GDI_ERROR && idx == 0xFFFF) ? 2 : 1;   // raster fonts (GDI_ERROR) keep GDI drawing
    }
    return e == 2;
}

// ---------------------------------------------------------------------------
// 描画先。表示内容の組み立て (HexView::PaintContent) は 1 つで、描き方だけを GDI と Direct2D で切り替える。
// 背景の矩形はすぐに描き、文字はためておいて最後にまとめて描く (全角文字が隣のセルにはみ出しても、
// 隣のセルの背景で消されないように)。
struct TextItem { int x, y; wchar_t c; int w; COLORREF fg; };   // w: 送り幅 (セル数)
} // namespace

class Painter {
public:
    virtual ~Painter() = default;
    virtual void Rect(int l, int t, int r, int b, COLORREF c) = 0;
    virtual void PushClip(int l, int t, int r, int b) = 0;
    virtual void PopClip() = 0;
    virtual void Texts(const std::vector<TextItem>& items, int cw) = 0;
    virtual bool Missing(wchar_t c) = 0;                                 // 表示フォントにその文字が無い
    virtual void Fallback(const RECT& clip, const std::vector<FallbackGlyph>& g, int cw, int ch) = 0;
    virtual void Frame(int l, int t, int r, int b, COLORREF c) = 0;      // 1 ドットの枠
};

namespace {

// 同じ行・同じ色で隣り合う文字をひとまとめにして渡す
template <class F> void ForEachTextRun(const std::vector<TextItem>& items, int cw, F f) {
    size_t i = 0;
    while (i < items.size()) {
        size_t j = i + 1;
        while (j < items.size() && items[j].y == items[i].y && items[j].fg == items[i].fg &&
               items[j].x == items[j - 1].x + items[j - 1].w * cw) j++;
        f(i, j);
        i = j;
    }
}

class GdiPainter : public Painter {
    HDC dc; RECT client;
public:
    GdiPainter(HDC d, const RECT& rc) : dc(d), client(rc) { SetBkMode(dc, TRANSPARENT); }
    void Rect(int l, int t, int r, int b, COLORREF c) override {
        RECT rr{ l, t, r, b };
        SetBkColor(dc, c);
        ExtTextOutW(dc, l, t, ETO_OPAQUE, &rr, L"", 0, nullptr);
    }
    void PushClip(int l, int t, int r, int b) override { SaveDC(dc); IntersectClipRect(dc, l, t, r, b); }
    void PopClip() override { RestoreDC(dc, -1); }
    void Texts(const std::vector<TextItem>& items, int cw) override {
        std::wstring s; std::vector<INT> dx;
        ForEachTextRun(items, cw, [&](size_t a, size_t b) {
            s.clear(); dx.clear();
            for (size_t k = a; k < b; k++) { s += items[k].c; dx.push_back(items[k].w * cw); }
            SetTextColor(dc, items[a].fg);
            ExtTextOutW(dc, items[a].x, items[a].y, 0, nullptr, s.c_str(), (UINT)s.size(), dx.data());
        });
    }
    bool Missing(wchar_t c) override { return GlyphMissing(dc, c); }
    void Fallback(const RECT& clip, const std::vector<FallbackGlyph>& g, int cw, int ch) override {
        SetBkMode(dc, OPAQUE);
        DrawFallbackGlyphs(dc, client, clip, g, cw, ch);
        SetBkMode(dc, TRANSPARENT);
    }
    void Frame(int l, int t, int r, int b, COLORREF c) override {
        RECT fr{ l, t, r, b };
        HBRUSH br = CreateSolidBrush(c);
        FrameRect(dc, &fr, br);
        DeleteObject(br);
    }
};

// 表示フォント (GDI のフォント) と同じ字形を DirectWrite で使うための情報
IDWriteFontFace* s_face = nullptr;
HFONT s_faceFont = nullptr;
float s_faceEm = 0;        // 字の大きさ (ピクセル)
int s_faceAscent = 0;      // セル上端からベースラインまで (GDI の tmAscent)
std::vector<uint16_t> s_glyphs;   // 文字 → グリフ番号 (0xFFFF: 未調査)

bool EnsureFontFace() {
    if (s_face && s_faceFont == g_hFont) return true;
    SafeRelease(s_face);
    s_faceFont = nullptr;
    if (!EnsureFactories() || !g_hFont) return false;
    LOGFONTW lf{};
    GetObjectW(g_hFont, sizeof(lf), &lf);
    IDWriteGdiInterop* interop = nullptr;
    if (FAILED(s_dw->GetGdiInterop(&interop))) return false;
    IDWriteFont* font = nullptr;
    HRESULT hr = interop->CreateFontFromLOGFONT(&lf, &font);   // ラスターフォントなどは失敗 → GDI で描く
    interop->Release();
    if (FAILED(hr)) return false;
    hr = font->CreateFontFace(&s_face);
    font->Release();
    if (FAILED(hr)) return false;
    HDC dc = GetDC(nullptr);
    HGDIOBJ old = SelectObject(dc, g_hFont);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
    s_faceEm = (float)std::max<LONG>(1, tm.tmHeight - tm.tmInternalLeading);
    s_faceAscent = tm.tmAscent;
    s_glyphs.assign(65536, 0xFFFF);
    s_faceFont = g_hFont;
    return true;
}

uint16_t GlyphOf(wchar_t c) {
    uint16_t& g = s_glyphs[c];
    if (g == 0xFFFF) {
        UINT32 cp = c; UINT16 idx = 0;
        if (FAILED(s_face->GetGlyphIndices(&cp, 1, &idx))) idx = 0;
        g = idx == 0xFFFF ? 0 : idx;
    }
    return g;
}

class D2DPainter : public Painter {
    ID2D1RenderTarget* t; ID2D1SolidColorBrush* brush;
public:
    D2DPainter(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* b) : t(rt), brush(b) {}
    void Rect(int l, int tp, int r, int b, COLORREF c) override {
        brush->SetColor(ToD2D(c));
        t->FillRectangle(D2D1::RectF((float)l, (float)tp, (float)r, (float)b), brush);
    }
    void PushClip(int l, int tp, int r, int b) override {
        t->PushAxisAlignedClip(D2D1::RectF((float)l, (float)tp, (float)r, (float)b), D2D1_ANTIALIAS_MODE_ALIASED);
    }
    void PopClip() override { t->PopAxisAlignedClip(); }
    void Texts(const std::vector<TextItem>& items, int cw) override {
        std::vector<UINT16> idx; std::vector<FLOAT> adv;
        ForEachTextRun(items, cw, [&](size_t a, size_t b) {
            idx.clear(); adv.clear();
            for (size_t k = a; k < b; k++) { idx.push_back(GlyphOf(items[k].c)); adv.push_back((FLOAT)(items[k].w * cw)); }
            DWRITE_GLYPH_RUN run{};
            run.fontFace = s_face;
            run.fontEmSize = s_faceEm;
            run.glyphCount = (UINT32)idx.size();
            run.glyphIndices = idx.data();
            run.glyphAdvances = adv.data();
            brush->SetColor(ToD2D(items[a].fg));
            t->DrawGlyphRun(D2D1::Point2F((float)items[a].x, (float)(items[a].y + s_faceAscent)), &run, brush,
                            DWRITE_MEASURING_MODE_GDI_CLASSIC);
        });
    }
    bool Missing(wchar_t c) override { return GlyphOf(c) == 0; }
    void Fallback(const RECT& clip, const std::vector<FallbackGlyph>& g, int cw, int ch) override {
        if (g.empty() || !EnsureFormats(ch, (int)s_faceEm)) return;
        t->PushAxisAlignedClip(D2D1::RectF((float)clip.left, (float)clip.top, (float)clip.right, (float)clip.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
        DrawFallbackD2D(t, brush, g, cw, ch);
        t->PopAxisAlignedClip();
    }
    void Frame(int l, int tp, int r, int b, COLORREF c) override {
        brush->SetColor(ToD2D(c));
        t->DrawRectangle(D2D1::RectF(l + 0.5f, tp + 0.5f, r - 0.5f, b - 0.5f), brush, 1.0f);
    }
};
} // namespace

// ハードウェア描画先を捨てる (設定変更時・ウィンドウ破棄時)。次の描画で作り直す
void HexView::ReleaseRenderTarget() {
    if (d2dTarget) { ((ID2D1HwndRenderTarget*)d2dTarget)->Release(); d2dTarget = nullptr; }
}
void ResetViewRenderTargets() {
    for (HexView* v : g_views) { v->ReleaseRenderTarget(); v->Invalidate(); }
}

// Direct2D (ハードウェア優先) で描く。描けなかったときは false (GDI で描き直す)
bool HexView::PaintD2D(const RECT& rc) {
    if (!EnsureFactories() || !EnsureFontFace()) return false;
    auto t = (ID2D1HwndRenderTarget*)d2dTarget;
    D2D1_SIZE_U size = D2D1::SizeU((UINT32)rc.right, (UINT32)rc.bottom);
    if (!t) {
        // 96 DPI: Direct2D の単位をデバイスのピクセルにそろえる (セル位置は GDI と同じ整数ピクセル)
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_HARDWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(hwnd, size, D2D1_PRESENT_OPTIONS_IMMEDIATELY);
        if (FAILED(s_d2d->CreateHwndRenderTarget(&props, &hp, &t))) {
            props.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;   // ハードウェアが使えない環境 (リモート デスクトップなど)
            if (FAILED(s_d2d->CreateHwndRenderTarget(&props, &hp, &t))) return false;
        }
        t->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_DEFAULT);   // Windows の設定 (ClearType など) に従う
        d2dTarget = t;
    } else {
        D2D1_SIZE_U cur = t->GetPixelSize();
        if (cur.width != size.width || cur.height != size.height) t->Resize(size);
    }
    ID2D1SolidColorBrush* brush = nullptr;
    if (FAILED(t->CreateSolidColorBrush(D2D1::ColorF(0), &brush))) { ReleaseRenderTarget(); return false; }
    t->BeginDraw();
    t->SetTransform(D2D1::Matrix3x2F::Identity());
    {
        D2DPainter p(t, brush);
        PaintContent(p, rc);
    }
    HRESULT hr = t->EndDraw();
    brush->Release();
    if (hr == D2DERR_RECREATE_TARGET) {   // ディスプレイ ドライバーの更新などで描画先が失われた: 作り直して描き直す
        ReleaseRenderTarget();
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    if (FAILED(hr)) { ReleaseRenderTarget(); return false; }
    return true;
}

std::vector<std::shared_ptr<Document>> g_docs;
std::vector<HexView*> g_views;
HFONT g_hFont = nullptr;
int g_cellW = 8, g_cellH = 16;
static UINT s_cfBinary = 0;
static const wchar_t* kViewClass = L"StirForgeView";

// implemented in Frame.cpp / StructEdit.cpp
bool QueryCloseDocument(Document* doc, HWND owner);
bool StructRange(Document* doc, size_t& start, size_t& end);

// ---------------------------------------------------------------------------
HexView::HexView(std::shared_ptr<Document> d) : doc(std::move(d)) {
    insertMode = doc->openInsert;
    charPane = doc->openChar;
}

void RecreateFont() {
    if (g_hFont) DeleteObject(g_hFont);
    g_hFont = CreateFontIndirectW(&g_set.font);
    HDC dc = GetDC(nullptr);
    HFONT old = (HFONT)SelectObject(dc, g_hFont);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SIZE sz;
    GetTextExtentPoint32W(dc, L"0", 1, &sz);
    g_cellW = std::max<int>(1, sz.cx);
    g_cellH = std::max<int>(1, tm.tmHeight);
    SelectObject(dc, old);
    ReleaseDC(nullptr, dc);
}

int HexView::VisibleRows() const {
    RECT rc; GetClientRect(hwnd, &rc);
    return std::max(1, (int)(rc.bottom - g_cellH) / g_cellH);
}
int HexView::VisibleCols() const {
    RECT rc; GetClientRect(hwnd, &rc);
    return std::max(1, (int)rc.right / g_cellW);
}
int HexView::AddrDigits() const {
    uint64_t sz = doc->Size();
    int d = 0;
    if (g_set.addressBase == 16) { do { d++; sz >>= 4; } while (sz); }
    else { do { d++; sz /= 10; } while (sz); }
    return std::max(8, d);
}
int HexView::ColToX(int col) const {
    if (!g_set.scrollAddress && col < AddrCols()) return col * g_cellW;
    return (col - leftCol) * g_cellW;
}

bool HexView::HitTest(int x, int y, size_t& pos, bool& inChar, int& nib) const {
    int row = y < g_cellH ? 0 : (y - g_cellH) / g_cellH;
    uint64_t line = topLine + row;
    int col;
    if (!g_set.scrollAddress && x < AddrCols() * g_cellW) col = AddrCols();
    else col = (x < 0 ? 0 : x / g_cellW) + leftCol;
    int L = LineSize();
    int i;
    nib = 0;
    if (col < CharCol(0) - 1) {
        int rel = std::max(0, col - HexCol(0));
        i = rel / 3;
        if (rel % 3 == 1) nib = 1;
        inChar = false;
    } else {
        i = col - CharCol(0);
        inChar = true;
    }
    i = std::clamp(i, 0, L - 1);
    uint64_t p = line * L + i;
    if (p >= doc->Size()) { p = doc->Size(); nib = 0; }
    pos = (size_t)p;
    return true;
}

// ---------------------------------------------------------------------------
// Scrolling / caret

void HexView::UpdateScrollBars() {
    SCROLLINFO si{ sizeof(si) };
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    uint64_t total = TotalLines();
    si.nMin = 0;
    si.nMax = (int)std::min<uint64_t>(total - 1, INT_MAX - 1);
    si.nPage = VisibleRows();
    si.nPos = (int)std::min<uint64_t>(topLine, INT_MAX - 1);
    SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
    si.nMax = TotalCols() - 1;
    si.nPage = VisibleCols();
    si.nPos = leftCol;
    SetScrollInfo(hwnd, SB_HORZ, &si, TRUE);
}

void HexView::SetTop(int64_t line, bool propagate) {
    int64_t maxTop = std::max<int64_t>(0, (int64_t)TotalLines() - VisibleRows());
    line = std::clamp<int64_t>(line, 0, maxTop);
    if ((uint64_t)line == topLine) return;
    int64_t delta = line - (int64_t)topLine;
    topLine = (uint64_t)line;
    Invalidate();
    UpdateScrollBars();
    UpdateCaretPos();
    if (propagate && sync) {
        for (HexView* v : g_views)
            if (v != this && v->sync) v->SetTop((int64_t)v->topLine + delta, false);
    }
    OnViewScrolled(this);
}

void HexView::ScrollLines(int64_t delta) { SetTop((int64_t)topLine + delta); }

void HexView::EnsureVisible(size_t pos, bool center) {
    uint64_t line = pos / LineSize();
    int rows = VisibleRows();
    if (center && (line < topLine || line >= topLine + rows)) SetTop((int64_t)line - rows / 2);
    else if (line < topLine) SetTop((int64_t)line);
    else if (line >= topLine + rows) SetTop((int64_t)line - rows + 1);
    // horizontal
    int i = (int)(pos % LineSize());
    int col = charPane ? CharCol(i) : HexCol(i);
    int vis = VisibleCols();
    int dataStart = g_set.scrollAddress ? 0 : AddrCols();
    int maxLeft = std::max(0, TotalCols() - vis);
    int newLeft = leftCol;
    if (col - newLeft < dataStart) newLeft = col - dataStart;
    if (col + 2 - newLeft > vis) newLeft = col + 2 - vis;
    newLeft = std::clamp(newLeft, 0, maxLeft);
    if (newLeft != leftCol) { leftCol = newLeft; Invalidate(); UpdateScrollBars(); }
}

void HexView::UpdateCaretPos() {
    if (!hasFocus) return;
    size_t pos = caret;
    uint64_t line = pos / LineSize();
    int i = (int)(pos % LineSize());
    int col = charPane ? CharCol(i) : HexCol(i) + nibble;
    int x = ColToX(col);
    int y = g_cellH + (int)((int64_t)line - (int64_t)topLine) * g_cellH;
    bool visible = line >= topLine && line < topLine + VisibleRows() + 1;
    if (!g_set.scrollAddress && x < AddrCols() * g_cellW) visible = false;
    if (!visible) x = -1000;
    SetCaretPos(x, y);
}

void HexView::UpdateIme() {
    HIMC imc = ImmGetContext(hwnd);
    if (imc) {
        COMPOSITIONFORM cf{};
        cf.dwStyle = CFS_POINT;
        GetCaretPos(&cf.ptCurrentPos);
        ImmSetCompositionWindow(imc, &cf);
        ImmSetCompositionFontW(imc, &g_set.font);
        ImmReleaseContext(hwnd, imc);
    }
}

void HexView::AfterCaretMove() {
    UpdateCaretPos();
    if (charPane) UpdateIme();
    OnViewCaretChanged(this);
}

void HexView::SetCaret(size_t pos, bool ensureVisible) {
    caret = std::min(pos, doc->Size());
    nibble = 0;
    if (ensureVisible) EnsureVisible(caret, true);
    Invalidate();
    AfterCaretMove();
}

void HexView::Select(size_t start, size_t end) {
    start = std::min(start, doc->Size());
    end = std::min(end, doc->Size());
    anchor = start; anchorSet = true;
    caret = end; nibble = 0;
    EnsureVisible(end > start ? end - 1 : end, true);
    Invalidate();
    AfterCaretMove();
}

void HexView::MoveCaret(int64_t newPos, bool extend, bool keepNibble) {
    newPos = std::clamp<int64_t>(newPos, 0, (int64_t)doc->Size());
    if (extend || selMode) {
        if (!anchorSet) { anchor = caret; anchorSet = true; }
    } else if (anchorSet) {
        anchorSet = false;
    }
    caret = (size_t)newPos;
    if (!keepNibble) nibble = 0;
    EnsureVisible(caret);
    Invalidate();
    AfterCaretMove();
}

// ---------------------------------------------------------------------------
// Editing

bool HexView::CheckEditable() {
    if (doc->readOnly) { MessageBeep(MB_ICONASTERISK); return false; }
    return true;
}

void HexView::DeleteSelection() {
    if (!HasSel() || !CheckEditable()) return;
    size_t s = SelStart(), e = SelEnd();
    ClearSel();
    doc->Erase(s, e - s);
    caret = s; nibble = 0;
    EnsureVisible(caret);
    AfterCaretMove();
}

void HexView::TypeBytes(const std::vector<uint8_t>& bytes) {
    if (bytes.empty() || !CheckEditable()) return;
    size_t pos;
    if (HasSel()) {
        size_t s = SelStart(), e = SelEnd();
        ClearSel();
        doc->Modify(s, e - s, bytes.data(), bytes.size());
        pos = s;
    } else if (insertMode) {
        doc->Insert(caret, bytes.data(), bytes.size());
        pos = caret;
    } else {
        if (caret >= doc->Size() && !g_set.autoInsert) { MessageBeep(MB_ICONASTERISK); return; }
        doc->Overwrite(caret, bytes.data(), bytes.size());
        pos = caret;
    }
    caret = std::min(pos + bytes.size(), doc->Size());
    nibble = 0;
    EnsureVisible(caret);
    Invalidate();
    AfterCaretMove();
}

void HexView::Copy(bool cut) {
    if (!HasSel()) { MessageBeep(MB_ICONASTERISK); return; }
    if (cut && !CheckEditable()) return;
    size_t s = SelStart(), n = SelEnd() - s;
    const uint8_t* p = doc->data.data() + s;
    if (!OpenClipboard(hwnd)) return;
    EmptyClipboard();
    HGLOBAL hb = GlobalAlloc(GMEM_MOVEABLE, n + sizeof(uint64_t));
    if (hb) {
        uint8_t* q = (uint8_t*)GlobalLock(hb);
        uint64_t len = n;
        memcpy(q, &len, sizeof(len));
        memcpy(q + sizeof(len), p, n);
        GlobalUnlock(hb);
        SetClipboardData(s_cfBinary, hb);
    }
    std::wstring text = charPane ? DecodeBytes(p, n, doc->charset, doc->byteOrder) : ToHexString(p, n, true);
    HGLOBAL ht = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (ht) {
        memcpy(GlobalLock(ht), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
        GlobalUnlock(ht);
        SetClipboardData(CF_UNICODETEXT, ht);
    }
    CloseClipboard();
    if (cut) DeleteSelection();
    else if (g_set.clearSelect) { ClearSel(); Invalidate(); OnViewCaretChanged(this); }
}

void HexView::Paste() {
    if (!CheckEditable()) return;
    std::vector<uint8_t> bytes;
    if (!OpenClipboard(hwnd)) return;
    if (HANDLE hb = GetClipboardData(s_cfBinary)) {
        const uint8_t* q = (const uint8_t*)GlobalLock(hb);
        if (q) {
            uint64_t len; memcpy(&len, q, sizeof(len));
            if (len <= GlobalSize(hb) - sizeof(len)) bytes.assign(q + sizeof(len), q + sizeof(len) + len);
            GlobalUnlock(hb);
        }
    } else if (HANDLE ht = GetClipboardData(CF_UNICODETEXT)) {
        const wchar_t* w = (const wchar_t*)GlobalLock(ht);
        if (w) {
            std::wstring text = w;
            GlobalUnlock(ht);
            if (charPane || !ParseHexBytes(text, bytes)) bytes = EncodeString(text, doc->charset, doc->byteOrder);
        }
    }
    CloseClipboard();
    if (bytes.empty()) { MessageBeep(MB_ICONASTERISK); return; }
    size_t pos;
    if (HasSel()) {
        size_t s = SelStart(), e = SelEnd();
        ClearSel();
        doc->Modify(s, e - s, bytes.data(), bytes.size());
        pos = s;
    } else if (insertMode || !g_set.overwritePaste) {
        doc->Insert(caret, bytes.data(), bytes.size());
        pos = caret;
    } else {
        doc->Overwrite(caret, bytes.data(), bytes.size());
        pos = caret;
    }
    caret = std::min(pos + bytes.size(), doc->Size());
    nibble = 0;
    EnsureVisible(caret);
    Invalidate();
    AfterCaretMove();
}

void HexView::Undo() {
    size_t c;
    ClearSel();
    if (doc->Undo(c)) { caret = std::min(c, doc->Size()); nibble = 0; EnsureVisible(caret, true); Invalidate(); AfterCaretMove(); }
    else MessageBeep(MB_ICONASTERISK);
}
void HexView::Redo() {
    size_t c;
    ClearSel();
    if (doc->Redo(c)) { caret = std::min(c, doc->Size()); nibble = 0; EnsureVisible(caret, true); Invalidate(); AfterCaretMove(); }
    else MessageBeep(MB_ICONASTERISK);
}

void NotifyDocChanged(Document* doc, size_t pos, size_t removed, size_t inserted) {
    auto adj = [&](size_t& p) {
        if (p > pos) {
            if (p >= pos + removed) p = p - removed + inserted;
            else p = pos + inserted;
        }
        p = std::min(p, doc->Size());
    };
    for (HexView* v : g_views) {
        if (v->doc.get() != doc) continue;
        adj(v->caret);
        if (v->anchorSet) adj(v->anchor);
        v->UpdateScrollBars();
        v->Invalidate();
    }
    OnDocumentEdited(doc);
}

// ---------------------------------------------------------------------------
// Painting

void HexView::Paint(HDC hdcWin, const RECT&) {
    RECT rc; GetClientRect(hwnd, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    if (g_set.hwRender && PaintD2D(rc)) return;
    ReleaseRenderTarget();
    // GDI: メモリ上のビットマップに描いてから転送する (ちらつき防止)
    HDC dc = CreateCompatibleDC(hdcWin);
    HBITMAP bmp = CreateCompatibleBitmap(hdcWin, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    HGDIOBJ oldFont = SelectObject(dc, g_hFont);
    {
        GdiPainter p(dc, rc);
        PaintContent(p, rc);
    }
    BitBlt(hdcWin, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

void HexView::PaintContent(Painter& P, const RECT& rc) {
    const ColorPair* C = g_set.colors;
    P.Rect(0, 0, rc.right, rc.bottom, C[CK_DATA].back);

    const int L = LineSize();
    const int cw = g_cellW, ch = g_cellH;
    const int addrCols = AddrCols();
    const int digits = AddrDigits();
    const size_t size = doc->Size();
    const uint8_t* data = doc->data.data();
    const size_t selS = SelStart(), selE = SelEnd();
    const bool hasSel = HasSel();
    bool hilite[256] = {};
    for (uint8_t b : g_set.hiliteCodes) hilite[b] = true;
    size_t stS = 0, stE = 0;
    bool hasStruct = StructRange(doc.get(), stS, stE);

    std::vector<TextItem> texts;
    texts.reserve(4096);
    // 背景 (cells セル分) と文字 (1 文字 1 セル)
    auto text = [&](int x, int y, int cells, const wchar_t* s, int n, COLORREF fg, COLORREF bk) {
        P.Rect(x, y, x + cells * cw, y + ch, bk);
        for (int k = 0; k < n; k++) if (s[k] != L' ') texts.push_back({ x + k * cw, y, s[k], 1, fg });
    };
    auto flush = [&]() { P.Texts(texts, cw); texts.clear(); };
    auto inDiff = [&](size_t p) {
        if (!doc->showDiff || doc->diffs.empty()) return false;
        auto it = std::upper_bound(doc->diffs.begin(), doc->diffs.end(), std::make_pair(p, SIZE_MAX));
        if (it == doc->diffs.begin()) return false;
        --it;
        return p >= it->first && p < it->second;
    };
    auto cellColor = [&](size_t p, bool paneActive, COLORREF& fg, COLORREF& bk) {
        fg = C[CK_DATA].text; bk = C[CK_DATA].back;
        if (hilite[data[p]]) fg = C[CK_HILITE].text;
        if (hasStruct && p >= stS && p < stE) { fg = C[CK_STRUCT].text; bk = C[CK_STRUCT].back; }
        if (inDiff(p)) { fg = C[CK_COMPARE].text; bk = C[CK_COMPARE].back; }
        auto m = doc->marks.find(p);
        if (m != doc->marks.end()) { fg = C[CK_MARK1 + m->second - 1].text; bk = C[CK_MARK1 + m->second - 1].back; }
        if (hasSel && p >= selS && p < selE && (paneActive || g_set.selectBoth)) std::swap(fg, bk);
    };

    int rows = VisibleRows() + 1;
    int dataClipX = g_set.scrollAddress ? 0 : addrCols * cw;
    // --- data area (clipped when the address column is fixed)
    P.PushClip(dataClipX, ch, rc.right, rc.bottom);
    int carry = 0;
    struct Cell { uint32_t cp; bool wide; bool cont; };
    std::vector<Cell> cells(L + 4);
    std::vector<FallbackGlyph> fallback;
    for (int r = 0; r < rows; r++) {
        uint64_t line = topLine + r;
        uint64_t base = line * (uint64_t)L;
        if (base > size) break;
        int y = ch + r * ch;
        // hex
        for (int i = 0; i < L; i++) {
            uint64_t p = base + i;
            if (p >= size) break;
            COLORREF fg, bk;
            cellColor((size_t)p, !charPane, fg, bk);
            wchar_t s[2];
            static const wchar_t* hx = L"0123456789ABCDEF";
            s[0] = hx[data[p] >> 4]; s[1] = hx[data[p] & 15];
            bool joinNext = (i < L - 1 && p + 1 < size && hasSel && p >= selS && p + 1 < selE && (!charPane || g_set.selectBoth));
            text(ColToX(HexCol(i)), y, joinNext ? 3 : 2, s, 2, fg, bk);
        }
        // characters
        for (int i = 0; i < L; i++) cells[i] = { 0, false, false };
        int i = 0;
        for (; i < carry && i < L; i++) cells[i].cont = true;
        carry = 0;
        while (i < L && base + i < size) {
            uint32_t c; bool wide;
            size_t p = (size_t)(base + i);
            int len = DecodeCodePoint(data + p, size - p, doc->charset, doc->byteOrder, c, wide);
            cells[i] = { c, wide, false };
            for (int k = 1; k < len; k++) {
                if (i + k < L) cells[i + k].cont = true; else carry++;
            }
            i += len;
        }
        for (int j = 0; j < L; j++) {
            uint64_t p = base + j;
            if (p >= size) break;
            COLORREF fg, bk;
            cellColor((size_t)p, charPane, fg, bk);
            int x = ColToX(CharCol(j));
            // 背景はセルごとに自分の色 (全角文字の 2 セル目もそのバイトの色)。文字は後でまとめて描く
            P.Rect(x, y, x + cw, y + ch, bk);
            if (cells[j].cont) continue;
            uint32_t cp = cells[j].cp;
            int w = cells[j].wide ? 2 : 1;
            if (w == 2 && (j + 1 >= L || base + j + 1 >= size)) P.Rect(x + cw, y, x + 2 * cw, y + ch, bk);   // 行末・ファイル末ではみ出す分
            bool vs16 = false;   // followed by U+FE0F: the data asks for the (color) emoji form
            if (cp) {
                int k = j + 1;
                while (k < L && cells[k].cont) k++;
                vs16 = k < L && cells[k].cp == 0xFE0F;
            }
            if (cp && (cp >= 0x10000 || vs16 || IsInvisibleCodePoint(cp) || P.Missing((wchar_t)cp))) {
                // the glyph by DirectWrite after the rows (joiners: none)
                if (!IsInvisibleCodePoint(cp)) fallback.push_back({ x, y, w, cp, fg, vs16 });
                continue;
            }
            texts.push_back({ x, y, cp ? (wchar_t)cp : L'.', w, fg });
        }
    }
    flush();
    {
        RECT clip{ dataClipX, ch, rc.right, rc.bottom };
        P.Fallback(clip, fallback, cw, ch);
    }
    // sub caret (frame in the inactive pane)
    if (g_set.showSubCaret && hasFocus) {
        uint64_t line = caret / L;
        if (line >= topLine && line < topLine + rows) {
            int i = (int)(caret % L);
            int y = ch + (int)(line - topLine) * ch;
            int x = charPane ? ColToX(HexCol(i)) : ColToX(CharCol(i));
            int w = charPane ? 2 : 1;
            P.Frame(x, y, x + w * cw, y + ch, C[CK_DATA].text);
        }
    }
    P.PopClip();

    // --- address column
    P.PushClip(0, ch, g_set.scrollAddress ? rc.right : addrCols * cw, rc.bottom);
    P.Rect(ColToX(0), ch, ColToX(0) + (addrCols - 1) * cw, rc.bottom, C[CK_ADDRESS].back);
    for (int r = 0; r < rows; r++) {
        uint64_t base = (topLine + r) * (uint64_t)L;
        if (base > size) break;
        std::wstring s = g_set.addressBase == 16 ? Fmt(L" %0*llX", digits, (unsigned long long)base)
                                                 : Fmt(L" %0*llu", digits, (unsigned long long)base);
        text(ColToX(0), ch + r * ch, digits + 1, s.c_str(), (int)s.size(), C[CK_ADDRESS].text, C[CK_ADDRESS].back);
    }
    flush();
    P.PopClip();

    // --- header
    P.Rect(0, 0, rc.right, ch, C[CK_HEADER].back);
    P.PushClip(dataClipX, 0, rc.right, ch);
    for (int i = 0; i < L; i++) {
        std::wstring s = g_set.addressBase == 16 ? Fmt(L"%02X", i & 0xFF) : Fmt(L"%02d", i % 100);
        text(ColToX(HexCol(i)), 0, 2, s.c_str(), 2, C[CK_HEADER].text, C[CK_HEADER].back);
        wchar_t d = g_set.addressBase == 16 ? L"0123456789ABCDEF"[i & 15] : (wchar_t)(L'0' + i % 10);
        text(ColToX(CharCol(i)), 0, 1, &d, 1, C[CK_HEADER].text, C[CK_HEADER].back);
    }
    flush();
    P.PopClip();
    P.PushClip(0, 0, g_set.scrollAddress ? rc.right : addrCols * cw, ch);
    text(ColToX(0), 0, digits + 1, L" ADDRESS", 8, C[CK_HEADER].text, C[CK_HEADER].back);
    flush();
    P.PopClip();
}

// ---------------------------------------------------------------------------
// Input

void HexView::OnKeyDown(WPARAM vk) {
    bool shift = GetKeyState(VK_SHIFT) < 0;
    bool ctrl = GetKeyState(VK_CONTROL) < 0;
    int L = LineSize();
    int64_t c = (int64_t)caret;
    switch (vk) {
    case VK_LEFT:
        if (!shift && !charPane && nibble == 1 && !HasSel()) { nibble = 0; AfterCaretMove(); break; }
        MoveCaret(c - 1, shift); break;
    case VK_RIGHT: MoveCaret(c + 1, shift); break;
    case VK_UP:
        if (ctrl) { ScrollLines(-1); if (caret / L >= topLine + VisibleRows()) MoveCaret(c - L, shift); break; }
        if (c >= L) MoveCaret(c - L, shift, true); break;
    case VK_DOWN:
        if (ctrl) { ScrollLines(1); if (caret / L < topLine) MoveCaret(c + L, shift); break; }
        if (c + L <= (int64_t)doc->Size()) MoveCaret(c + L, shift, true);
        break;
    case VK_PRIOR: {
        int rows = VisibleRows();
        int64_t n = std::max<int64_t>(c - (int64_t)rows * L, c % L);
        SetTop((int64_t)topLine - rows);
        MoveCaret(n, shift);
        break;
    }
    case VK_NEXT: {
        int rows = VisibleRows();
        int64_t n = c + (int64_t)rows * L;
        if (n > (int64_t)doc->Size()) n = (int64_t)doc->Size();
        SetTop((int64_t)topLine + rows);
        MoveCaret(n, shift);
        break;
    }
    case VK_HOME:
        if (ctrl) MoveCaret(0, shift); else MoveCaret(c - c % L, shift);
        break;
    case VK_END:
        if (ctrl) MoveCaret((int64_t)doc->Size(), shift);
        else MoveCaret(std::min<int64_t>(c - c % L + L - 1, (int64_t)doc->Size()), shift);
        break;
    case VK_TAB:
        charPane = !charPane; nibble = 0;
        UpdateIme();
        { HIMC dummy = ImmAssociateContext(hwnd, charPane ? defaultImc : nullptr); if (!charPane && dummy) defaultImc = dummy; }
        EnsureVisible(caret); Invalidate(); AfterCaretMove();
        break;
    case VK_INSERT:
        OnCommand(ID_EDIT_INSMODE);
        break;
    case VK_DELETE:
        if (!CheckEditable()) break;
        if (HasSel()) DeleteSelection();
        else if (caret < doc->Size()) { doc->Erase(caret, 1); nibble = 0; Invalidate(); AfterCaretMove(); }
        break;
    case VK_BACK:
        if (!CheckEditable()) break;
        if (HasSel()) DeleteSelection();
        else if (caret > 0) { doc->Erase(caret - 1, 1); caret--; nibble = 0; EnsureVisible(caret); Invalidate(); AfterCaretMove(); }
        break;
    case VK_ESCAPE:
        if (HasSel() && g_set.escCancelSelect) { ClearSel(); Invalidate(); AfterCaretMove(); }
        else if (g_set.enableEscMenu) KeyMap_StartTwoStroke(3);   // Esc メニュー works like a 2-stroke key
        break;
    }
}

void HexView::OnChar(wchar_t ch) {
    if (ch < 0x20 || (GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0)) return;
    if (!charPane) {
        int v;
        if (ch >= L'0' && ch <= L'9') v = ch - L'0';
        else if (ch >= L'a' && ch <= L'f') v = ch - L'a' + 10;
        else if (ch >= L'A' && ch <= L'F') v = ch - L'A' + 10;
        else if (ch >= 0xFF10 && ch <= 0xFF19) v = ch - 0xFF10;        // full-width digits
        else if (ch >= 0xFF21 && ch <= 0xFF26) v = ch - 0xFF21 + 10;
        else if (ch >= 0xFF41 && ch <= 0xFF46) v = ch - 0xFF41 + 10;
        else { MessageBeep(MB_ICONASTERISK); return; }
        if (!CheckEditable()) return;
        if (HasSel()) {
            size_t s = SelStart();
            if (insertMode) DeleteSelection();
            ClearSel();
            caret = s; nibble = 0;
        }
        if (nibble == 0) {
            uint8_t b = (uint8_t)(v << 4);
            if (insertMode) doc->Insert(caret, &b, 1);
            else if (caret < doc->Size()) { b = (uint8_t)((doc->data[caret] & 0x0F) | (v << 4)); doc->Overwrite(caret, &b, 1); }
            else if (g_set.autoInsert) doc->Insert(caret, &b, 1);
            else { MessageBeep(MB_ICONASTERISK); return; }
            nibble = 1;
        } else {
            if (caret >= doc->Size()) { nibble = 0; return; }
            uint8_t b = (uint8_t)((doc->data[caret] & 0xF0) | v);
            if (!doc->AmendLast(caret, b)) doc->Overwrite(caret, &b, 1);
            caret++;
            nibble = 0;
        }
        EnsureVisible(caret);
        Invalidate();
        AfterCaretMove();
    } else {
        // Emoji and other characters outside the BMP arrive as two WM_CHARs (a surrogate pair).
        static wchar_t pendingHigh = 0;
        if (ch >= 0xD800 && ch <= 0xDBFF) { pendingHigh = ch; return; }
        std::wstring s;
        if (ch >= 0xDC00 && ch <= 0xDFFF) {
            if (!pendingHigh) return;
            s = { pendingHigh, ch };
        } else s.assign(1, ch);
        pendingHigh = 0;
        TypeBytes(EncodeString(s, doc->charset, doc->byteOrder));
    }
}

void HexView::DragTo(int x, int y) {
    size_t pos; bool inChar; int nib;
    HitTest(x, y, pos, inChar, nib);
    if (pos >= dragOrigin) { anchor = dragOrigin; caret = std::min(pos + 1, doc->Size()); }
    else { anchor = std::min(dragOrigin + 1, doc->Size()); caret = pos; }
    anchorSet = true;
    nibble = 0;
    Invalidate();
    AfterCaretMove();
}

// ---------------------------------------------------------------------------
// Commands

bool HexView::IsCommandEnabled(int id, bool& checked) {
    checked = false;
    switch (id) {
    case ID_EDIT_UNDO: return doc->CanUndo() && !doc->readOnly;
    case ID_EDIT_REDO: return doc->CanRedo() && !doc->readOnly;
    case ID_EDIT_CUT: case ID_EDIT_DELETESEL: case ID_EDIT_FILL: return HasSel() && !doc->readOnly;
    case ID_EDIT_COPY: case ID_EDIT_SAVESEL: return HasSel();
    case ID_EDIT_PASTE: return !doc->readOnly && (IsClipboardFormatAvailable(s_cfBinary) || IsClipboardFormatAvailable(CF_UNICODETEXT));
    case ID_EDIT_REVERT: return !doc->path.empty();
    case ID_EDIT_READONLY: checked = doc->readOnly; return true;
    case ID_EDIT_INSMODE: checked = insertMode; return true;
    case ID_EDIT_CHARMODE: checked = charPane; return true;
    case ID_JUMP_LASTCHANGE: return doc->lastChange >= 0;
    case ID_MARK_NEXT: case ID_MARK_PREV: case ID_MARK_CLEARALL: case ID_MARK_LIST: return !doc->marks.empty();
    case ID_CS_ASCII: case ID_CS_SJIS: case ID_CS_EUC: case ID_CS_UNICODE: case ID_CS_EBCDIC: case ID_CS_EBCDIK: case ID_CS_UTF8: {
        static const int ids[] = { ID_CS_ASCII, ID_CS_SJIS, ID_CS_EUC, ID_CS_UNICODE, ID_CS_EBCDIC, ID_CS_EBCDIK, ID_CS_UTF8 };
        checked = ids[doc->charset] == id;
        return true;
    }
    case ID_BO_LITTLE: checked = doc->byteOrder == BO_LITTLE; return true;
    case ID_BO_BIG: checked = doc->byteOrder == BO_BIG; return true;
    }
    return true;
}

bool HexView::OnCommand(int id) {
    int L = LineSize();
    int64_t c = (int64_t)caret;
    int rows = VisibleRows();
    switch (id) {
    case ID_CUR_LEFT: MoveCaret(c - 1, false); return true;
    case ID_CUR_RIGHT: MoveCaret(c + 1, false); return true;
    case ID_CUR_UP: if (c >= L) MoveCaret(c - L, false); return true;
    case ID_CUR_DOWN: if (c + L <= (int64_t)doc->Size()) MoveCaret(c + L, false); return true;
    case ID_JUMP_TOP: MoveCaret(0, GetKeyState(VK_SHIFT) < 0); return true;
    case ID_JUMP_END: MoveCaret((int64_t)doc->Size(), GetKeyState(VK_SHIFT) < 0); return true;
    case ID_CUR_HOME: MoveCaret(c - c % L, false); return true;
    case ID_CUR_LINEEND: MoveCaret(std::min<int64_t>(c - c % L + L - 1, (int64_t)doc->Size()), false); return true;
    case ID_CUR_FASTUP: MoveCaret(std::max<int64_t>(c % L, c - (int64_t)g_set.scrollLines * L), false); return true;
    case ID_CUR_FASTDOWN: MoveCaret(std::min<int64_t>(c + (int64_t)g_set.scrollLines * L, (int64_t)doc->Size()), false); return true;
    case ID_CUR_PAGEUP: OnKeyDown(VK_PRIOR); return true;
    case ID_CUR_PAGEDOWN: OnKeyDown(VK_NEXT); return true;
    case ID_CUR_HALFUP: SetTop((int64_t)topLine - rows / 2); MoveCaret(std::max<int64_t>(c % L, c - (int64_t)(rows / 2) * L), false); return true;
    case ID_CUR_HALFDOWN: SetTop((int64_t)topLine + rows / 2); MoveCaret(std::min<int64_t>(c + (int64_t)(rows / 2) * L, (int64_t)doc->Size()), false); return true;
    case ID_CUR_LINEUP: ScrollLines(-1); return true;
    case ID_CUR_LINEDOWN: ScrollLines(1); return true;
    case ID_JUMP_LASTCHANGE:
        if (doc->lastChange >= 0) { ClearSel(); SetCaret((size_t)doc->lastChange); }
        return true;
    case ID_SEL_MODE:
        selMode = !selMode;
        if (selMode) { anchor = caret; anchorSet = true; } else { anchorSet = false; Invalidate(); }
        OnViewCaretChanged(this);
        return true;
    case ID_SEL_LEFT: MoveCaret(c - 1, true); return true;
    case ID_SEL_RIGHT: MoveCaret(c + 1, true); return true;
    case ID_SEL_UP: if (c >= L) MoveCaret(c - L, true); return true;
    case ID_SEL_DOWN: MoveCaret(std::min<int64_t>(c + L, (int64_t)doc->Size()), true); return true;
    case ID_SEL_TOP: MoveCaret(0, true); return true;
    case ID_SEL_END: MoveCaret((int64_t)doc->Size(), true); return true;
    case ID_SEL_HOME: MoveCaret(c - c % L, true); return true;
    case ID_SEL_LINEEND: MoveCaret(std::min<int64_t>(c - c % L + L, (int64_t)doc->Size()), true); return true;
    case ID_SEL_PAGEUP:
        SetTop((int64_t)topLine - rows);
        MoveCaret(std::max<int64_t>(c % L, c - (int64_t)rows * L), true);
        return true;
    case ID_SEL_PAGEDOWN:
        SetTop((int64_t)topLine + rows);
        MoveCaret(std::min<int64_t>(c + (int64_t)rows * L, (int64_t)doc->Size()), true);
        return true;
    case ID_EDIT_SELECT_ALL: Select(0, doc->Size()); return true;
    case ID_EDIT_UNDO: if (CheckEditable()) Undo(); return true;
    case ID_EDIT_REDO: if (CheckEditable()) Redo(); return true;
    case ID_EDIT_CUT: Copy(true); return true;
    case ID_EDIT_COPY: Copy(false); return true;
    case ID_EDIT_PASTE: Paste(); return true;
    case ID_EDIT_DELETESEL: DeleteSelection(); return true;
    case ID_EDIT_DELETE1: OnKeyDown(VK_DELETE); return true;
    case ID_EDIT_BACKSPACE: OnKeyDown(VK_BACK); return true;
    case ID_EDIT_INSMODE:
        insertMode = !insertMode;
        if (hasFocus) { DestroyCaret(); CreateCaret(hwnd, nullptr, insertMode ? 2 : g_cellW, g_cellH); ShowCaret(hwnd); }
        AfterCaretMove();
        return true;
    case ID_EDIT_CHARMODE: OnKeyDown(VK_TAB); return true;
    case ID_EDIT_READONLY:
        doc->readOnly = !doc->readOnly;
        if (!doc->readOnly) doc->Lock(); else doc->Unlock();
        UpdateStatusBar();
        return true;
    case ID_EDIT_REVERT:
        if (doc->path.empty()) return true;
        if (MsgBox(hwnd, L"編集内容を破棄してファイルを再読み込みします", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return true;
        ClearSel();
        doc->Revert(hwnd);
        caret = std::min(caret, doc->Size());
        for (HexView* v : ViewsOf(doc.get())) { v->UpdateScrollBars(); v->Invalidate(); }
        AfterCaretMove();
        return true;
    case ID_MARK_TOGGLE: case ID_MARK2_TOGGLE: case ID_MARK3_TOGGLE: {
        int kind = id == ID_MARK_TOGGLE ? 1 : id == ID_MARK2_TOGGLE ? 2 : 3;
        auto it = doc->marks.find(caret);
        if (it != doc->marks.end() && it->second == kind) doc->marks.erase(it);
        else doc->marks[caret] = kind;
        InvalidateDocViews(doc.get());
        return true;
    }
    // Like the original, moving past the last mark wraps to the first one and vice versa.
    case ID_MARK_NEXT: {
        if (doc->marks.empty()) { MessageBeep(MB_ICONASTERISK); return true; }
        auto it = doc->marks.upper_bound(caret);
        if (it == doc->marks.end()) it = doc->marks.begin();
        ClearSel(); SetCaret(it->first);
        return true;
    }
    case ID_MARK_PREV: {
        if (doc->marks.empty()) { MessageBeep(MB_ICONASTERISK); return true; }
        auto it = doc->marks.lower_bound(caret);
        if (it == doc->marks.begin()) it = doc->marks.end();
        --it; ClearSel(); SetCaret(it->first);
        return true;
    }
    case ID_MARK_CLEARALL:
        doc->marks.clear();
        InvalidateDocViews(doc.get());
        return true;
    case ID_CS_ASCII: case ID_CS_SJIS: case ID_CS_EUC: case ID_CS_UNICODE: case ID_CS_EBCDIC: case ID_CS_EBCDIK: case ID_CS_UTF8: {
        static const int ids[] = { ID_CS_ASCII, ID_CS_SJIS, ID_CS_EUC, ID_CS_UNICODE, ID_CS_EBCDIC, ID_CS_EBCDIK, ID_CS_UTF8 };
        for (int i = 0; i < CS_COUNT; i++) if (ids[i] == id) doc->charset = i;
        InvalidateDocViews(doc.get());
        UpdateViewTitles(doc.get());   // the title shows "[charset]"
        UpdateStatusBar();
        return true;
    }
    case ID_BO_LITTLE: case ID_BO_BIG:
        doc->byteOrder = id == ID_BO_BIG ? BO_BIG : BO_LITTLE;
        InvalidateDocViews(doc.get());
        OnDocumentEdited(doc.get());
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Window procedure

LRESULT HexView::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        defaultImc = ImmGetContext(hwnd);
        if (defaultImc) ImmReleaseContext(hwnd, defaultImc);
        if (!charPane) ImmAssociateContext(hwnd, nullptr);
        DragAcceptFiles(hwnd, TRUE);
        UpdateScrollBars();
        break;
    case WM_SIZE:
        UpdateScrollBars();
        SetTop((int64_t)topLine, false);
        UpdateCaretPos();
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        Paint(dc, ps.rcPaint);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETFOCUS:
        hasFocus = true;
        CreateCaret(hwnd, nullptr, insertMode ? 2 : g_cellW, g_cellH);
        ShowCaret(hwnd);
        UpdateCaretPos();
        Invalidate();
        OnViewCaretChanged(this);
        break;
    case WM_KILLFOCUS:
        hasFocus = false;
        DestroyCaret();
        Invalidate();
        break;
    case WM_VSCROLL: {
        int rows = VisibleRows();
        switch (LOWORD(wp)) {
        case SB_LINEUP: ScrollLines(-1); break;
        case SB_LINEDOWN: ScrollLines(1); break;
        case SB_PAGEUP: ScrollLines(-rows); break;
        case SB_PAGEDOWN: ScrollLines(rows); break;
        case SB_TOP: SetTop(0); break;
        case SB_BOTTOM: SetTop((int64_t)TotalLines()); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: {
            SCROLLINFO si{ sizeof(si), SIF_TRACKPOS };
            GetScrollInfo(hwnd, SB_VERT, &si);
            SetTop(si.nTrackPos);
            break;
        }
        }
        return 0;
    }
    case WM_HSCROLL: {
        int vis = VisibleCols();
        int nl = leftCol;
        switch (LOWORD(wp)) {
        case SB_LINELEFT: nl--; break;
        case SB_LINERIGHT: nl++; break;
        case SB_PAGELEFT: nl -= vis; break;
        case SB_PAGERIGHT: nl += vis; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: {
            SCROLLINFO si{ sizeof(si), SIF_TRACKPOS };
            GetScrollInfo(hwnd, SB_HORZ, &si);
            nl = si.nTrackPos;
            break;
        }
        }
        nl = std::clamp(nl, 0, std::max(0, TotalCols() - vis));
        if (nl != leftCol) { leftCol = nl; Invalidate(); UpdateScrollBars(); UpdateCaretPos(); }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        wheelAccum += GET_WHEEL_DELTA_WPARAM(wp);
        int n = wheelAccum / WHEEL_DELTA;
        wheelAccum -= n * WHEEL_DELTA;
        if (n) ScrollLines(-(int64_t)n * g_set.scrollLines);
        return 0;
    }
    case WM_KEYDOWN:
        OnKeyDown(wp);
        return 0;
    case WM_CHAR:
        OnChar((wchar_t)wp);
        return 0;
    case WM_IME_STARTCOMPOSITION:
        UpdateIme();
        break;
    case WM_LBUTTONDOWN: {
        SetFocus(hwnd);
        size_t pos; bool inChar; int nib;
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (y < g_cellH) return 0;
        HitTest(x, y, pos, inChar, nib);
        if (inChar != charPane) {
            charPane = inChar;
            HIMC prev = ImmAssociateContext(hwnd, charPane ? defaultImc : nullptr);
            if (!charPane && prev) defaultImc = prev;
        }
        if (wp & MK_SHIFT) {
            if (!anchorSet) { anchor = caret; anchorSet = true; }
            caret = pos; nibble = 0;
        } else {
            anchorSet = false;
            selMode = false;
            caret = pos; nibble = inChar ? 0 : nib;
            dragOrigin = pos;
            dragging = true;
            SetCapture(hwnd);
        }
        Invalidate();
        AfterCaretMove();
        return 0;
    }
    case WM_MOUSEMOVE:
        if (dragging && GetCapture() == hwnd) {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            RECT rc; GetClientRect(hwnd, &rc);
            if (y < g_cellH) ScrollLines(-1);
            else if (y >= rc.bottom) ScrollLines(1);
            DragTo(x, std::clamp(y, (int)g_cellH, (int)rc.bottom - 1));
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging) { dragging = false; ReleaseCapture(); }
        return 0;
    case WM_CONTEXTMENU: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (pt.x == -1) { GetCaretPos(&pt); pt.y += g_cellH; ClientToScreen(hwnd, &pt); }
        KeyMap_ShowUserMenu(UM_CONTEXT, &pt);   // コンテキストメニュー (user configurable)
        return 0;
    }
    case WM_DROPFILES:
        return SendMessageW(g_hFrame, WM_DROPFILES, wp, lp);
    case WM_MDIACTIVATE:
        if ((HWND)lp == hwnd) { SetFocus(hwnd); OnViewCaretChanged(this); }
        break;
    case WM_MOVING:
        OnViewMoving(hwnd, (RECT*)lp);
        return TRUE;
    case WM_SIZING:
        OnViewSizing(hwnd, wp, (RECT*)lp);
        return TRUE;
    case WM_CLOSE:
        if (ViewsOf(doc.get()).size() == 1 && !QueryCloseDocument(doc.get(), hwnd)) return 0;
        SendMessageW(g_hMDIClient, WM_MDIDESTROY, (WPARAM)hwnd, 0);
        return 0;
    case WM_DESTROY: {
        ReleaseRenderTarget();
        g_views.erase(std::remove(g_views.begin(), g_views.end(), this), g_views.end());
        Document* d = doc.get();
        if (ViewsOf(d).empty()) {
            if (g_set.restoreCaret && !d->path.empty()) SaveCaretMemory(d->path, caret);
            g_docs.erase(std::remove_if(g_docs.begin(), g_docs.end(), [&](auto& p) { return p.get() == d; }), g_docs.end());
        } else UpdateViewTitles(d);
        break;
    }
    case WM_NCDESTROY: {
        LRESULT r = DefMDIChildProcW(hwnd, msg, wp, lp);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        delete this;
        UpdateStatusBar();
        OnViewCaretChanged(nullptr);
        return r;
    }
    }
    return DefMDIChildProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// MDI child windows snap to the edges of the MDI client area and of the other windows, and are
// kept inside the client area while they are moved or sized (addition).

static RECT MdiClientScreenRect() {
    RECT cl; GetClientRect(g_hMDIClient, &cl);
    MapWindowPoints(g_hMDIClient, nullptr, (POINT*)&cl, 2);
    return cl;
}

static std::vector<RECT> SiblingRects(HWND self) {
    std::vector<RECT> v;
    for (HWND c = GetWindow(g_hMDIClient, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        if (c == self || !IsWindowVisible(c) || IsIconic(c) || GetWindow(c, GW_OWNER)) continue;
        RECT r; GetWindowRect(c, &r);
        v.push_back(r);
    }
    return v;
}

// Best snap distance for an edge at `pos` to any of `targets` (0 when none is within th).
static int SnapDelta(int pos, const std::vector<int>& targets, int th, int& best) {
    int d = 0;
    for (int t : targets) if (abs(t - pos) <= th && abs(t - pos) < best) { best = abs(t - pos); d = t - pos; }
    return d;
}

static void SnapTargets(HWND self, const RECT& r, const RECT& cl, std::vector<int>& xs, std::vector<int>& ys) {
    xs = { cl.left, cl.right };
    ys = { cl.top, cl.bottom };
    for (const RECT& s : SiblingRects(self)) {
        // only windows beside each other on the other axis
        if (s.top < r.bottom && s.bottom > r.top) { xs.push_back(s.left); xs.push_back(s.right); }
        if (s.left < r.right && s.right > r.left) { ys.push_back(s.top); ys.push_back(s.bottom); }
    }
}

static void OnViewMoving(HWND self, RECT* r) {
    RECT cl = MdiClientScreenRect();
    const int th = Dpi(10);
    std::vector<int> xs, ys;
    SnapTargets(self, *r, cl, xs, ys);
    int best = th + 1;
    int dl = SnapDelta(r->left, xs, th, best);
    int dr = SnapDelta(r->right, xs, th, best);
    int dx = dr ? dr : dl;
    best = th + 1;
    int dt = SnapDelta(r->top, ys, th, best);
    int db = SnapDelta(r->bottom, ys, th, best);
    int dy = db ? db : dt;
    OffsetRect(r, dx, dy);
    // keep inside the client area (a window wider than the area stays at its left / top)
    if (r->right > cl.right) OffsetRect(r, cl.right - r->right, 0);
    if (r->left < cl.left) OffsetRect(r, cl.left - r->left, 0);
    if (r->bottom > cl.bottom) OffsetRect(r, 0, cl.bottom - r->bottom);
    if (r->top < cl.top) OffsetRect(r, 0, cl.top - r->top);
}

static void OnViewSizing(HWND self, WPARAM edge, RECT* r) {
    RECT cl = MdiClientScreenRect();
    const int th = Dpi(10);
    std::vector<int> xs, ys;
    SnapTargets(self, *r, cl, xs, ys);
    bool L = edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT;
    bool R = edge == WMSZ_RIGHT || edge == WMSZ_TOPRIGHT || edge == WMSZ_BOTTOMRIGHT;
    bool T = edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT;
    bool B = edge == WMSZ_BOTTOM || edge == WMSZ_BOTTOMLEFT || edge == WMSZ_BOTTOMRIGHT;
    int best;
    if (L) { best = th + 1; r->left += SnapDelta(r->left, xs, th, best); r->left = std::max(r->left, cl.left); }
    if (R) { best = th + 1; r->right += SnapDelta(r->right, xs, th, best); r->right = std::min(r->right, cl.right); }
    if (T) { best = th + 1; r->top += SnapDelta(r->top, ys, th, best); r->top = std::max(r->top, cl.top); }
    if (B) { best = th + 1; r->bottom += SnapDelta(r->bottom, ys, th, best); r->bottom = std::min(r->bottom, cl.bottom); }
}

// Moves windows that are partly outside the MDI client area (after the frame got smaller) back in.
void KeepViewsInside() {
    if (!g_hMDIClient) return;
    RECT cl; GetClientRect(g_hMDIClient, &cl);
    for (HWND c = GetWindow(g_hMDIClient, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        if (!IsWindowVisible(c) || IsIconic(c) || IsZoomed(c) || GetWindow(c, GW_OWNER)) continue;
        RECT r; GetWindowRect(c, &r);
        MapWindowPoints(nullptr, g_hMDIClient, (POINT*)&r, 2);
        RECT n = r;
        if (n.right > cl.right) OffsetRect(&n, cl.right - n.right, 0);
        if (n.left < cl.left) OffsetRect(&n, cl.left - n.left, 0);
        if (n.bottom > cl.bottom) OffsetRect(&n, 0, cl.bottom - n.bottom);
        if (n.top < cl.top) OffsetRect(&n, 0, cl.top - n.top);
        if (n.left != r.left || n.top != r.top)
            SetWindowPos(c, nullptr, n.left, n.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static LRESULT CALLBACK ViewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    HexView* v = (HexView*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (msg == WM_NCCREATE) {
        auto cs = (CREATESTRUCTW*)lp;
        auto mcs = (MDICREATESTRUCTW*)cs->lpCreateParams;
        v = (HexView*)mcs->lParam;
        v->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)v);
    }
    if (!v) return DefMDIChildProcW(hwnd, msg, wp, lp);
    return v->WndProc(msg, wp, lp);
}

void RegisterViewClass() {
    s_cfBinary = RegisterClipboardFormatW(L"Stirling Binary Data");
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = ViewProc;
    wc.hInstance = g_hInst;
    wc.hIcon = LoadIconW(g_hInst, MAKEINTRESOURCEW(IDI_DOC));
    wc.hIconSm = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(IDI_DOC), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursorW(nullptr, IDC_IBEAM);
    wc.lpszClassName = kViewClass;
    RegisterClassExW(&wc);
}

std::vector<HexView*> ViewsOf(Document* doc) {
    std::vector<HexView*> r;
    for (HexView* v : g_views) if (v->doc.get() == doc) r.push_back(v);
    return r;
}

void UpdateViewTitles(Document* doc) {
    auto vs = ViewsOf(doc);
    // "[SHIFT_JIS] name" so that the character set of each window is visible at a glance (addition)
    std::wstring name = Fmt(L"[%s] %s", CharsetName(doc->charset), doc->DisplayName(g_set.fullPath).c_str());
    for (size_t i = 0; i < vs.size(); i++) {
        std::wstring t = vs.size() > 1 ? Fmt(L"%s:%d", name.c_str(), (int)i + 1) : name;
        SetWindowTextW(vs[i]->hwnd, t.c_str());
    }
}

HexView* CreateView(std::shared_ptr<Document> doc) {
    if (std::find(g_docs.begin(), g_docs.end(), doc) == g_docs.end()) g_docs.push_back(doc);
    HexView* v = new HexView(doc);
    g_views.push_back(v);
    // inherit the current maximized state
    BOOL maximized = FALSE;
    SendMessageW(g_hMDIClient, WM_MDIGETACTIVE, 0, (LPARAM)&maximized);
    MDICREATESTRUCTW mcs{};
    mcs.szClass = kViewClass;
    mcs.szTitle = L"";
    mcs.hOwner = g_hInst;
    mcs.x = mcs.y = mcs.cx = mcs.cy = CW_USEDEFAULT;
    mcs.style = (maximized || g_set.maximizeDoc) ? WS_MAXIMIZE : 0;
    mcs.lParam = (LPARAM)v;
    HWND h = (HWND)SendMessageW(g_hMDIClient, WM_MDICREATE, 0, (LPARAM)&mcs);
    if (!h) {
        g_views.erase(std::remove(g_views.begin(), g_views.end(), v), g_views.end());
        delete v;
        return nullptr;
    }
    DarkMode_ApplyToWindow(h);
    UpdateViewTitles(doc.get());
    FitViewWindow(v);
    v->UpdateScrollBars();
    return v;
}

HexView* ActiveView() {
    if (!g_hMDIClient) return nullptr;
    HWND h = (HWND)SendMessageW(g_hMDIClient, WM_MDIGETACTIVE, 0, 0);
    return h ? ViewFromHwnd(h) : nullptr;
}

HexView* ViewFromHwnd(HWND h) {
    for (HexView* v : g_views) if (v->hwnd == h) return v;
    return nullptr;
}

void InvalidateDocViews(Document* doc) {
    for (HexView* v : g_views) if (v->doc.get() == doc) v->Invalidate();
}

void RefreshAllViews(bool layout) {
    for (HexView* v : g_views) {
        if (layout) {
            v->leftCol = 0;
            v->UpdateScrollBars();
            v->SetTop((int64_t)v->topLine, false);
            if (GetFocus() == v->hwnd) {
                DestroyCaret();
                CreateCaret(v->hwnd, nullptr, v->insertMode ? 2 : g_cellW, g_cellH);
                ShowCaret(v->hwnd);
            }
            v->UpdateCaretPos();
        }
        v->Invalidate();
    }
}
