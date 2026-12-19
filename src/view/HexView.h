// StirForge re-implementation - hex/char view (MDI child)
#pragma once
#include "Document.h"

class Painter;   // 描画先 (HexView.cpp)

class HexView {
public:
    HWND hwnd = nullptr;
    std::shared_ptr<Document> doc;
    size_t caret = 0;
    int nibble = 0;            // 0: high nibble, 1: low nibble (hex pane)
    bool charPane = false;     // caret in character area
    bool insertMode = false;
    bool anchorSet = false;    // selection anchor active
    size_t anchor = 0;
    bool selMode = false;      // "選択モード" (keyboard selection mode)
    uint64_t topLine = 0;
    int leftCol = 0;
    bool sync = false;         // synchronized scrolling
    int index = 0;             // window number when several views share a document

    explicit HexView(std::shared_ptr<Document> d);

    // selection [start, end)
    bool HasSel() const { return anchorSet && anchor != caret; }
    size_t SelStart() const { return HasSel() ? std::min(anchor, caret) : caret; }
    size_t SelEnd() const { return HasSel() ? std::max(anchor, caret) : caret; }
    void ClearSel() { anchorSet = false; selMode = false; }
    void Select(size_t start, size_t end);   // selects [start,end), caret at end

    // navigation
    void MoveCaret(int64_t newPos, bool extend, bool keepNibble = false);
    void SetCaret(size_t pos, bool ensureVisible = true);
    void EnsureVisible(size_t pos, bool center = false);
    void SetTop(int64_t line, bool propagate = true);
    void ScrollLines(int64_t delta);

    // editing
    bool CheckEditable();
    void DeleteSelection();
    void TypeBytes(const std::vector<uint8_t>& bytes);
    void Paste();
    void Copy(bool cut);
    void Undo();
    void Redo();

    // display
    void UpdateMetrics();
    void UpdateScrollBars();
    void UpdateCaretPos();
    void Invalidate() { InvalidateRect(hwnd, nullptr, FALSE); }
    int LineSize() const { return doc->lineSize; }
    uint64_t TotalLines() const { return doc->Size() / LineSize() + 1; }
    int VisibleRows() const;
    int VisibleCols() const;
    int AddrDigits() const;
    int AddrCols() const { return AddrDigits() + 3; }
    int HexCol(int i) const { return AddrCols() + 3 * i; }
    int CharCol(int i) const { return AddrCols() + 3 * LineSize() + 2 + i; }
    int TotalCols() const { return AddrCols() + 3 * LineSize() + 2 + LineSize() + 2; }
    int ColToX(int col) const;
    bool HitTest(int x, int y, size_t& pos, bool& inChar, int& nib) const;

    // message handlers
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);
    bool OnCommand(int id);
    bool IsCommandEnabled(int id, bool& checked);

    void Paint(HDC hdc, const RECT& rc);
    void ReleaseRenderTarget();   // ハードウェア描画先を捨てる (次の描画で作り直す)
    void OnKeyDown(WPARAM vk);
    void OnChar(wchar_t ch);
    void AfterCaretMove();
    void UpdateIme();

private:
    bool dragging = false;
    size_t dragOrigin = 0;
    HIMC defaultImc = nullptr;
    int wheelAccum = 0;
    bool hasFocus = false;
    void* d2dTarget = nullptr;    // ID2D1HwndRenderTarget* (ハードウェア描画先)
    bool PaintD2D(const RECT& rc);
    void PaintContent(Painter& p, const RECT& rc);
    void DragTo(int x, int y);
};

// global document / view registry
extern std::vector<std::shared_ptr<Document>> g_docs;
extern std::vector<HexView*> g_views;
extern HFONT g_hFont;
extern int g_cellW, g_cellH;

void RegisterViewClass();
void ResetViewRenderTargets();   // 全ビューの描画先を作り直す (描画方法の設定変更時)
HexView* CreateView(std::shared_ptr<Document> doc);
HexView* ActiveView();
void FitViewWindow(HexView* v); // Frame.cpp: size the window to the content width
HexView* ViewFromHwnd(HWND h);
std::vector<HexView*> ViewsOf(Document* doc);
void UpdateViewTitles(Document* doc);
void KeepViewsInside();   // moves MDI windows back inside the client area
void RecreateFont();
void RefreshAllViews(bool layout);
void InvalidateDocViews(Document* doc);

// implemented in Frame.cpp
void UpdateStatusBar();
void OnViewCaretChanged(HexView* v);
void OnViewScrolled(HexView* v);
void OnDocumentEdited(Document* doc);
