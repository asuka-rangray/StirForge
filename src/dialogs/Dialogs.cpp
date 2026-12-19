#include "DialogTheme.h"
// StirForge re-implementation - dialogs
#include "Frame.h"
#include "KeyMap.h"
#include "BarTable.h"
#include <functional>

int Dpi(int v);

// ===========================================================================
// Helpers
static void SetRadio(HWND d, int first, int last, int which) { CheckRadioButton(d, first, last, which); }
static bool IsChecked(HWND d, int id) { return IsDlgButtonChecked(d, id) == BST_CHECKED; }
static void SetCheck(HWND d, int id, bool b) { CheckDlgButton(d, id, b ? BST_CHECKED : BST_UNCHECKED); }

static std::wstring AddrFmt(uint64_t a, int base) {
    return base == 16 ? Fmt(L"%llX", (unsigned long long)a) : Fmt(L"%llu", (unsigned long long)a);
}
static std::wstring ValidRangeText(uint64_t size, int base) {
    return base == 16 ? Fmt(L"有効アドレス : 0 ～ %llX", (unsigned long long)size) : Fmt(L"有効アドレス : 0 ～ %llu", (unsigned long long)size);
}
static std::wstring ComboText(HWND d, int id) { return GetDlgText(d, id); }

static HexView* RequireView() {
    HexView* v = ActiveView();
    if (!v) MessageBeep(MB_ICONASTERISK);
    return v;
}

// ===========================================================================
// Search / replace / mismatch

namespace {
struct SearchState {
    std::vector<uint8_t> pattern;
    std::vector<uint8_t> replace;
    std::wstring findText, replText;
    bool findHex = true, replHex = true;
    int range = 0;            // 0: from cursor, 1: whole data (wrap), 2: selection
    size_t limS = 0, limE = 0;
    int mode = 0;             // 0: find, 2: mismatch
    bool valid = false;
} S;

HWND s_findDlg[3] = {};

bool BuildPattern(const std::wstring& text, bool hex, Document* d, std::vector<uint8_t>& out, HWND owner) {
    if (text.empty()) { MsgBox(owner, L"検索データが入力されていません", MB_OK | MB_ICONEXCLAMATION); return false; }
    if (hex) {
        if (!ParseHexBytes(text, out)) { MsgBox(owner, L"１６進数で入力してください", MB_OK | MB_ICONEXCLAMATION); return false; }
    } else out = EncodeString(text, d->charset, d->byteOrder);
    if (out.empty()) { MsgBox(owner, L"データの指定が不正です", MB_OK | MB_ICONEXCLAMATION); return false; }
    return true;
}

// returns position or -1
int64_t FindIn(const std::vector<uint8_t>& data, size_t lo, size_t hi, size_t start, bool forward, int mode,
               const std::vector<uint8_t>& p) {
    if (p.empty() || hi > data.size() || lo >= hi) return -1;
    const size_t m = p.size();
    if (mode == 2) {
        if (forward) {
            for (size_t i = std::max(start, lo); i < hi; i++) if (data[i] != p[(i - start) % m]) return (int64_t)i;
        } else {
            if (start <= lo) return -1;
            size_t k = 0;
            for (size_t i = std::min(start, hi); i-- > lo; k++) if (data[i] != p[(m - 1) - (k % m)]) return (int64_t)i;
        }
        return -1;
    }
    if (hi - lo < m) return -1;
    if (forward) {
        if (start < lo) start = lo;
        if (start + m > hi) return -1;
        auto it = std::search(data.begin() + start, data.begin() + hi, std::boyer_moore_horspool_searcher(p.begin(), p.end()));
        return it == data.begin() + hi ? -1 : (int64_t)(it - data.begin());
    } else {
        // last occurrence that starts before 'start'
        size_t endLimit = std::min(hi, start + m - 1);
        if (endLimit < lo + m) return -1;
        auto it = std::find_end(data.begin() + lo, data.begin() + endLimit, p.begin(), p.end());
        return it == data.begin() + endLimit ? -1 : (int64_t)(it - data.begin());
    }
}

bool DoSearch(HexView* v, bool forward, HWND owner) {
    if (!S.valid) return false;
    Document* d = v->doc.get();
    const auto& data = d->data;
    std::vector<uint8_t> pat = S.pattern;
    if (!S.findHex && S.mode != 2) pat = EncodeString(S.findText, d->charset, d->byteOrder);
    size_t lo = 0, hi = data.size();
    if (S.range == 2) { lo = std::min(S.limS, hi); hi = std::min(S.limE, hi); }
    size_t start;
    if (forward) start = v->HasSel() ? v->SelStart() + 1 : v->caret;
    else start = v->HasSel() ? v->SelStart() : v->caret;
    if (S.mode == 2 && forward && v->HasSel()) start = v->SelEnd();
    int64_t r = FindIn(data, lo, hi, start, forward, S.mode, pat);
    if (r < 0 && S.range == 1) r = FindIn(data, lo, hi, forward ? lo : hi, forward, S.mode, pat);
    if (r < 0) {
        if (g_set.searchFailMessage) MsgBox(owner, L"見つかりませんでした");
        else MessageBeep(MB_ICONASTERISK);
        return false;
    }
    size_t len = S.mode == 2 ? 1 : pat.size();
    v->Select((size_t)r, (size_t)r + len);
    return true;
}

void ReadFindDialog(HWND dlg, int mode, HexView* v) {
    S.mode = mode;
    if (mode == 2) {
        S.findText = GetDlgText(dlg, IDC_EDIT1007);
        S.findHex = true;
        S.range = IsChecked(dlg, IDC_RAD1017) ? 1 : IsChecked(dlg, IDC_RAD1018) ? 2 : 0;
    } else {
        S.findText = ComboText(dlg, IDC_COMBO1026);
        S.findHex = IsChecked(dlg, IDC_RAD1016);
        if (mode == 0) S.range = IsChecked(dlg, IDC_RAD1019) ? 1 : IsChecked(dlg, IDC_RAD1044) ? 2 : 0;
        else {
            S.replText = ComboText(dlg, IDC_COMBO1027);
            S.replHex = IsChecked(dlg, IDC_RAD1018);
            S.range = IsChecked(dlg, IDC_RAD1045) ? 1 : IsChecked(dlg, IDC_RAD1046) ? 2 : 0;
        }
    }
    (void)v;
}

bool PrepareSearch(HWND dlg, int mode, HexView* v) {
    ReadFindDialog(dlg, mode, v);
    S.valid = false;
    if (!BuildPattern(S.findText, S.findHex, v->doc.get(), S.pattern, dlg)) return false;
    if (mode != 2) {
        AddHistory(g_set.searchHist, S.findText);
        g_set.searchHexMode = S.findHex;
        FillCombo(GetDlgItem(dlg, IDC_COMBO1026), g_set.searchHist);
        SetDlgItemTextW(dlg, IDC_COMBO1026, S.findText.c_str());
    }
    S.valid = true;
    return true;
}

bool PrepareReplace(HWND dlg, HexView* v) {
    if (!PrepareSearch(dlg, 1, v)) return false;
    S.mode = 0;
    S.replace.clear();
    if (S.replText.empty()) {
        if (MsgBox(dlg, L"置換データが入力されていません\n\n検索データ削除モードで実行しますか？", MB_YESNO | MB_ICONQUESTION) != IDYES) return false;
    } else {
        if (S.replHex) { if (!ParseHexBytes(S.replText, S.replace)) { MsgBox(dlg, L"１６進数で入力してください", MB_OK | MB_ICONEXCLAMATION); return false; } }
        else S.replace = EncodeString(S.replText, v->doc->charset, v->doc->byteOrder);
        AddHistory(g_set.replaceHist, S.replText);
        g_set.replaceHexMode = S.replHex;
        FillCombo(GetDlgItem(dlg, IDC_COMBO1027), g_set.replaceHist);
        SetDlgItemTextW(dlg, IDC_COMBO1027, S.replText.c_str());
    }
    return true;
}

int ReplaceAll(HexView* v, size_t from) {
    Document* d = v->doc.get();
    std::vector<uint8_t> pat = S.findHex ? S.pattern : EncodeString(S.findText, d->charset, d->byteOrder);
    size_t lo = 0, hi = d->Size();
    if (S.range == 2) { lo = std::min(S.limS, hi); hi = std::min(S.limE, hi); }
    if (S.range == 0) lo = std::max(lo, from);
    const auto& data = d->data;
    std::vector<size_t> hits;
    size_t p = lo;
    for (;;) {
        int64_t r = FindIn(data, lo, hi, p, true, 0, pat);
        if (r < 0) break;
        hits.push_back((size_t)r);
        p = (size_t)r + pat.size();
    }
    if (hits.empty()) return 0;
    if (S.replace.size() == pat.size()) {
        d->BeginGroup();
        for (size_t h : hits) d->Overwrite(h, S.replace.data(), S.replace.size());
        d->EndGroup();
    } else {
        size_t s = hits.front(), e = hits.back() + pat.size();
        std::vector<uint8_t> out;
        out.reserve(e - s + hits.size() * S.replace.size());
        size_t cur = s;
        for (size_t h : hits) {
            out.insert(out.end(), data.begin() + cur, data.begin() + h);
            out.insert(out.end(), S.replace.begin(), S.replace.end());
            cur = h + pat.size();
        }
        d->Modify(s, e - s, out.data(), out.size());
    }
    v->ClearSel();
    v->SetCaret(std::min(hits.front(), d->Size()));
    return (int)hits.size();
}

INT_PTR CALLBACK ConfirmProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    if (msg == WM_INITDIALOG) {
        RECT r; GetWindowRect(g_hFrame, &r);
        RECT me; GetWindowRect(h, &me);
        SetWindowPos(h, nullptr, r.right - (me.right - me.left) - Dpi(30), r.top + Dpi(80), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == IDC_BTN_DOREPLACE || id == IDC_BTN_SKIP || id == IDC_BTN_REPLACEALL || id == IDCANCEL) { EndDialog(h, id); return TRUE; }
    }
    return FALSE;
}

void InteractiveReplace(HWND dlg, HexView* v, bool forward) {
    Document* d = v->doc.get();
    if (!v->CheckEditable()) return;
    if (!DoSearch(v, forward, dlg)) return;
    int count = 0;
    for (;;) {
        int r = (int)DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_REPLACE_CONFIRM), dlg, ConfirmProc, 0);
        if (r == IDCANCEL || r <= 0) break;
        size_t s = v->SelStart(), len = v->SelEnd() - s;
        if (r == IDC_BTN_REPLACEALL) {
            count += ReplaceAll(v, s);
            break;
        }
        if (r == IDC_BTN_DOREPLACE) {
            d->Modify(s, len, S.replace.data(), S.replace.size());
            count++;
            v->ClearSel();
            v->caret = forward ? s + S.replace.size() : s;
            v->nibble = 0;
        }
        bool sf = g_set.searchFailMessage;
        g_set.searchFailMessage = false;
        bool found;
        if (r == IDC_BTN_SKIP) found = DoSearch(v, forward, dlg);
        else {
            // after a replacement, continue from the end of the inserted data
            v->ClearSel();
            found = DoSearch(v, forward, dlg);
        }
        g_set.searchFailMessage = sf;
        if (!found) break;
    }
    if (count) MsgBox(dlg, Fmt(L"%d個置換しました", count));
}

INT_PTR CALLBACK FindProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    // DWLP_USER: mode | 0x100 (upward) | 0x200 (modal)
    int flags = (int)GetWindowLongPtrW(h, DWLP_USER);
    int mode = flags & 0xFF;
    bool modal = (flags & 0x200) != 0;
    switch (msg) {
    case WM_INITDIALOG: {
        flags = (int)lp;
        mode = flags & 0xFF;
        SetWindowLongPtrW(h, DWLP_USER, flags);
        if (flags & 0x100) {   // 上方向: 前検索 becomes the default button
            SendMessageW(h, DM_SETDEFID, IDC_BTN_PREV, 0);
            SendDlgItemMessageW(h, IDC_BTN_NEXT, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
            SendDlgItemMessageW(h, IDC_BTN_PREV, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
        }
        HexView* v = ActiveView();
        if (mode == 2) {
            SetDlgItemTextW(h, IDC_EDIT1007, S.mode == 2 ? S.findText.c_str() : L"00");
            SetRadio(h, IDC_RAD1016, IDC_RAD1018, v && v->HasSel() ? IDC_RAD1018 : IDC_RAD1016);
        } else {
            FillCombo(GetDlgItem(h, IDC_COMBO1026), g_set.searchHist);
            std::wstring init = g_set.searchHist.empty() ? L"" : g_set.searchHist[0];
            bool hex = g_set.searchHexMode;
            if (v && v->HasSel() && v->SelEnd() - v->SelStart() <= 64) {
                const uint8_t* p = v->doc->data.data() + v->SelStart();
                size_t n = v->SelEnd() - v->SelStart();
                if (v->charPane) { init = DecodeBytes(p, n, v->doc->charset, v->doc->byteOrder); hex = false; }
                else { init = ToHexString(p, n, true); hex = true; }
            }
            SetDlgItemTextW(h, IDC_COMBO1026, init.c_str());
            SetRadio(h, IDC_RAD1016, IDC_RAD1017, hex ? IDC_RAD1016 : IDC_RAD1017);
            if (mode == 0) SetRadio(h, IDC_RAD1018, IDC_RAD1044, v && v->HasSel() && v->SelEnd() - v->SelStart() > 64 ? IDC_RAD1044 : IDC_RAD1018);
            else {
                FillCombo(GetDlgItem(h, IDC_COMBO1027), g_set.replaceHist);
                if (!g_set.replaceHist.empty()) SetDlgItemTextW(h, IDC_COMBO1027, g_set.replaceHist[0].c_str());
                SetRadio(h, IDC_RAD1018, IDC_RAD1019, g_set.replaceHexMode ? IDC_RAD1018 : IDC_RAD1019);
                SetRadio(h, IDC_RAD1044, IDC_RAD1046, v && v->HasSel() && v->SelEnd() - v->SelStart() > 64 ? IDC_RAD1046 : IDC_RAD1044);
            }
        }
        if (v && v->HasSel()) { S.limS = v->SelStart(); S.limE = v->SelEnd(); }
        else { S.limS = 0; S.limE = 0; }
        CenterWindow(h, g_hFrame);
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDCANCEL) { if (modal) EndDialog(h, IDCANCEL); else DestroyWindow(h); return TRUE; }
        if (id == IDC_BTN_PREV || id == IDC_BTN_NEXT || id == IDC_BTN_REPLACEALL || id == IDOK) {
            HexView* v = RequireView();
            if (!v) return TRUE;
            bool forward = id == IDOK ? (flags & 0x100) == 0 : id != IDC_BTN_PREV;
            if (mode == 1) {
                if (!PrepareReplace(h, v)) return TRUE;
                if (id == IDC_BTN_REPLACEALL) {
                    if (!v->CheckEditable()) return TRUE;
                    int n = ReplaceAll(v, v->caret);
                    if (n == 0) { if (g_set.searchFailMessage) MsgBox(h, L"見つかりませんでした"); else MessageBeep(MB_ICONASTERISK); }
                    else MsgBox(h, Fmt(L"%d個置換しました", n));
                } else InteractiveReplace(h, v, forward);
            } else {
                if (!PrepareSearch(h, mode, v)) return TRUE;
                if (S.range == 1 && !v->HasSel()) {
                    // whole data: begin from the top (or end when searching backwards)
                    v->ClearSel();
                    v->caret = forward ? 0 : v->doc->Size();
                }
                if (DoSearch(v, forward, h) && modal) EndDialog(h, IDOK);
            }
            return TRUE;
        }
        break;
    }
    case WM_DESTROY:
        if (!modal) {
            UnregisterModeless(h);
            s_findDlg[mode] = nullptr;
        }
        break;
    }
    return FALSE;
}
} // namespace

void DoFindDialog(int mode, bool upward, bool modal) {
    if (!RequireView()) return;
    static const int ids[] = { IDD_FIND, IDD_REPLACE, IDD_MISMATCH };
    int flags = mode | (upward ? 0x100 : 0) | (modal ? 0x200 : 0);
    if (modal) {
        DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(ids[mode]), g_hFrame, FindProc, flags);
        return;
    }
    if (s_findDlg[mode]) { SetFocus(s_findDlg[mode]); SetActiveWindow(s_findDlg[mode]); return; }
    HWND h = CreateDialogParamW(g_hInst, MAKEINTRESOURCEW(ids[mode]), g_hFrame, FindProc, flags);
    s_findDlg[mode] = h;
    RegisterModeless(h);
    ShowWindow(h, SW_SHOW);
}

bool SearchAgain(bool forward) {
    HexView* v = RequireView();
    if (!v) return false;
    if (!S.valid) {
        if (g_set.searchHist.empty()) { DoFindDialog(0); return false; }
        S.findText = g_set.searchHist[0];
        S.findHex = g_set.searchHexMode;
        S.mode = 0;
        S.range = 0;
        if (!BuildPattern(S.findText, S.findHex, v->doc.get(), S.pattern, g_hFrame)) return false;
        S.valid = true;
    }
    int saveRange = S.range;
    if (S.range == 1) S.range = 1; // wrap
    bool r = DoSearch(v, forward, g_hFrame);
    S.range = saveRange;
    return r;
}

// ===========================================================================
// Address dialogs

namespace {
struct AddrDlg { const wchar_t* title; size_t maxAddr; size_t cur; size_t result; int base; };

INT_PTR CALLBACK GotoProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    AddrDlg* a = (AddrDlg*)GetWindowLongPtrW(h, DWLP_USER);
    auto refresh = [&](bool convert, int oldBase) {
        SetDlgItemTextW(h, IDC_STATIC1029, ValidRangeText(a->maxAddr, a->base).c_str());
        SetDlgItemTextW(h, IDC_STATIC1019, (a->base == 16 ? Fmt(L"現在アドレス : %llX", (unsigned long long)a->cur) : Fmt(L"現在アドレス : %llu", (unsigned long long)a->cur)).c_str());
        if (convert) {
            uint64_t v;
            if (ParseNumber(GetDlgText(h, IDC_EDIT1007), oldBase, v)) SetDlgItemTextW(h, IDC_EDIT1007, AddrFmt(v, a->base).c_str());
        }
    };
    switch (msg) {
    case WM_INITDIALOG:
        a = (AddrDlg*)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        if (a->title) SetWindowTextW(h, a->title);
        SetRadio(h, IDC_RAD1016, IDC_RAD1017, a->base == 16 ? IDC_RAD1017 : IDC_RAD1016);
        SetDlgItemTextW(h, IDC_EDIT1007, AddrFmt(a->cur, a->base).c_str());
        refresh(false, a->base);
        SendDlgItemMessageW(h, IDC_EDIT1007, EM_SETSEL, 0, -1);
        CenterWindow(h, g_hFrame);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_RAD1016: case IDC_RAD1017: {
            int ob = a->base;
            a->base = IsChecked(h, IDC_RAD1017) ? 16 : 10;
            if (ob != a->base) refresh(true, ob);
            return TRUE;
        }
        case IDOK: {
            std::wstring t = GetDlgText(h, IDC_EDIT1007);
            int64_t sign = 0;
            if (!t.empty() && (t[0] == L'+' || t[0] == L'-')) { sign = t[0] == L'+' ? 1 : -1; t.erase(0, 1); }
            uint64_t v;
            if (!ParseNumber(t, a->base, v)) { MsgBox(h, a->base == 16 ? L"１６進数で入力してください" : L"数字を入力してください", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            int64_t addr = sign ? (int64_t)a->cur + sign * (int64_t)v : (int64_t)v;
            if (addr < 0 || (uint64_t)addr > a->maxAddr) { MsgBox(h, L"指定アドレスは無効です", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            a->result = (size_t)addr;
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

bool AskAddress(HWND owner, const wchar_t* title, size_t maxAddr, size_t cur, size_t& out) {
    AddrDlg a{ title, maxAddr, cur, 0, g_set.addressBase };
    if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_GOTO), owner, GotoProc, (LPARAM)&a) != IDOK) return false;
    out = a.result;
    return true;
}

void DoGotoDialog() {
    HexView* v = RequireView();
    if (!v) return;
    size_t a;
    if (!AskAddress(g_hFrame, nullptr, v->doc->Size(), v->caret, a)) return;
    v->ClearSel();
    v->SetCaret(a);
    SetFocus(v->hwnd);
}

// Range dialogs (dump save / select range)
namespace {
struct RangeDlg { Document* doc; size_t s, e; int base; bool useSel; bool whole; std::wstring file; bool hasSel; };

bool ReadRange(HWND h, RangeDlg* r) {
    uint64_t a, b;
    if (!ParseNumber(GetDlgText(h, IDC_EDIT1013), r->base, a) || !ParseNumber(GetDlgText(h, IDC_EDIT1014), r->base, b)) {
        MsgBox(h, r->base == 16 ? L"１６進数で入力してください" : L"数字を入力してください", MB_OK | MB_ICONEXCLAMATION);
        return false;
    }
    if (a > b || b >= r->doc->Size()) { MsgBox(h, L"指定アドレスは無効です", MB_OK | MB_ICONEXCLAMATION); return false; }
    r->s = (size_t)a; r->e = (size_t)b + 1;
    return true;
}
void InitRange(HWND h, RangeDlg* r) {
    SetDlgItemTextW(h, IDC_STATIC1029, ValidRangeText(r->doc->Size() ? r->doc->Size() - 1 : 0, r->base).c_str());
    SetDlgItemTextW(h, IDC_EDIT1013, AddrFmt(r->s, r->base).c_str());
    SetDlgItemTextW(h, IDC_EDIT1014, AddrFmt(r->e ? r->e - 1 : 0, r->base).c_str());
    SetRadio(h, IDC_RAD1016, IDC_RAD1017, r->base == 16 ? IDC_RAD1017 : IDC_RAD1016);
}
void SwitchBase(HWND h, RangeDlg* r) {
    int nb = IsChecked(h, IDC_RAD1017) ? 16 : 10;
    if (nb == r->base) return;
    uint64_t a, b;
    bool oa = ParseNumber(GetDlgText(h, IDC_EDIT1013), r->base, a), ob = ParseNumber(GetDlgText(h, IDC_EDIT1014), r->base, b);
    r->base = nb;
    if (oa) SetDlgItemTextW(h, IDC_EDIT1013, AddrFmt(a, nb).c_str());
    if (ob) SetDlgItemTextW(h, IDC_EDIT1014, AddrFmt(b, nb).c_str());
    SetDlgItemTextW(h, IDC_STATIC1029, ValidRangeText(r->doc->Size() ? r->doc->Size() - 1 : 0, nb).c_str());
}
void EnableRangeEdits(HWND h, bool en) {
    for (int id : { IDC_EDIT1013, IDC_EDIT1014, IDC_RAD1016, IDC_RAD1017 }) EnableWindow(GetDlgItem(h, id), en);
}

INT_PTR CALLBACK RangeProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    RangeDlg* r = (RangeDlg*)GetWindowLongPtrW(h, DWLP_USER);
    switch (msg) {
    case WM_INITDIALOG:
        r = (RangeDlg*)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        InitRange(h, r);
        if (GetDlgItem(h, IDC_EDIT1126)) {   // dump save
            SetDlgItemTextW(h, IDC_EDIT1126, r->file.c_str());
            SetRadio(h, IDC_RAD1018, IDC_RAD1019, r->hasSel ? IDC_RAD1019 : IDC_RAD1018);
            EnableRangeEdits(h, r->hasSel);
        }
        CenterWindow(h, g_hFrame);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_RAD1016: case IDC_RAD1017: SwitchBase(h, r); return TRUE;
        case IDC_RAD1018: case IDC_RAD1019: EnableRangeEdits(h, IsChecked(h, IDC_RAD1019)); return TRUE;
        case IDC_BTN1000: {
            std::wstring f = GetDlgText(h, IDC_EDIT1126);
            if (GetSaveFile(h, f, L"ダンプイメージの保存", L"DMP")) SetDlgItemTextW(h, IDC_EDIT1126, f.c_str());
            return TRUE;
        }
        case IDOK:
            if (GetDlgItem(h, IDC_EDIT1126)) {
                r->file = GetDlgText(h, IDC_EDIT1126);
                if (r->file.empty()) { MsgBox(h, L"ファイル名が入力されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
                r->whole = IsChecked(h, IDC_RAD1018);
                if (r->whole) { r->s = 0; r->e = r->doc->Size(); }
                else if (!ReadRange(h, r)) return TRUE;
            } else if (!ReadRange(h, r)) return TRUE;
            EndDialog(h, IDOK);
            return TRUE;
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

void DoSelectRange() {
    HexView* v = RequireView();
    if (!v || v->doc->Size() == 0) { MessageBeep(MB_ICONASTERISK); return; }
    RangeDlg r{ v->doc.get(), v->HasSel() ? v->SelStart() : v->caret, v->HasSel() ? v->SelEnd() : std::min(v->caret + 1, v->doc->Size()), g_set.addressBase, false, false, L"", v->HasSel() };
    if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_SELECTRANGE), g_hFrame, RangeProc, (LPARAM)&r) != IDOK) return;
    v->Select(r.s, r.e);
}

// ===========================================================================
// Fill (選択範囲の初期化)

namespace {
INT_PTR CALLBACK FillProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static std::vector<uint8_t>* out;
    switch (msg) {
    case WM_INITDIALOG: {
        out = (std::vector<uint8_t>*)lp;
        HexView* v = ActiveView();
        SetDlgItemTextW(h, IDC_STATIC1046, Fmt(L"範囲 : %08llX ～ %08llX", (unsigned long long)v->SelStart(), (unsigned long long)(v->SelEnd() - 1)).c_str());
        SetDlgItemTextW(h, IDC_EDIT1007, L"00");
        SendDlgItemMessageW(h, IDC_EDIT1007, EM_SETSEL, 0, -1);
        CenterWindow(h, g_hFrame);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            std::wstring t = GetDlgText(h, IDC_EDIT1007);
            if (t.empty()) { MsgBox(h, L"初期化データが指定されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            if (!ParseHexBytes(t, *out)) { MsgBox(h, L"１６進数で入力してください", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            EndDialog(h, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}
} // namespace

void DoFillDialog() {
    HexView* v = RequireView();
    if (!v || !v->HasSel() || !v->CheckEditable()) return;
    std::vector<uint8_t> pat;
    if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_FILL), g_hFrame, FillProc, (LPARAM)&pat) != IDOK) return;
    size_t s = v->SelStart(), e = v->SelEnd();
    std::vector<uint8_t> buf(e - s);
    for (size_t i = 0; i < buf.size(); i++) buf[i] = pat[i % pat.size()];
    v->doc->Overwrite(s, buf.data(), buf.size());
    v->Select(s, e);
}

// ===========================================================================
// Compare (比較)

namespace {
std::weak_ptr<Document> s_cmpA, s_cmpB;
HWND s_cmpDlg = nullptr;
bool s_cmpShowB = false;

HexView* FirstView(Document* d) {
    auto vs = ViewsOf(d);
    return vs.empty() ? nullptr : vs[0];
}

void CompareJump(HWND h) {
    auto a = s_cmpA.lock(), b = s_cmpB.lock();
    if (!a || !b) return;
    HWND list = GetDlgItem(h, IDC_LIST1058);
    int i = ListView_GetNextItem(list, -1, LVNI_SELECTED);
    if (i < 0 || i >= (int)a->diffs.size()) return;
    auto r = a->diffs[i];
    HexView* va = FirstView(a.get());
    HexView* vb = FirstView(b.get());
    if (va) va->Select(r.first, std::min(r.second, a->Size()));
    if (vb) vb->Select(r.first, std::min(r.second, b->Size()));
    ActivateView(s_cmpShowB ? vb : va);
}

INT_PTR CALLBACK CompareResultProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        HWND list = GetDlgItem(h, IDC_LIST1058);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        const wchar_t* cols[] = { L"相違箇所", L"相違終了箇所", L"相違サイズ" };
        for (int i = 0; i < 3; i++) {
            LVCOLUMNW c{}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = (LPWSTR)cols[i]; c.cx = Dpi(88);
            ListView_InsertColumn(list, i, &c);
        }
        auto a = s_cmpA.lock();
        ListView_SetItemCountEx(list, a ? (int)a->diffs.size() : 0, 0);
        SetCheck(h, IDC_CHK1011, true);
        SetCheck(h, IDC_CHK1015, false);
        if (a && !a->diffs.empty()) ListView_SetItemState(list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        RECT r; GetWindowRect(g_hFrame, &r);
        RECT me; GetWindowRect(h, &me);
        SetWindowPos(h, nullptr, r.right - (me.right - me.left) - Dpi(30), r.top + Dpi(90), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        return TRUE;
    }
    case WM_SIZE: {
        int w = LOWORD(lp), hh = HIWORD(lp);
        RECT br; GetWindowRect(GetDlgItem(h, IDOK), &br);
        int bw = br.right - br.left;
        HWND list = GetDlgItem(h, IDC_LIST1058);
        RECT lr; GetWindowRect(list, &lr); MapWindowPoints(nullptr, h, (POINT*)&lr, 2);
        MoveWindow(list, lr.left, lr.top, std::max<int>(50, w - bw - lr.left - Dpi(16)), std::max<int>(50, hh - lr.top - Dpi(8)), TRUE);
        for (int id : { IDC_BTN1000, IDOK, IDCANCEL }) {
            HWND b = GetDlgItem(h, id);
            RECT r; GetWindowRect(b, &r); MapWindowPoints(nullptr, h, (POINT*)&r, 2);
            MoveWindow(b, w - bw - Dpi(8), r.top, bw, r.bottom - r.top, TRUE);
        }
        return TRUE;
    }
    case WM_NOTIFY: {
        auto nm = (NMHDR*)lp;
        if (nm->idFrom == IDC_LIST1058 && nm->code == LVN_GETDISPINFOW) {
            auto di = (NMLVDISPINFOW*)lp;
            auto a = s_cmpA.lock();
            if (a && di->item.iItem < (int)a->diffs.size() && (di->item.mask & LVIF_TEXT)) {
                auto r = a->diffs[di->item.iItem];
                std::wstring s = di->item.iSubItem == 0 ? Fmt(L"%08llX", (unsigned long long)r.first)
                               : di->item.iSubItem == 1 ? Fmt(L"%08llX", (unsigned long long)(r.second - 1))
                               : Fmt(L"%08llX", (unsigned long long)(r.second - r.first));
                wcsncpy_s(di->item.pszText, di->item.cchTextMax, s.c_str(), _TRUNCATE);
            }
            return TRUE;
        }
        if (nm->idFrom == IDC_LIST1058 && nm->code == NM_DBLCLK) { CompareJump(h); return TRUE; }
        break;
    }
    case WM_COMMAND: {
        auto a = s_cmpA.lock(), b = s_cmpB.lock();
        switch (LOWORD(wp)) {
        case IDOK: CompareJump(h); return TRUE;
        case IDC_BTN1000:
            s_cmpShowB = !s_cmpShowB;
            if (a && b) ActivateView(FirstView(s_cmpShowB ? b.get() : a.get()));
            return TRUE;
        case IDC_CHK1011:
            if (a) { a->showDiff = IsChecked(h, IDC_CHK1011); InvalidateDocViews(a.get()); }
            if (b) { b->showDiff = IsChecked(h, IDC_CHK1011); InvalidateDocViews(b.get()); }
            return TRUE;
        case IDC_CHK1015: {
            bool on = IsChecked(h, IDC_CHK1015);
            for (HexView* v : g_views) v->sync = false;
            if (a && b && on) {
                HexView* va = FirstView(a.get()); HexView* vb = FirstView(b.get());
                if (va && vb) { va->sync = vb->sync = true; vb->SetTop((int64_t)va->topLine, false); }
            }
            return TRUE;
        }
        case IDCANCEL:
            DestroyWindow(h);
            return TRUE;
        }
        break;
    }
    case WM_DESTROY:
        UnregisterModeless(h);
        s_cmpDlg = nullptr;
        if (auto a = s_cmpA.lock()) { a->showDiff = false; InvalidateDocViews(a.get()); }
        if (auto b = s_cmpB.lock()) { b->showDiff = false; InvalidateDocViews(b.get()); }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK CompareSelectProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static std::vector<Document*>* cands;
    switch (msg) {
    case WM_INITDIALOG:
        cands = (std::vector<Document*>*)lp;
        for (Document* d : *cands) SendDlgItemMessageW(h, IDC_LIST1021, LB_ADDSTRING, 0, (LPARAM)d->DisplayName(true).c_str());
        SendDlgItemMessageW(h, IDC_LIST1021, LB_SETCURSEL, 0, 0);
        CenterWindow(h, g_hFrame);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || (LOWORD(wp) == IDC_LIST1021 && HIWORD(wp) == LBN_DBLCLK)) {
            int i = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
            if (i < 0) { MsgBox(h, L"有効な項目が選択されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            EndDialog(h, 100 + i);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}
} // namespace

void RunCompare(std::shared_ptr<Document> a, std::shared_ptr<Document> b) {
    if (a->Size() == 0 || b->Size() == 0) { MsgBox(g_hFrame, L"空のドキュメントが指定されています", MB_OK | MB_ICONEXCLAMATION); return; }
    if (a->Size() != b->Size()) MsgBox(g_hFrame, L"ドキュメントのサイズが異なります\n小さい方のサイズ分を比較します");
    size_t n = std::min(a->Size(), b->Size());
    std::vector<std::pair<size_t, size_t>> diffs;
    const uint8_t* pa = a->data.data();
    const uint8_t* pb = b->data.data();
    size_t i = 0;
    while (i < n) {
        if (pa[i] == pb[i]) { i++; continue; }
        size_t s = i;
        while (i < n && pa[i] != pb[i]) i++;
        diffs.emplace_back(s, i);
    }
    if (diffs.empty()) { MsgBox(g_hFrame, L"違いはありません"); return; }
    if (s_cmpDlg) DestroyWindow(s_cmpDlg);
    a->diffs = diffs; b->diffs = diffs;
    a->showDiff = b->showDiff = true;
    s_cmpA = a; s_cmpB = b; s_cmpShowB = false;
    InvalidateDocViews(a.get()); InvalidateDocViews(b.get());
    s_cmpDlg = CreateDialogParamW(g_hInst, MAKEINTRESOURCEW(IDD_COMPARE_RESULT), g_hFrame, CompareResultProc, 0);
    RegisterModeless(s_cmpDlg);
    ShowWindow(s_cmpDlg, SW_SHOW);
}

void DoCompareDialog() {
    HexView* v = RequireView();
    if (!v) return;
    std::vector<Document*> cands;
    std::vector<std::shared_ptr<Document>> sp;
    for (auto& d : g_docs) if (d.get() != v->doc.get()) { cands.push_back(d.get()); sp.push_back(d); }
    if (cands.empty()) { MsgBox(g_hFrame, L"比較対象となる他のドキュメントが開かれていません", MB_OK | MB_ICONEXCLAMATION); return; }
    INT_PTR r = DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_COMPARE), g_hFrame, CompareSelectProc, (LPARAM)&cands);
    if (r < 100) return;
    RunCompare(v->doc, sp[r - 100]);
}

// ===========================================================================
// Marks

namespace {
struct MarkEdit { size_t addr; int kind; size_t max; int base; };

INT_PTR CALLBACK MarkAddrProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    MarkEdit* m = (MarkEdit*)GetWindowLongPtrW(h, DWLP_USER);
    switch (msg) {
    case WM_INITDIALOG:
        m = (MarkEdit*)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        SetDlgItemTextW(h, IDC_STATIC1029, ValidRangeText(m->max, m->base).c_str());
        SetDlgItemTextW(h, IDC_EDIT1007, AddrFmt(m->addr, m->base).c_str());
        for (int i = 1; i <= 3; i++) SendDlgItemMessageW(h, IDC_COMBO1026, CB_ADDSTRING, 0, (LPARAM)Fmt(L"マーク%d", i).c_str());
        SendDlgItemMessageW(h, IDC_COMBO1026, CB_SETCURSEL, m->kind - 1, 0);
        SetRadio(h, IDC_RAD1016, IDC_RAD1017, m->base == 16 ? IDC_RAD1017 : IDC_RAD1016);
        CenterWindow(h, g_hFrame);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_RAD1016: case IDC_RAD1017: {
            int nb = IsChecked(h, IDC_RAD1017) ? 16 : 10;
            uint64_t v;
            if (nb != m->base && ParseNumber(GetDlgText(h, IDC_EDIT1007), m->base, v)) SetDlgItemTextW(h, IDC_EDIT1007, AddrFmt(v, nb).c_str());
            m->base = nb;
            SetDlgItemTextW(h, IDC_STATIC1029, ValidRangeText(m->max, m->base).c_str());
            return TRUE;
        }
        case IDOK: {
            uint64_t v;
            if (!ParseNumber(GetDlgText(h, IDC_EDIT1007), m->base, v) || v > m->max) { MsgBox(h, L"指定アドレスは無効です", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            m->addr = (size_t)v;
            m->kind = (int)SendDlgItemMessageW(h, IDC_COMBO1026, CB_GETCURSEL, 0, 0) + 1;
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK MarkListProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    HexView* v = ActiveView();
    auto fill = [&]() {
        HWND lb = GetDlgItem(h, IDC_LIST1021);
        SendMessageW(lb, LB_RESETCONTENT, 0, 0);
        if (!v) return;
        for (auto& m : v->doc->marks) {
            std::wstring s = Fmt(L"%s\tマーク%d", (g_set.addressBase == 16 ? Fmt(L"%08llX", (unsigned long long)m.first) : Fmt(L"%llu", (unsigned long long)m.first)).c_str(), m.second);
            LRESULT i = SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)s.c_str());
            SendMessageW(lb, LB_SETITEMDATA, i, (LPARAM)m.first);
        }
        SendMessageW(lb, LB_SETCURSEL, 0, 0);
    };
    auto selAddr = [&](size_t& a) {
        HWND lb = GetDlgItem(h, IDC_LIST1021);
        LRESULT i = SendMessageW(lb, LB_GETCURSEL, 0, 0);
        if (i < 0) return false;
        a = (size_t)SendMessageW(lb, LB_GETITEMDATA, i, 0);
        return true;
    };
    switch (msg) {
    case WM_INITDIALOG: {
        int tabs = 60;
        SendDlgItemMessageW(h, IDC_LIST1021, LB_SETTABSTOPS, 1, (LPARAM)&tabs);
        fill();
        CenterWindow(h, g_hFrame);
        return TRUE;
    }
    case WM_COMMAND: {
        size_t a;
        switch (LOWORD(wp)) {
        case IDC_LIST1021:
            if (HIWORD(wp) != LBN_DBLCLK) break;
            [[fallthrough]];
        case IDOK:
            if (v && selAddr(a)) { v->ClearSel(); v->SetCaret(a); EndDialog(h, IDOK); }
            return TRUE;
        case IDC_BTN1002:
            if (v && selAddr(a)) {
                MarkEdit m{ a, v->doc->marks[a], v->doc->Size(), g_set.addressBase };
                if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_MARK_ADDRESS), h, MarkAddrProc, (LPARAM)&m) == IDOK) {
                    v->doc->marks.erase(a);
                    v->doc->marks[m.addr] = m.kind;
                    fill();
                    InvalidateDocViews(v->doc.get());
                }
            }
            return TRUE;
        case IDC_BTN1000:
            if (v && selAddr(a)) { v->doc->marks.erase(a); fill(); InvalidateDocViews(v->doc.get()); }
            return TRUE;
        case IDC_BTN1001:
            if (v) { v->doc->marks.clear(); fill(); InvalidateDocViews(v->doc.get()); }
            return TRUE;
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    }
    return FALSE;
}
} // namespace

void DoMarkList() {
    if (!RequireView()) return;
    DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_MARKLIST), g_hFrame, MarkListProc, 0);
}

// ===========================================================================
// Window list / sync scroll

namespace {
std::wstring ViewTitle(HexView* v) {
    wchar_t t[1024]; GetWindowTextW(v->hwnd, t, 1024); return t;
}

INT_PTR CALLBACK WindowListProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG: {
        HexView* a = ActiveView();
        for (HexView* v : g_views) {
            LRESULT i = SendDlgItemMessageW(h, IDC_LIST1021, LB_ADDSTRING, 0, (LPARAM)ViewTitle(v).c_str());
            SendDlgItemMessageW(h, IDC_LIST1021, LB_SETITEMDATA, i, (LPARAM)v->hwnd);
            if (v == a) SendDlgItemMessageW(h, IDC_LIST1021, LB_SETCURSEL, i, 0);
        }
        SendDlgItemMessageW(h, IDC_LIST1021, LB_SETHORIZONTALEXTENT, Dpi(800), 0);
        CenterWindow(h, g_hFrame);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_LIST1021:
            if (HIWORD(wp) != LBN_DBLCLK) break;
            [[fallthrough]];
        case IDOK: {
            LRESULT i = SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
            if (i >= 0) ActivateView(ViewFromHwnd((HWND)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETITEMDATA, i, 0)));
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDC_BTN1000: {
            std::wstring p;
            if (GetOpenFile(h, p)) { OpenFile(p); EndDialog(h, IDOK); }
            return TRUE;
        }
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK SyncProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    auto move = [&](int from, int to, bool all) {
        HWND a = GetDlgItem(h, from), b = GetDlgItem(h, to);
        for (;;) {
            LRESULT i = all ? (SendMessageW(a, LB_GETCOUNT, 0, 0) ? 0 : -1) : SendMessageW(a, LB_GETCURSEL, 0, 0);
            if (i < 0) break;
            wchar_t t[1024]; SendMessageW(a, LB_GETTEXT, i, (LPARAM)t);
            LPARAM data = SendMessageW(a, LB_GETITEMDATA, i, 0);
            SendMessageW(a, LB_DELETESTRING, i, 0);
            LRESULT j = SendMessageW(b, LB_ADDSTRING, 0, (LPARAM)t);
            SendMessageW(b, LB_SETITEMDATA, j, data);
            if (!all) break;
        }
    };
    switch (msg) {
    case WM_INITDIALOG:
        for (HexView* v : g_views) {
            int list = v->sync ? IDC_LIST1024 : IDC_LIST1021;
            LRESULT i = SendDlgItemMessageW(h, list, LB_ADDSTRING, 0, (LPARAM)ViewTitle(v).c_str());
            SendDlgItemMessageW(h, list, LB_SETITEMDATA, i, (LPARAM)v->hwnd);
        }
        CenterWindow(h, g_hFrame);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case 1071: move(IDC_LIST1021, IDC_LIST1024, false); return TRUE;
        case IDC_BTN1115: move(IDC_LIST1024, IDC_LIST1021, false); return TRUE;
        case IDC_BTN1116: move(IDC_LIST1024, IDC_LIST1021, true); return TRUE;
        case IDOK: {
            for (HexView* v : g_views) v->sync = false;
            HWND lb = GetDlgItem(h, IDC_LIST1024);
            for (int i = 0, n = (int)SendMessageW(lb, LB_GETCOUNT, 0, 0); i < n; i++)
                if (HexView* v = ViewFromHwnd((HWND)SendMessageW(lb, LB_GETITEMDATA, i, 0))) v->sync = true;
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

void DoWindowList() { DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_WINDOWLIST), g_hFrame, WindowListProc, 0); }
void DoSyncScroll() {
    if (g_views.size() < 2) { MessageBeep(MB_ICONASTERISK); return; }
    DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_SYNCSCROLL), g_hFrame, SyncProc, 0);
}

// ===========================================================================
// Dump image / save selection / print

static std::vector<std::wstring> DumpLines(Document* d, size_t s, size_t e) {
    std::vector<std::wstring> out;
    bool hex = g_set.addressBase == 16;
    out.push_back(hex ? L" ADDRESS   00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F   0123456789ABCDEF"
                      : L" ADDRESS   00 01 02 03 04 05 06 07 08 09 10 11 12 13 14 15   0123456789012345");
    const uint8_t* data = d->data.data();
    for (size_t line = s & ~(size_t)15; line < e; line += 16) {
        std::wstring l = hex ? Fmt(L" %08llX  ", (unsigned long long)line) : Fmt(L" %08llu  ", (unsigned long long)line);
        for (int i = 0; i < 16; i++) {
            size_t p = line + i;
            if (p >= s && p < e) l += Fmt(L"%02X ", data[p]); else l += L"   ";
        }
        l += L"  ";
        int i = 0;
        while (i < 16) {
            size_t p = line + i;
            if (p < s || p >= e) { l += L' '; i++; continue; }
            wchar_t c; bool wide;
            size_t avail = std::min<size_t>(e - p, 16 - i);
            int len = DecodeChar(data + p, avail, d->charset, d->byteOrder, true, c, wide);
            if (!c) { l += L'.'; i++; continue; }
            l += c;
            // keep column alignment: a wide (full-width) glyph occupies two columns
            int cols = IsWideChar(c) ? 2 : 1;
            for (int k = cols; k < len; k++) l += L' ';
            i += len;
        }
        out.push_back(l);
    }
    return out;
}

static bool WriteCp932File(const std::wstring& path, const std::vector<std::wstring>& lines) {
    std::string all;
    for (auto& l : lines) {
        int n = WideCharToMultiByte(932, 0, l.c_str(), (int)l.size(), nullptr, 0, nullptr, nullptr);
        std::string mb(n, 0);
        WideCharToMultiByte(932, 0, l.c_str(), (int)l.size(), &mb[0], n, nullptr, nullptr);
        all += mb + "\r\n";
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr;
    bool ok = WriteFile(h, all.data(), (DWORD)all.size(), &wr, nullptr) && wr == all.size();
    CloseHandle(h);
    return ok;
}

void DoDumpSave() {
    HexView* v = RequireView();
    if (!v) return;
    Document* d = v->doc.get();
    if (d->Size() == 0) { MsgBox(g_hFrame, L"空のドキュメントです", MB_OK | MB_ICONEXCLAMATION); return; }
    std::wstring file = d->path.empty() ? d->untitledName + L".DMP" : d->path;
    if (!d->path.empty()) {
        size_t dot = file.find_last_of(L'.'), sl = file.find_last_of(L"\\/");
        if (dot != std::wstring::npos && (sl == std::wstring::npos || dot > sl)) file = file.substr(0, dot);
        file += L".DMP";
    }
    RangeDlg r{ d, v->HasSel() ? v->SelStart() : 0, v->HasSel() ? v->SelEnd() : d->Size(), g_set.addressBase, false, true, file, v->HasSel() };
    if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_DUMPSAVE), g_hFrame, RangeProc, (LPARAM)&r) != IDOK) return;
    if (!WriteCp932File(r.file, DumpLines(d, r.s, r.e)))
        MsgBox(g_hFrame, Fmt(L"\"%s\"の保存に失敗しました\n他のプロセスで使用中の可能性があります", r.file.c_str()), MB_OK | MB_ICONEXCLAMATION);
}

void DoSaveSelection() {
    HexView* v = RequireView();
    if (!v || !v->HasSel()) return;
    std::wstring f;
    if (!GetSaveFile(g_hFrame, f, L"選択範囲をファイルに保存")) return;
    HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { MsgBox(g_hFrame, Fmt(L"\"%s\"の保存に失敗しました\n他のプロセスで使用中の可能性があります", f.c_str()), MB_OK | MB_ICONEXCLAMATION); return; }
    DWORD wr;
    WriteFile(h, v->doc->data.data() + v->SelStart(), (DWORD)(v->SelEnd() - v->SelStart()), &wr, nullptr);
    CloseHandle(h);
}

// ===========================================================================
// Settings property sheet (環境設定)

namespace {
Settings s_tmp;
int s_colorKind = 0;
const wchar_t* kColorKindNames[CK_COUNT] = { L"ヘッダ", L"アドレス", L"データ", L"マーク１", L"マーク２", L"マーク３", L"比較結果", L"構造体編集", L"強調データ" };

bool ApplyNotify(LPARAM lp) { return ((NMHDR*)lp)->code == PSN_APPLY; }

INT_PTR CALLBACK PageDisplay(HWND h, UINT msg, WPARAM, LPARAM lp) {
    static const int csIds[] = { 1900, 1901, 1902, 1903, 1904, 1906, 1907 };
    if (msg == WM_INITDIALOG) {
        SendDlgItemMessageW(h, IDC_SPIN1009, UDM_SETRANGE32, 1, 256);
        SetDlgItemInt(h, IDC_EDIT1007, s_tmp.lineSize, FALSE);
        SetCheck(h, IDC_CHK1011, s_tmp.scrollAddress);
        SetCheck(h, IDC_CHK1015, s_tmp.disableOpen);
        SetCheck(h, IDC_CHK1020, s_tmp.insertOpen);
        SetCheck(h, IDC_CHK1025, s_tmp.charOpen);
        SetRadio(h, 1900, 1907, csIds[s_tmp.charset]);
        SetRadio(h, 1910, 1911, s_tmp.addressBase == 16 ? 1911 : 1910);
        SetRadio(h, 1920, 1921, s_tmp.byteOrder == BO_BIG ? 1921 : 1920);
        return TRUE;
    }
    if (msg == WM_NOTIFY && ApplyNotify(lp)) {
        BOOL ok;
        int ls = (int)GetDlgItemInt(h, IDC_EDIT1007, &ok, FALSE);
        if (!ok || ls < 1 || ls > 256) {
            MsgBox(h, Fmt(L"%dから%dまでの整数を指定してください", 1, 256), MB_OK | MB_ICONEXCLAMATION);
            SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_INVALID);
            return TRUE;
        }
        s_tmp.lineSize = ls;
        s_tmp.scrollAddress = IsChecked(h, IDC_CHK1011);
        s_tmp.disableOpen = IsChecked(h, IDC_CHK1015);
        s_tmp.insertOpen = IsChecked(h, IDC_CHK1020);
        s_tmp.charOpen = IsChecked(h, IDC_CHK1025);
        for (int i = 0; i < CS_COUNT; i++) if (IsChecked(h, csIds[i])) s_tmp.charset = i;
        s_tmp.addressBase = IsChecked(h, 1911) ? 16 : 10;
        s_tmp.byteOrder = IsChecked(h, 1921) ? BO_BIG : BO_LITTLE;
        SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK PageEdit1(HWND h, UINT msg, WPARAM, LPARAM lp) {
    auto timeoutText = [&]() {
        int n = (int)SendDlgItemMessageW(h, IDC_SLIDER1067, TBM_GETPOS, 0, 0);
        SetDlgItemTextW(h, IDC_STATIC1068, Fmt(L"%d.%d秒", n / 2, (n % 2) * 5).c_str());
    };
    if (msg == WM_HSCROLL && (HWND)lp == GetDlgItem(h, IDC_SLIDER1067)) { timeoutText(); return TRUE; }
    if (msg == WM_INITDIALOG) {
        SendDlgItemMessageW(h, IDC_SLIDER1067, TBM_SETRANGE, TRUE, MAKELPARAM(0, 10));
        SendDlgItemMessageW(h, IDC_SLIDER1067, TBM_SETPOS, TRUE, s_tmp.twoStrokeTimeout);
        timeoutText();
        SendDlgItemMessageW(h, IDC_SPIN1009, UDM_SETRANGE32, 1, 100);
        SetDlgItemInt(h, IDC_EDIT1007, s_tmp.scrollLines, FALSE);
        SetCheck(h, IDC_CHK1011, s_tmp.overwritePaste);
        SetCheck(h, IDC_CHK1015, s_tmp.searchFailMessage);
        SetCheck(h, IDC_CHK1020, s_tmp.enableEscMenu);
        SetCheck(h, IDC_CHK1025, s_tmp.escCancelSelect);
        SetCheck(h, IDC_CHK1066, s_tmp.clearSelect);
        SetCheck(h, IDC_CHK1069, s_tmp.clearUndo);
        SetCheck(h, IDC_CHK1070, s_tmp.showSubCaret);
        SetCheck(h, IDC_CHK1088, s_tmp.selectBoth);
        SetCheck(h, IDC_CHK1102, s_tmp.realTimeImage);
        return TRUE;
    }
    if (msg == WM_NOTIFY && ApplyNotify(lp)) {
        BOOL ok;
        int n = (int)GetDlgItemInt(h, IDC_EDIT1007, &ok, FALSE);
        if (!ok || n < 1 || n > 100) {
            MsgBox(h, Fmt(L"%dから%dまでの整数を指定してください", 1, 100), MB_OK | MB_ICONEXCLAMATION);
            SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_INVALID);
            return TRUE;
        }
        s_tmp.scrollLines = n;
        s_tmp.overwritePaste = IsChecked(h, IDC_CHK1011);
        s_tmp.searchFailMessage = IsChecked(h, IDC_CHK1015);
        s_tmp.enableEscMenu = IsChecked(h, IDC_CHK1020);
        s_tmp.escCancelSelect = IsChecked(h, IDC_CHK1025);
        s_tmp.clearSelect = IsChecked(h, IDC_CHK1066);
        s_tmp.clearUndo = IsChecked(h, IDC_CHK1069);
        s_tmp.showSubCaret = IsChecked(h, IDC_CHK1070);
        s_tmp.selectBoth = IsChecked(h, IDC_CHK1088);
        s_tmp.realTimeImage = IsChecked(h, IDC_CHK1102);
        s_tmp.twoStrokeTimeout = (int)SendDlgItemMessageW(h, IDC_SLIDER1067, TBM_GETPOS, 0, 0);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK PageEdit2(HWND h, UINT msg, WPARAM, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SendDlgItemMessageW(h, IDC_SPIN1009, UDM_SETRANGE32, 0, 16);
        SetDlgItemInt(h, IDC_EDIT1007, s_tmp.mruNum, FALSE);
        SetCheck(h, IDC_CHK1011, s_tmp.restoreCaret);
        SetCheck(h, IDC_CHK1015, s_tmp.autoSetSEAddress);
        SetCheck(h, IDC_CHK1020, s_tmp.alwaysEditNew);
        SetCheck(h, IDC_CHK1066, s_tmp.autoInsert);
        SetCheck(h, IDC_CHK1025, s_tmp.dynamicMark);
        return TRUE;
    }
    if (msg == WM_NOTIFY && ApplyNotify(lp)) {
        BOOL ok;
        int n = (int)GetDlgItemInt(h, IDC_EDIT1007, &ok, FALSE);
        if (!ok || n < 0 || n > 16) {
            MsgBox(h, Fmt(L"%dから%dまでの整数を指定してください", 0, 16), MB_OK | MB_ICONEXCLAMATION);
            SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_INVALID);
            return TRUE;
        }
        s_tmp.mruNum = n;
        s_tmp.restoreCaret = IsChecked(h, IDC_CHK1011);
        s_tmp.autoSetSEAddress = IsChecked(h, IDC_CHK1015);
        s_tmp.alwaysEditNew = IsChecked(h, IDC_CHK1020);
        s_tmp.autoInsert = IsChecked(h, IDC_CHK1066);
        s_tmp.dynamicMark = IsChecked(h, IDC_CHK1025);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK PageFile(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto enable = [&]() {
        bool b = IsChecked(h, IDC_CHK1030);
        for (int id : { IDC_EDIT1032, IDC_SPIN1034, IDC_CHK1035 }) EnableWindow(GetDlgItem(h, id), b);
        bool f = b && IsChecked(h, IDC_CHK1035);
        EnableWindow(GetDlgItem(h, IDC_EDIT1036), f);
        EnableWindow(GetDlgItem(h, IDC_BTN1092), f);
        bool d = IsChecked(h, IDC_CHK1091);
        EnableWindow(GetDlgItem(h, IDC_EDIT1037), d);
        EnableWindow(GetDlgItem(h, IDC_BTN1093), d);
    };
    if (msg == WM_INITDIALOG) {
        SendDlgItemMessageW(h, IDC_SPIN1034, UDM_SETRANGE32, 1, 9);
        SetCheck(h, IDC_CHK1030, s_tmp.backup);
        SetDlgItemInt(h, IDC_EDIT1032, s_tmp.backupGen, FALSE);
        SetCheck(h, IDC_CHK1035, s_tmp.useBackupFolder);
        SetDlgItemTextW(h, IDC_EDIT1036, s_tmp.backupFolder.c_str());
        SetRadio(h, IDC_RAD1016, IDC_RAD1018, IDC_RAD1016 + s_tmp.exclusive);
        SetCheck(h, IDC_CHK1113, s_tmp.openLinkFile);
        SetCheck(h, IDC_CHK_OPENRUNNING, s_tmp.openInRunning);
        SetCheck(h, IDC_CHK1091, s_tmp.useHomeFolder);
        SetDlgItemTextW(h, IDC_EDIT1037, s_tmp.homeFolder.c_str());
        enable();
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        switch (LOWORD(wp)) {
        case IDC_CHK1030: case IDC_CHK1035: case IDC_CHK1091: enable(); break;
        case IDC_BTN1092: { std::wstring f = GetDlgText(h, IDC_EDIT1036); if (BrowseFolder(h, L"バックアップフォルダ", f)) SetDlgItemTextW(h, IDC_EDIT1036, f.c_str()); break; }
        case IDC_BTN1093: { std::wstring f = GetDlgText(h, IDC_EDIT1037); if (BrowseFolder(h, L"デフォルトフォルダ", f)) SetDlgItemTextW(h, IDC_EDIT1037, f.c_str()); break; }
        }
        return FALSE;
    }
    if (msg == WM_NOTIFY && ApplyNotify(lp)) {
        auto fail = [&](const std::wstring& m) { MsgBox(h, m, MB_OK | MB_ICONEXCLAMATION); SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_INVALID); return TRUE; };
        bool backup = IsChecked(h, IDC_CHK1030);
        BOOL ok;
        int gen = (int)GetDlgItemInt(h, IDC_EDIT1032, &ok, FALSE);
        if (backup && (!ok || gen < 1 || gen > 9)) return fail(Fmt(L"バックアップの世代数は1～%dまでです", 9));
        bool useFolder = IsChecked(h, IDC_CHK1035);
        std::wstring folder = GetDlgText(h, IDC_EDIT1036);
        if (backup && useFolder) {
            if (folder.empty()) return fail(L"フォルダが指定されていません");
            if (PathIsRelativeW(folder.c_str())) return fail(L"フォルダの指定が不正です\n\"C:\\BACKUP\"の様にフルパスでフォルダを指定してください");
            if (!PathIsDirectoryW(folder.c_str())) return fail(Fmt(L"\"%s\"というフォルダは存在しません", folder.c_str()));
        }
        bool home = IsChecked(h, IDC_CHK1091);
        std::wstring hf = GetDlgText(h, IDC_EDIT1037);
        if (home && !hf.empty() && !PathIsDirectoryW(hf.c_str())) return fail(Fmt(L"\"%s\"というフォルダは存在しません", hf.c_str()));
        s_tmp.backup = backup;
        if (ok && gen >= 1 && gen <= 9) s_tmp.backupGen = gen;
        s_tmp.useBackupFolder = useFolder;
        s_tmp.backupFolder = folder;
        s_tmp.exclusive = IsChecked(h, IDC_RAD1018) ? 2 : IsChecked(h, IDC_RAD1017) ? 1 : 0;
        s_tmp.openLinkFile = IsChecked(h, IDC_CHK1113);
        s_tmp.openInRunning = IsChecked(h, IDC_CHK_OPENRUNNING);
        s_tmp.useHomeFolder = home;
        s_tmp.homeFolder = hf;
        SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR);
        return TRUE;
    }
    return FALSE;
}

INT_PTR CALLBACK HiliteCodeProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static int* code;
    if (msg == WM_INITDIALOG) {
        code = (int*)lp;
        SendDlgItemMessageW(h, IDC_EDIT1007, EM_LIMITTEXT, 2, 0);
        if (*code >= 0) SetDlgItemTextW(h, IDC_EDIT1007, Fmt(L"%02X", *code).c_str());
        CenterWindow(h, GetParent(h));
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDOK) {
            uint64_t v;
            if (!ParseNumber(GetDlgText(h, IDC_EDIT1007), 16, v) || v > 255) { MsgBox(h, L"１６進数で入力してください", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            *code = (int)v;
            EndDialog(h, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

void FillHiliteList(HWND h) {
    HWND lb = GetDlgItem(h, IDC_LIST1021);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    std::sort(s_tmp.hiliteCodes.begin(), s_tmp.hiliteCodes.end());
    for (uint8_t c : s_tmp.hiliteCodes) SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)Fmt(L"%02X", c).c_str());
}

void DrawPreview(const DRAWITEMSTRUCT* di) {
    HDC dc = di->hDC;
    RECT rc = di->rcItem;
    HFONT f = CreateFontIndirectW(&s_tmp.font);
    HGDIOBJ old = SelectObject(dc, f);
    TEXTMETRICW tm; GetTextMetricsW(dc, &tm);
    SIZE cs; GetTextExtentPoint32W(dc, L"0", 1, &cs);
    int ch = tm.tmHeight, cw = cs.cx;
    auto fill = [&](RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(dc, &r, b); DeleteObject(b); };
    fill(rc, s_tmp.colors[CK_DATA].back);
    auto text = [&](int x, int y, const std::wstring& s, ColorPair c) {
        SetTextColor(dc, c.text); SetBkColor(dc, c.back);
        RECT r{ rc.left + x * cw, rc.top + y * ch, rc.left + (x + (int)s.size()) * cw, rc.top + (y + 1) * ch };
        ExtTextOutW(dc, r.left, r.top, ETO_OPAQUE | ETO_CLIPPED, &r, s.c_str(), (int)s.size(), nullptr);
    };
    text(0, 0, L" ADDRESS   00 01 02 03 04 05 06 07  01234567", s_tmp.colors[CK_HEADER]);
    const char* sample = "StirForge";
    for (int row = 0; row < 3; row++) {
        text(0, row + 1, Fmt(L" %08X ", row * 8), s_tmp.colors[CK_ADDRESS]);
        for (int i = 0; i < 8; i++) {
            uint8_t b = (uint8_t)(row == 0 ? sample[i] : row * 8 + i);
            int k = CK_DATA;
            if (row == 1 && i == 1) k = CK_MARK1;
            if (row == 1 && i == 3) k = CK_MARK2;
            if (row == 1 && i == 5) k = CK_MARK3;
            if (row == 2 && i >= 2 && i < 4) k = CK_COMPARE;
            if (row == 2 && i >= 5) k = CK_STRUCT;
            ColorPair c = s_tmp.colors[k];
            if (k == CK_DATA && std::find(s_tmp.hiliteCodes.begin(), s_tmp.hiliteCodes.end(), b) != s_tmp.hiliteCodes.end()) c.text = s_tmp.colors[CK_HILITE].text;
            text(11 + i * 3, row + 1, Fmt(L"%02X", b), c);
            wchar_t chs = (b >= 0x20 && b < 0x7F) ? (wchar_t)b : L'.';
            text(36 + i, row + 1, std::wstring(1, chs), c);
        }
    }
    SelectObject(dc, old);
    DeleteObject(f);
}

INT_PTR CALLBACK PageColor(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG:
        for (int i = 0; i < CK_COUNT; i++) SendDlgItemMessageW(h, IDC_COMBO1026, CB_ADDSTRING, 0, (LPARAM)kColorKindNames[i]);
        SendDlgItemMessageW(h, IDC_COMBO1026, CB_SETCURSEL, s_colorKind, 0);
        SetCheck(h, IDC_CHK1011, s_tmp.reflectBitImage);
        SetCheck(h, IDC_CHK_DARKMODE, s_tmp.darkMode);
        SetCheck(h, IDC_CHK_HWRENDER, s_tmp.hwRender);
        FillHiliteList(h);
        return TRUE;
    case WM_DRAWITEM: {
        auto di = (const DRAWITEMSTRUCT*)lp;
        if (di->CtlID == IDC_COLOR_PREVIEW) { DrawPreview(di); return TRUE; }
        if (di->CtlID == IDC_BTN1000 || di->CtlID == IDC_BTN1001) {
            RECT r = di->rcItem;
            DrawFrameControl(di->hDC, &r, DFC_BUTTON, DFCS_BUTTONPUSH | ((di->itemState & ODS_SELECTED) ? DFCS_PUSHED : 0));
            InflateRect(&r, -4, -4);
            COLORREF c = di->CtlID == IDC_BTN1000 ? s_tmp.colors[s_colorKind].text : s_tmp.colors[s_colorKind].back;
            HBRUSH b = CreateSolidBrush(c); FillRect(di->hDC, &r, b); DeleteObject(b);
            FrameRect(di->hDC, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
            return TRUE;
        }
        break;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        auto redraw = [&]() {
            InvalidateRect(GetDlgItem(h, IDC_BTN1000), nullptr, TRUE);
            InvalidateRect(GetDlgItem(h, IDC_BTN1001), nullptr, TRUE);
            InvalidateRect(GetDlgItem(h, IDC_COLOR_PREVIEW), nullptr, TRUE);
            PropSheet_Changed(GetParent(h), h);
        };
        if (id == IDC_CHK_HWRENDER) {
            s_tmp.hwRender = IsChecked(h, IDC_CHK_HWRENDER);
            PropSheet_Changed(GetParent(h), h);
        } else if (id == IDC_CHK_DARKMODE) {
            // ライト用とダーク用の配色を入れ替える（それぞれの配色は保持される）
            bool on = IsChecked(h, IDC_CHK_DARKMODE);
            if (on != s_tmp.darkMode) {
                s_tmp.darkMode = on;
                for (int i = 0; i < CK_COUNT; i++) std::swap(s_tmp.colors[i], s_tmp.altColors[i]);
                redraw();
            }
        } else if (id == IDC_COMBO1026 && HIWORD(wp) == CBN_SELCHANGE) {
            s_colorKind = (int)SendDlgItemMessageW(h, IDC_COMBO1026, CB_GETCURSEL, 0, 0);
            redraw();
        } else if (id == IDC_BTN1000 || id == IDC_BTN1001) {
            static COLORREF custom[16];
            CHOOSECOLORW cc{ sizeof(cc) };
            cc.hwndOwner = h;
            COLORREF& target = id == IDC_BTN1000 ? s_tmp.colors[s_colorKind].text : s_tmp.colors[s_colorKind].back;
            cc.rgbResult = target;
            cc.lpCustColors = custom;
            cc.Flags = CC_RGBINIT | CC_FULLOPEN;
            if (ChooseColorW(&cc)) { target = cc.rgbResult; redraw(); }
        } else if (id == 1010) {
            CHOOSEFONTW cf{ sizeof(cf) };
            LOGFONTW lf = s_tmp.font;
            cf.hwndOwner = h;
            cf.lpLogFont = &lf;
            cf.Flags = CF_SCREENFONTS | CF_FIXEDPITCHONLY | CF_INITTOLOGFONTSTRUCT;
            if (ChooseFontW(&cf)) { s_tmp.font = lf; redraw(); }
        } else if (id == 1006) {
            if (MsgBox(h, s_tmp.darkMode ? L"ダークモードの配色とフォントを初期設定値に戻します" : L"初期設定値に戻します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) { ResetColorsAndFont(s_tmp); redraw(); }
        } else if (id == IDC_BTN1098 || id == IDC_BTN1100) {
            int code = -1;
            int sel = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
            if (id == IDC_BTN1100) { if (sel < 0) return TRUE; code = s_tmp.hiliteCodes[sel]; }
            int orig = code;
            if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_HILITE_CODE), h, HiliteCodeProc, (LPARAM)&code) == IDOK) {
                if (code != orig && std::find(s_tmp.hiliteCodes.begin(), s_tmp.hiliteCodes.end(), (uint8_t)code) != s_tmp.hiliteCodes.end()) {
                    MsgBox(h, L"指定されたコードは既に登録されています", MB_OK | MB_ICONEXCLAMATION);
                    return TRUE;
                }
                if (id == IDC_BTN1100) s_tmp.hiliteCodes[sel] = (uint8_t)code; else s_tmp.hiliteCodes.push_back((uint8_t)code);
                FillHiliteList(h); redraw();
            }
        } else if (id == IDC_BTN1099) {
            int sel = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && MsgBox(h, L"選択された項目を削除します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                s_tmp.hiliteCodes.erase(s_tmp.hiliteCodes.begin() + sel); FillHiliteList(h); redraw();
            }
        } else if (id == IDC_BTN1101) {
            if (!s_tmp.hiliteCodes.empty() && MsgBox(h, L"登録されている項目を全て削除します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                s_tmp.hiliteCodes.clear(); FillHiliteList(h); redraw();
            }
        }
        return TRUE;
    }
    case WM_NOTIFY:
        if (ApplyNotify(lp)) {
            s_tmp.reflectBitImage = IsChecked(h, IDC_CHK1011);
            SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK PageWindow(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    auto enable = [&]() { bool b = IsChecked(h, IDC_RAD1019); for (int id : { IDC_EDIT1078, IDC_EDIT1079, IDC_EDIT1080, IDC_EDIT1083 }) EnableWindow(GetDlgItem(h, id), b); };
    if (msg == WM_INITDIALOG) {
        SetRadio(h, IDC_RAD1016, IDC_RAD1019, IDC_RAD1016 + s_tmp.placementMode);
        RECT r = s_tmp.windowRect;
        if (r.right <= r.left) { RECT fr; GetWindowRect(g_hFrame, &fr); r = fr; }
        SetDlgItemInt(h, IDC_EDIT1078, r.left, TRUE);
        SetDlgItemInt(h, IDC_EDIT1079, r.top, TRUE);
        SetDlgItemInt(h, IDC_EDIT1080, r.right - r.left, FALSE);
        SetDlgItemInt(h, IDC_EDIT1083, r.bottom - r.top, FALSE);
        SetCheck(h, IDC_CHK1011, s_tmp.maximizeDoc);
        SetCheck(h, IDC_CHK1015, s_tmp.fullPath);
        SetCheck(h, IDC_CHK1020, s_tmp.showToolBar);
        SetCheck(h, IDC_CHK1025, s_tmp.showStatusBar);
        SetCheck(h, IDC_CHK1066, s_tmp.structBarTop);
        SetCheck(h, IDC_CHK_BITDOCK, s_tmp.dockBitImage);
        SetRadio(h, IDC_RAD_SESTAT_TOP, IDC_RAD_SESTAT_HIDE, IDC_RAD_SESTAT_TOP + s_tmp.structStatus);
        SetCheck(h, IDC_CHK_ITEMRATIO, s_tmp.keepItemRatio);
        enable();
        return TRUE;
    }
    if (msg == WM_COMMAND) { if (LOWORD(wp) >= IDC_RAD1016 && LOWORD(wp) <= IDC_RAD1019) enable(); return FALSE; }
    if (msg == WM_NOTIFY && ApplyNotify(lp)) {
        int mode = IsChecked(h, IDC_RAD1019) ? 3 : IsChecked(h, IDC_RAD1018) ? 2 : IsChecked(h, IDC_RAD1017) ? 1 : 0;
        if (mode == 3) {
            BOOL o1, o2, o3, o4;
            int x = (int)GetDlgItemInt(h, IDC_EDIT1078, &o1, TRUE), y = (int)GetDlgItemInt(h, IDC_EDIT1079, &o2, TRUE);
            int w = (int)GetDlgItemInt(h, IDC_EDIT1080, &o3, FALSE), hh = (int)GetDlgItemInt(h, IDC_EDIT1083, &o4, FALSE);
            const wchar_t* err = !(o1 && o2) ? L"ウィンドウの座標が不正です" : (!o3 || w < 100) ? L"ウィンドウの幅が不正です" : (!o4 || hh < 100) ? L"ウィンドウの高さが不正です" : nullptr;
            if (err) { MsgBox(h, err, MB_OK | MB_ICONEXCLAMATION); SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_INVALID); return TRUE; }
            s_tmp.windowRect = { x, y, x + w, y + hh };
        }
        s_tmp.placementMode = mode;
        s_tmp.maximizeDoc = IsChecked(h, IDC_CHK1011);
        s_tmp.fullPath = IsChecked(h, IDC_CHK1015);
        s_tmp.showToolBar = IsChecked(h, IDC_CHK1020);
        s_tmp.showStatusBar = IsChecked(h, IDC_CHK1025);
        s_tmp.structBarTop = IsChecked(h, IDC_CHK1066);
        s_tmp.dockBitImage = IsChecked(h, IDC_CHK_BITDOCK);
        s_tmp.structStatus = IsChecked(h, IDC_RAD_SESTAT_TOP) ? 0 : IsChecked(h, IDC_RAD_SESTAT_HIDE) ? 2 : 1;
        s_tmp.keepItemRatio = IsChecked(h, IDC_CHK_ITEMRATIO);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR);
        return TRUE;
    }
    return FALSE;
}

// ---------------------------------------------------------------------------
// キーアサイン / ユーザーメニュー pages

int s_keySel = 0;    // selected key (0..58)
int s_umSel = 0;     // selected user menu (0..14)

void FillCategoryCombo(HWND combo) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (int c = 0; c < FUNC_CATS; c++) SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)LoadStr(4000 + c).c_str());
}

void FillFuncList(HWND lb, int cat, bool skipNone) {
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (int pos = 0; pos < kFuncCount[cat]; pos++) {
        uint16_t code = FuncDisplayCode(cat, pos);
        if (skipNone && code == 0) continue;
        int i = (int)SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)FuncName(code).c_str());
        SendMessageW(lb, LB_SETITEMDATA, i, code);
    }
}

void SelectFuncInList(HWND lb, uint16_t code) {
    int n = (int)SendMessageW(lb, LB_GETCOUNT, 0, 0);
    SendMessageW(lb, LB_SETCURSEL, (WPARAM)-1, 0);
    for (int i = 0; i < n; i++)
        if ((uint16_t)SendMessageW(lb, LB_GETITEMDATA, i, 0) == code) { SendMessageW(lb, LB_SETCURSEL, i, 0); break; }
}

int KeyPageMod(HWND h) { return (IsChecked(h, IDC_CHK1022) ? 2 : 0) | (IsChecked(h, IDC_CHK1023) ? 1 : 0); }

void KeyPageFillKeys(HWND h) {
    HWND lb = GetDlgItem(h, IDC_LIST1021);
    int top = (int)SendMessageW(lb, LB_GETTOPINDEX, 0, 0);
    SendMessageW(lb, WM_SETREDRAW, FALSE, 0);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    int mod = KeyPageMod(h);
    for (int k = 0; k < KEY_COUNT; k++) SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)KeyComboName(mod * 64 + k).c_str());
    SendMessageW(lb, LB_SETCURSEL, s_keySel, 0);
    SendMessageW(lb, LB_SETTOPINDEX, top, 0);
    SendMessageW(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, nullptr, TRUE);
}

void KeyPageShowFunc(HWND h) {
    uint16_t code = s_tmp.keyTable[KeyPageMod(h) * 64 + s_keySel];
    int cat = FuncCat(code);
    SendDlgItemMessageW(h, IDC_COMBO1083, CB_SETCURSEL, cat, 0);
    FillFuncList(GetDlgItem(h, IDC_LIST1086), cat, false);
    SelectFuncInList(GetDlgItem(h, IDC_LIST1086), code);
}

const wchar_t kKdfFilter[] = L"StirForge キー定義ファイル(*.KDF)\0*.kdf\0すべてのファイル(*.*)\0*.*\0";

bool KdfFileDialog(HWND owner, bool save, std::wstring& path) {
    wchar_t buf[MAX_PATH * 2] = {};
    OPENFILENAMEW of{ sizeof(of) };
    of.hwndOwner = owner;
    of.lpstrFilter = kKdfFilter;
    of.lpstrFile = buf;
    of.nMaxFile = _countof(buf);
    of.lpstrDefExt = L"kdf";
    of.lpstrTitle = save ? L"キー定義ファイルの書き出し" : L"キー定義ファイルの読み込み";
    of.Flags = OFN_HIDEREADONLY | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST);
    if (!(save ? GetSaveFileNameW(&of) : GetOpenFileNameW(&of))) return false;
    path = buf;
    return true;
}

bool WriteKdf(HWND owner) {
    std::wstring path;
    if (!KdfFileDialog(owner, true, path)) return false;
    std::vector<uint8_t> data = KdfSerialize(s_tmp.keyTable, s_tmp.userMenus);
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) MsgBox(owner, Fmt(L"\"%s\"の保存に失敗しました\n他のプロセスで使用中の可能性があります", path.c_str()), MB_OK | MB_ICONEXCLAMATION);
    return ok;
}

bool ReadKdf(HWND owner) {
    std::wstring path;
    if (!KdfFileDialog(owner, false, path)) return false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    std::vector<uint8_t> data;
    bool ok = false;
    if (f != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER sz{};
        if (GetFileSizeEx(f, &sz) && sz.QuadPart < (1 << 20)) {
            data.resize((size_t)sz.QuadPart);
            DWORD rd = 0;
            ok = data.empty() || (ReadFile(f, data.data(), (DWORD)data.size(), &rd, nullptr) && rd == data.size());
        }
        CloseHandle(f);
    }
    if (!ok) { MsgBox(owner, Fmt(L"\"%s\"の読み込みに失敗しました", path.c_str()), MB_OK | MB_ICONEXCLAMATION); return false; }
    if (KdfParse(data, s_tmp.keyTable, s_tmp.userMenus) != 0) {
        MsgBox(owner, L"ファイルフォーマットが不正です", MB_OK | MB_ICONEXCLAMATION);
        return false;
    }
    return true;
}

INT_PTR CALLBACK PageKey(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG:
        FillCategoryCombo(GetDlgItem(h, IDC_COMBO1083));
        KeyPageFillKeys(h);
        KeyPageShowFunc(h);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == IDC_LIST1021 && code == LBN_SELCHANGE) {
            int sel = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
            if (sel >= 0) { s_keySel = sel; KeyPageShowFunc(h); }
        } else if ((id == IDC_CHK1022 || id == IDC_CHK1023) && code == BN_CLICKED) {
            KeyPageFillKeys(h);
            KeyPageShowFunc(h);
        } else if (id == IDC_COMBO1083 && code == CBN_SELCHANGE) {
            int cat = (int)SendDlgItemMessageW(h, IDC_COMBO1083, CB_GETCURSEL, 0, 0);
            if (cat >= 0) {
                FillFuncList(GetDlgItem(h, IDC_LIST1086), cat, false);
                SelectFuncInList(GetDlgItem(h, IDC_LIST1086), s_tmp.keyTable[KeyPageMod(h) * 64 + s_keySel]);
            }
        } else if (id == IDC_LIST1086 && code == LBN_SELCHANGE) {
            int sel = (int)SendDlgItemMessageW(h, IDC_LIST1086, LB_GETCURSEL, 0, 0);
            if (sel >= 0) {
                s_tmp.keyTable[KeyPageMod(h) * 64 + s_keySel] = (uint16_t)SendDlgItemMessageW(h, IDC_LIST1086, LB_GETITEMDATA, sel, 0);
                PropSheet_Changed(GetParent(h), h);
            }
        } else if (id == IDC_BTN1000) {
            if (MsgBox(h, L"キーアサインを初期設定に戻します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                KeyTableDefault(s_tmp.keyTable);
                KeyPageShowFunc(h);
            }
        } else if (id == IDC_BTN1001) {
            int r = MsgBox(h, L"先に現在の設定内容を書き込みますか", MB_YESNOCANCEL | MB_ICONQUESTION);
            if (r == IDCANCEL || (r == IDYES && !WriteKdf(h))) return TRUE;
            if (ReadKdf(h)) KeyPageShowFunc(h);
        } else if (id == IDC_BTN1002) {
            WriteKdf(h);
        }
        return TRUE;
    }
    case WM_NOTIFY:
        if (((NMHDR*)lp)->code == PSN_SETACTIVE) { KeyPageShowFunc(h); return FALSE; }
        if (ApplyNotify(lp)) { SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR); return TRUE; }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK AccelProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static wchar_t* acc;
    if (msg == WM_INITDIALOG) {
        acc = (wchar_t*)lp;
        SendDlgItemMessageW(h, IDC_EDIT1007, EM_LIMITTEXT, 1, 0);
        if (*acc) SetDlgItemTextW(h, IDC_EDIT1007, std::wstring(1, *acc).c_str());
        CenterWindow(h, GetParent(h));
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        if (LOWORD(wp) == IDOK) {
            std::wstring s = GetDlgText(h, IDC_EDIT1007);
            wchar_t c = s.empty() ? 0 : (wchar_t)towupper(s[0]);
            if (c && (c < 0x21 || c > 0x7E)) { MessageBeep(MB_ICONEXCLAMATION); return TRUE; }
            *acc = c;
            EndDialog(h, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    }
    return FALSE;
}

void UserMenuFill(HWND h, int sel) {
    HWND lb = GetDlgItem(h, IDC_LIST1085);
    SendMessageW(lb, WM_SETREDRAW, FALSE, 0);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (uint32_t it : s_tmp.userMenus[s_umSel]) {
        std::wstring s;
        if (MenuItemFunc(it) == 0) s = L"------------------------------";
        else {
            s = FuncName(MenuItemFunc(it));
            if (MenuItemAccel(it)) s += std::wstring(L"\t") + MenuItemAccel(it);
        }
        SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)s.c_str());
    }
    int n = (int)s_tmp.userMenus[s_umSel].size();
    if (sel >= n) sel = n - 1;
    SendMessageW(lb, LB_SETCURSEL, sel, 0);
    SendMessageW(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, nullptr, TRUE);
}

void UserMenuInsert(HWND h, uint32_t item) {
    auto& m = s_tmp.userMenus[s_umSel];
    if (m.size() >= 127) { MessageBeep(MB_ICONEXCLAMATION); return; }
    int sel = (int)SendDlgItemMessageW(h, IDC_LIST1085, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel > (int)m.size()) sel = (int)m.size();
    m.insert(m.begin() + sel, item);
    UserMenuFill(h, sel);
    PropSheet_Changed(GetParent(h), h);
}

void UserMenuAddSelected(HWND h) {
    int fs = (int)SendDlgItemMessageW(h, IDC_LIST1086, LB_GETCURSEL, 0, 0);
    if (fs < 0) { MessageBeep(MB_OK); return; }
    UserMenuInsert(h, MakeMenuItem((uint16_t)SendDlgItemMessageW(h, IDC_LIST1086, LB_GETITEMDATA, fs, 0), 0));
}

INT_PTR CALLBACK PageUserMenu(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        for (int i = 0; i < USERMENU_COUNT; i++) SendDlgItemMessageW(h, IDC_COMBO1084, CB_ADDSTRING, 0, (LPARAM)UserMenuName(i).c_str());
        SendDlgItemMessageW(h, IDC_COMBO1084, CB_SETCURSEL, s_umSel, 0);
        int tabs = 76;
        SendDlgItemMessageW(h, IDC_LIST1085, LB_SETTABSTOPS, 1, (LPARAM)&tabs);
        FillCategoryCombo(GetDlgItem(h, IDC_COMBO1083));
        SendDlgItemMessageW(h, IDC_COMBO1083, CB_SETCURSEL, 0, 0);
        FillFuncList(GetDlgItem(h, IDC_LIST1086), 0, true);
        UserMenuFill(h, 0);
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        auto& m = s_tmp.userMenus[s_umSel];
        int sel = (int)SendDlgItemMessageW(h, IDC_LIST1085, LB_GETCURSEL, 0, 0);
        if (id == IDC_COMBO1084 && code == CBN_SELCHANGE) {
            int s = (int)SendDlgItemMessageW(h, IDC_COMBO1084, CB_GETCURSEL, 0, 0);
            if (s >= 0) { s_umSel = s; UserMenuFill(h, 0); }
        } else if (id == IDC_COMBO1083 && code == CBN_SELCHANGE) {
            int cat = (int)SendDlgItemMessageW(h, IDC_COMBO1083, CB_GETCURSEL, 0, 0);
            if (cat >= 0) FillFuncList(GetDlgItem(h, IDC_LIST1086), cat, true);
        } else if (id == IDC_BTN1075) {
            UserMenuInsert(h, 0);
        } else if (id == IDC_BTN1071 || (id == IDC_LIST1086 && code == LBN_DBLCLK)) {
            UserMenuAddSelected(h);
        } else if (id == IDC_BTN1072) {
            if (sel >= 0 && sel < (int)m.size() && MsgBox(h, L"選択されたメニュー項目を削除しますか", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                m.erase(m.begin() + sel);
                UserMenuFill(h, sel);
                PropSheet_Changed(GetParent(h), h);
            }
        } else if (id == IDC_BTN1073 || id == IDC_BTN1074) {
            int to = id == IDC_BTN1073 ? sel - 1 : sel + 1;
            if (sel >= 0 && to >= 0 && to < (int)m.size()) {
                std::swap(m[sel], m[to]);
                UserMenuFill(h, to);
                PropSheet_Changed(GetParent(h), h);
            }
        } else if (id == IDC_LIST1085 && code == LBN_DBLCLK) {
            if (sel >= 0 && sel < (int)m.size() && MenuItemFunc(m[sel])) {
                wchar_t a = MenuItemAccel(m[sel]);
                if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_ACCEL), h, AccelProc, (LPARAM)&a) == IDOK) {
                    m[sel] = MakeMenuItem(MenuItemFunc(m[sel]), a);
                    UserMenuFill(h, sel);
                    PropSheet_Changed(GetParent(h), h);
                }
            }
        }
        return TRUE;
    }
    case WM_NOTIFY:
        if (((NMHDR*)lp)->code == PSN_SETACTIVE) {
            int sel = (int)SendDlgItemMessageW(h, IDC_LIST1085, LB_GETCURSEL, 0, 0);
            UserMenuFill(h, std::max(sel, 0));
            return FALSE;
        }
        if (ApplyNotify(lp)) { SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR); return TRUE; }
        break;
    }
    return FALSE;
}

// ---------------------------------------------------------------------------
// ツールバー / ステータスバー pages (same layout and behaviour as the original's pages)

HIMAGELIST s_tbImages = nullptr;   // button images for the owner-drawn lists (freed in DoSettings)

HIMAGELIST TbPageImages() {
    if (!s_tbImages) s_tbImages = CreateToolbarImageList(ToolbarImageSize(), false, g_set.darkMode);
    return s_tbImages;
}

// Moves an item of the list `v` (index sel) to `to`; returns false when out of range.
bool MoveItem(std::vector<uint32_t>& v, int sel, int to) {
    if (sel < 0 || to < 0 || sel >= (int)v.size() || to >= (int)v.size()) return false;
    std::swap(v[sel], v[to]);
    return true;
}

void FillCmdList(HWND lb, const std::vector<uint32_t>& cmds, int sel) {
    SendMessageW(lb, WM_SETREDRAW, FALSE, 0);
    SendMessageW(lb, LB_RESETCONTENT, 0, 0);
    for (uint32_t c : cmds) SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)c);   // owner-draw without LBS_HASSTRINGS: data = command
    int n = (int)cmds.size();
    if (sel >= n) sel = n - 1;
    SendMessageW(lb, LB_SETCURSEL, sel, 0);
    SendMessageW(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, nullptr, TRUE);
}

// Categories that have at least one command with a toolbar button.
std::vector<uint32_t> TbCommandsOfCat(int cat) {
    std::vector<uint32_t> r;
    for (int pos = 0; pos < kFuncCount[cat]; pos++) {
        UINT cmd = FuncCommand(FuncDisplayCode(cat, pos));
        if (cmd && TbImageOf(cmd) >= 0 && std::find(r.begin(), r.end(), cmd) == r.end()) r.push_back(cmd);
    }
    return r;
}

void TbPageFillAvail(HWND h) {
    HWND combo = GetDlgItem(h, IDC_COMBO1026);
    int ci = (int)SendMessageW(combo, CB_GETCURSEL, 0, 0);
    std::vector<uint32_t> cmds;
    if (ci >= 0)
        for (uint32_t c : TbCommandsOfCat((int)SendMessageW(combo, CB_GETITEMDATA, ci, 0)))
            if (std::find(s_tmp.toolBar.begin(), s_tmp.toolBar.end(), c) == s_tmp.toolBar.end()) cmds.push_back(c);
    HWND lb = GetDlgItem(h, IDC_LIST1024);
    int sel = std::max(0, (int)SendMessageW(lb, LB_GETCURSEL, 0, 0));
    FillCmdList(lb, cmds, sel);
}

void TbPageInsert(HWND h, uint32_t cmd) {
    auto& v = s_tmp.toolBar;
    int sel = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel > (int)v.size()) sel = (int)v.size();
    v.insert(v.begin() + sel, cmd);
    FillCmdList(GetDlgItem(h, IDC_LIST1021), v, sel);
    if (cmd) TbPageFillAvail(h);
    PropSheet_Changed(GetParent(h), h);
}

void TbPageDrawItem(const DRAWITEMSTRUCT* di) {
    if (di->itemID == (UINT)-1) return;
    HDC dc = di->hDC;
    RECT rc = di->rcItem;
    bool sel = (di->itemState & ODS_SELECTED) != 0;
    FillRect(dc, &rc, (!sel && g_set.darkMode ? DialogSurfaceBrush(true) : GetSysColorBrush(sel ? COLOR_HIGHLIGHT : COLOR_WINDOW)));
    UINT cmd = (UINT)di->itemData;
    HIMAGELIST il = TbPageImages();
    int cx = 16, cy = 15;
    if (il) ImageList_GetIconSize(il, &cx, &cy);
    int pad = Dpi(3);
    if (cmd == 0) {
        // セパレータ: an etched line like the separators of the toolbar
        RECT line{ rc.left + pad, (rc.top + rc.bottom) / 2 - 1, rc.right - pad, (rc.top + rc.bottom) / 2 + 1 };
        DrawEdge(dc, &line, EDGE_ETCHED, BF_TOP);
    } else {
        // the icon on a button-face tile so that its gray parts look as on the toolbar
        RECT tile{ rc.left + pad - 1, rc.top + (rc.bottom - rc.top - cy) / 2 - 1, 0, 0 };
        tile.right = tile.left + cx + 2; tile.bottom = tile.top + cy + 2;
        FillRect(dc, &tile, (g_set.darkMode ? DialogSurfaceBrush(false) : GetSysColorBrush(COLOR_BTNFACE)));
        if (il) ImageList_Draw(il, TbImageOf(cmd), dc, tile.left + 1, tile.top + 1, ILD_TRANSPARENT);
        RECT tr{ tile.right + pad * 2, rc.top, rc.right - pad, rc.bottom };
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, (!sel && g_set.darkMode ? RGB(225,225,225) : GetSysColor(sel ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT)));
        std::wstring s = CommandTitle(cmd);
        DrawTextW(dc, s.c_str(), -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    if (di->itemState & ODS_FOCUS) DrawFocusRect(dc, &rc);
}

INT_PTR CALLBACK PageToolBar(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_MEASUREITEM: {
        auto mi = (MEASUREITEMSTRUCT*)lp;
        int cx = 16, cy = 15;
        if (HIMAGELIST il = TbPageImages()) ImageList_GetIconSize(il, &cx, &cy);
        mi->itemHeight = cy + Dpi(6);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, TRUE);
        return TRUE;
    }
    case WM_DRAWITEM:
        TbPageDrawItem((DRAWITEMSTRUCT*)lp);
        SetWindowLongPtrW(h, DWLP_MSGRESULT, TRUE);
        return TRUE;
    case WM_INITDIALOG: {
        CheckRadioButton(h, IDC_TOOLBAR_ICON_SMALL, IDC_TOOLBAR_ICON_LARGE,
            s_tmp.toolbarIconWidth == 16 ? IDC_TOOLBAR_ICON_SMALL : s_tmp.toolbarIconWidth == 32 ? IDC_TOOLBAR_ICON_LARGE : IDC_TOOLBAR_ICON_NORMAL);
        HWND combo = GetDlgItem(h, IDC_COMBO1026);
        for (int c = 0; c < FUNC_CATS; c++) {
            if (TbCommandsOfCat(c).empty()) continue;
            int i = (int)SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)LoadStr(4000 + c).c_str());
            SendMessageW(combo, CB_SETITEMDATA, i, c);
        }
        SendMessageW(combo, CB_SETCURSEL, 0, 0);
        FillCmdList(GetDlgItem(h, IDC_LIST1021), s_tmp.toolBar, 0);
        TbPageFillAvail(h);
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id >= IDC_TOOLBAR_ICON_SMALL && id <= IDC_TOOLBAR_ICON_LARGE && code == BN_CLICKED) {
            s_tmp.toolbarIconWidth = id == IDC_TOOLBAR_ICON_SMALL ? 16 : id == IDC_TOOLBAR_ICON_LARGE ? 32 : 24;
            PropSheet_Changed(GetParent(h), h);
            return TRUE;
        }
        auto& v = s_tmp.toolBar;
        int sel = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
        if (id == IDC_COMBO1026 && code == CBN_SELCHANGE) {
            SendDlgItemMessageW(h, IDC_LIST1024, LB_SETCURSEL, 0, 0);
            TbPageFillAvail(h);
        } else if (id == IDC_BTN1075) {
            TbPageInsert(h, 0);
        } else if (id == IDC_BTN1071 || (id == IDC_LIST1024 && code == LBN_DBLCLK)) {
            int fs = (int)SendDlgItemMessageW(h, IDC_LIST1024, LB_GETCURSEL, 0, 0);
            if (fs < 0) { MessageBeep(MB_OK); return TRUE; }
            TbPageInsert(h, (uint32_t)SendDlgItemMessageW(h, IDC_LIST1024, LB_GETITEMDATA, fs, 0));
        } else if (id == IDC_BTN1072 || (id == IDC_LIST1021 && code == LBN_DBLCLK)) {
            if (sel < 0 || sel >= (int)v.size()) { MessageBeep(MB_OK); return TRUE; }
            v.erase(v.begin() + sel);
            FillCmdList(GetDlgItem(h, IDC_LIST1021), v, sel);
            TbPageFillAvail(h);
            PropSheet_Changed(GetParent(h), h);
        } else if (id == IDC_BTN1073 || id == IDC_BTN1074) {
            int to = id == IDC_BTN1073 ? sel - 1 : sel + 1;
            if (MoveItem(v, sel, to)) { FillCmdList(GetDlgItem(h, IDC_LIST1021), v, to); PropSheet_Changed(GetParent(h), h); }
        } else if (id == IDC_BTN1000) {
            if (MsgBox(h, L"ツールバーを初期設定に戻します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                v = ToolBarDefault();
                s_tmp.toolbarIconWidth = 24;
                CheckRadioButton(h, IDC_TOOLBAR_ICON_SMALL, IDC_TOOLBAR_ICON_LARGE, IDC_TOOLBAR_ICON_NORMAL);
                FillCmdList(GetDlgItem(h, IDC_LIST1021), v, 0);
                TbPageFillAvail(h);
                PropSheet_Changed(GetParent(h), h);
            }
        }
        return TRUE;
    }
    case WM_NOTIFY:
        if (ApplyNotify(lp)) { SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR); return TRUE; }
        break;
    }
    return FALSE;
}

void SbPageFill(HWND h, int sel) {
    // current items: entry 0 of the setting is the message pane and is not listed
    HWND cur = GetDlgItem(h, IDC_LIST1021);
    SendMessageW(cur, LB_RESETCONTENT, 0, 0);
    for (size_t i = 1; i < s_tmp.statusBar.size(); i++) {
        const SbDef* d = SbDefOf(s_tmp.statusBar[i]);
        int k = (int)SendMessageW(cur, LB_ADDSTRING, 0, (LPARAM)(d ? d->name : L"?"));
        SendMessageW(cur, LB_SETITEMDATA, k, s_tmp.statusBar[i]);
    }
    int n = (int)s_tmp.statusBar.size() - 1;
    SendMessageW(cur, LB_SETCURSEL, std::min(sel, n - 1), 0);
    HWND av = GetDlgItem(h, IDC_LIST1024);
    int asel = std::max(0, (int)SendMessageW(av, LB_GETCURSEL, 0, 0));
    SendMessageW(av, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < kSbDefCount; i++) {
        if (std::find(s_tmp.statusBar.begin(), s_tmp.statusBar.end(), kSbDefs[i].id) != s_tmp.statusBar.end()) continue;
        int k = (int)SendMessageW(av, LB_ADDSTRING, 0, (LPARAM)kSbDefs[i].name);
        SendMessageW(av, LB_SETITEMDATA, k, kSbDefs[i].id);
    }
    int an = (int)SendMessageW(av, LB_GETCOUNT, 0, 0);
    SendMessageW(av, LB_SETCURSEL, std::min(asel, an - 1), 0);
}

INT_PTR CALLBACK PageStatusBar(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG:
        if (s_tmp.statusBar.empty()) s_tmp.statusBar.push_back(0);
        SbPageFill(h, 0);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        auto& v = s_tmp.statusBar;
        int sel = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);   // index in v is sel + 1
        if (id == IDC_BTN1071 || (id == IDC_LIST1024 && code == LBN_DBLCLK)) {
            int as = (int)SendDlgItemMessageW(h, IDC_LIST1024, LB_GETCURSEL, 0, 0);
            if (as < 0) { MessageBeep(MB_OK); return TRUE; }
            uint32_t item = (uint32_t)SendDlgItemMessageW(h, IDC_LIST1024, LB_GETITEMDATA, as, 0);
            int at = sel < 0 ? (int)v.size() : sel + 1;
            v.insert(v.begin() + at, item);
            SbPageFill(h, at - 1);
            PropSheet_Changed(GetParent(h), h);
        } else if (id == IDC_BTN1072 || (id == IDC_LIST1021 && code == LBN_DBLCLK)) {
            if (sel < 0 || sel + 1 >= (int)v.size()) { MessageBeep(MB_OK); return TRUE; }
            v.erase(v.begin() + sel + 1);
            SbPageFill(h, sel);
            PropSheet_Changed(GetParent(h), h);
        } else if (id == IDC_BTN1073 || id == IDC_BTN1074) {
            int to = id == IDC_BTN1073 ? sel - 1 : sel + 1;
            if (sel >= 0 && to >= 0 && MoveItem(v, sel + 1, to + 1)) { SbPageFill(h, to); PropSheet_Changed(GetParent(h), h); }
        } else if (id == IDC_BTN1000) {
            if (MsgBox(h, L"ステータスバーを初期設定に戻します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
                v = StatusBarDefault();
                SbPageFill(h, 0);
                PropSheet_Changed(GetParent(h), h);
            }
        }
        return TRUE;
    }
    case WM_NOTIFY:
        if (ApplyNotify(lp)) { SetWindowLongPtrW(h, DWLP_MSGRESULT, PSNRET_NOERROR); return TRUE; }
        break;
    }
    return FALSE;
}
} // namespace

void DoSettings() {
    s_tmp = g_set;
    struct { int id; DLGPROC proc; } pages[] = {
        { IDD_PAGE_DISPLAY, PageDisplay }, { IDD_PAGE_EDIT1, PageEdit1 }, { IDD_PAGE_EDIT2, PageEdit2 },
        { IDD_PAGE_FILE, PageFile }, { IDD_PAGE_COLOR, PageColor }, { IDD_PAGE_WINDOW, PageWindow },
        { IDD_PAGE_KEY, PageKey }, { IDD_PAGE_USERMENU, PageUserMenu },
        { IDD_PAGE_TOOLBAR, PageToolBar }, { IDD_PAGE_STATUSBAR, PageStatusBar },
    };
    const int kPages = (int)(sizeof(pages) / sizeof(pages[0]));
    PROPSHEETPAGEW psp[kPages] = {};
    for (int i = 0; i < kPages; i++) {
        psp[i].dwSize = sizeof(PROPSHEETPAGEW);
        psp[i].hInstance = g_hInst;
        psp[i].pszTemplate = MAKEINTRESOURCEW(pages[i].id);
        psp[i].pfnDlgProc = pages[i].proc;
    }
    PROPSHEETHEADERW ph{ sizeof(ph) };
    ph.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW;
    ph.hwndParent = g_hFrame;
    ph.hInstance = g_hInst;
    ph.pszCaption = L"環境設定";
    ph.nPages = kPages;
    ph.ppsp = psp;
    INT_PTR psr = PropertySheetW(&ph);
    if (s_tbImages) { ImageList_Destroy(s_tbImages); s_tbImages = nullptr; }
    if (psr <= 0) return;
    int oldLine = g_set.lineSize;
    bool fontChanged = memcmp(&s_tmp.font, &g_set.font, sizeof(LOGFONTW)) != 0;
    bool topChanged = s_tmp.structBarTop != g_set.structBarTop;
    bool dockChanged = s_tmp.dockBitImage != g_set.dockBitImage;
    bool renderChanged = s_tmp.hwRender != g_set.hwRender;
    // ビットイメージ・構造体編集バーの状態は設定画面を開いている間に変わることがあるので、現在の値を引き継ぐ
    s_tmp.bitImageDocked = g_set.bitImageDocked; s_tmp.bitImageSide = g_set.bitImageSide;
    s_tmp.bitImageFloat = g_set.bitImageFloat; s_tmp.structColWidths = g_set.structColWidths;
    s_tmp.showBitImage = g_set.showBitImage;
    g_set = s_tmp;
    if (dockChanged) BitImage_ApplyDockMode();
    DarkMode_Apply();
    StructPane_ApplySettings();
    if (oldLine != g_set.lineSize) for (auto& d : g_docs) if (d->lineSize == oldLine) d->lineSize = g_set.lineSize;
    if (fontChanged) RecreateFont();
    if (renderChanged) ResetViewRenderTargets();
    RefreshAllViews(true);
    for (auto& d : g_docs) UpdateViewTitles(d.get());
    ShowWindow(g_hToolbar, g_set.showToolBar ? SW_SHOW : SW_HIDE);
    ShowWindow(g_hStatus, g_set.showStatusBar ? SW_SHOW : SW_HIDE);
    RebuildToolbar();
    RebuildStatusBar();
    (void)topChanged;
    LayoutFrame();
    UpdateStatusBar();
    RefreshMenuShortcuts();
    BitImage_Update(true);
    SaveSettings();
}

// ===========================================================================
// Per-extension settings (拡張子別設定)

namespace {
struct ExtEditCtx { std::wstring ext; ExtSetting s; bool isNew; };

INT_PTR CALLBACK ExtEditProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    static const int csIds[] = { 1900, 1901, 1902, 1903, 1904, 1906, 1907 };
    ExtEditCtx* c = (ExtEditCtx*)GetWindowLongPtrW(h, DWLP_USER);
    switch (msg) {
    case WM_INITDIALOG:
        c = (ExtEditCtx*)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        SetDlgItemTextW(h, IDC_EDIT1089, c->ext.c_str());
        if (!c->isNew) SendDlgItemMessageW(h, IDC_EDIT1089, EM_SETREADONLY, TRUE, 0);
        SetDlgItemTextW(h, IDC_EDIT1090, c->s.comment.c_str());
        SetDlgItemInt(h, IDC_EDIT1007, c->s.lineSize, FALSE);
        SetCheck(h, IDC_CHK1015, c->s.disableOpen);
        SetCheck(h, IDC_CHK1020, c->s.insertOpen);
        SetCheck(h, IDC_CHK1025, c->s.charOpen);
        SetRadio(h, 1900, 1907, csIds[c->s.charset]);
        SetRadio(h, 1920, 1921, c->s.byteOrder == BO_BIG ? 1921 : 1920);
        CenterWindow(h, GetParent(h));
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) {
            std::wstring e = GetDlgText(h, IDC_EDIT1089);
            while (!e.empty() && (e[0] == L'.' || e[0] == L'*')) e.erase(0, 1);
            if (e.empty()) { MsgBox(h, L"拡張子が入力されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            e = ToLower(e);
            if (c->isNew && g_set.ext.count(e)) { MsgBox(h, L"指定された拡張子は既に登録されています", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            BOOL ok;
            int ls = (int)GetDlgItemInt(h, IDC_EDIT1007, &ok, FALSE);
            if (!ok || ls < 1 || ls > 256) { MsgBox(h, Fmt(L"%dから%dまでの整数を指定してください", 1, 256), MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            c->ext = e;
            c->s.comment = GetDlgText(h, IDC_EDIT1090);
            c->s.lineSize = ls;
            c->s.disableOpen = IsChecked(h, IDC_CHK1015);
            c->s.insertOpen = IsChecked(h, IDC_CHK1020);
            c->s.charOpen = IsChecked(h, IDC_CHK1025);
            for (int i = 0; i < CS_COUNT; i++) if (IsChecked(h, csIds[i])) c->s.charset = i;
            c->s.byteOrder = IsChecked(h, 1921) ? BO_BIG : BO_LITTLE;
            EndDialog(h, IDOK);
            return TRUE;
        }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
        break;
    }
    return FALSE;
}

INT_PTR CALLBACK ExtListProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    auto fill = [&]() {
        HWND lb = GetDlgItem(h, IDC_LIST1021);
        SendMessageW(lb, LB_RESETCONTENT, 0, 0);
        for (auto& e : g_set.ext) SendMessageW(lb, LB_ADDSTRING, 0, (LPARAM)Fmt(L"（*.%s）%s", e.first.c_str(), e.second.comment.c_str()).c_str());
    };
    auto selected = [&]() -> std::wstring {
        int i = (int)SendDlgItemMessageW(h, IDC_LIST1021, LB_GETCURSEL, 0, 0);
        if (i < 0) return L"";
        auto it = g_set.ext.begin();
        std::advance(it, i);
        return it->first;
    };
    switch (msg) {
    case WM_INITDIALOG: fill(); CenterWindow(h, g_hFrame); return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_LIST1021:
            if (HIWORD(wp) != LBN_DBLCLK) break;
            [[fallthrough]];
        case IDC_BTN1000: {
            std::wstring e = selected();
            if (e.empty()) { MsgBox(h, L"有効な項目が選択されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            ExtEditCtx c{ e, g_set.ext[e], false };
            if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_EXTEDIT), h, ExtEditProc, (LPARAM)&c) == IDOK) { g_set.ext[e] = c.s; fill(); }
            return TRUE;
        }
        case IDC_BTN1001: {
            ExtEditCtx c{ L"", {}, true };
            c.s.lineSize = g_set.lineSize; c.s.charset = g_set.charset; c.s.byteOrder = g_set.byteOrder;
            if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_EXTEDIT), h, ExtEditProc, (LPARAM)&c) == IDOK) { g_set.ext[c.ext] = c.s; fill(); }
            return TRUE;
        }
        case IDC_BTN1002: {
            std::wstring e = selected();
            if (e.empty()) { MsgBox(h, L"有効な項目が選択されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            if (MsgBox(h, L"選択された項目を削除します", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) { g_set.ext.erase(e); fill(); }
            return TRUE;
        }
        case IDOK: case IDCANCEL: SaveSettings(); EndDialog(h, IDOK); return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

void DoExtSettings() { DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_EXTLIST), g_hFrame, ExtListProc, 0); }

// ===========================================================================
// Run (名前を指定して実行) / About

namespace {
INT_PTR CALLBACK RunProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG:
        FillCombo(GetDlgItem(h, IDC_COMBO1026), g_set.execHist);
        if (!g_set.execHist.empty()) SetDlgItemTextW(h, IDC_COMBO1026, g_set.execHist[0].c_str());
        CenterWindow(h, g_hFrame);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_BTN1000: {
            wchar_t buf[MAX_PATH] = {};
            OPENFILENAMEW ofn{ sizeof(ofn) };
            ofn.hwndOwner = h;
            ofn.lpstrFilter = L"プログラム\0*.exe\0すべてのファイル(*.*)\0*.*\0";
            ofn.lpstrFile = buf; ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
            if (GetOpenFileNameW(&ofn)) SetDlgItemTextW(h, IDC_COMBO1026, (std::wstring(L"\"") + buf + L"\"").c_str());
            return TRUE;
        }
        case IDOK: {
            std::wstring cmd = GetDlgText(h, IDC_COMBO1026);
            if (cmd.empty()) return TRUE;
            AddHistory(g_set.execHist, cmd);
            STARTUPINFOW si{ sizeof(si) };
            PROCESS_INFORMATION pi{};
            std::wstring buf = cmd;
            if (CreateProcessW(nullptr, &buf[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            } else if ((INT_PTR)ShellExecuteW(h, nullptr, cmd.c_str(), nullptr, nullptr, SW_SHOWNORMAL) <= 32) {
                MsgBox(h, Fmt(L"%sの実行に失敗しました", cmd.c_str()), MB_OK | MB_ICONEXCLAMATION);
                return TRUE;
            }
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}
// バージョン情報: オリジナルと同じく、アイコンと大きな太字斜体のタイトル (Times New Roman)
INT_PTR CALLBACK AboutProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    static HFONT s_title = nullptr;
    static HICON s_icon = nullptr;
    switch (msg) {
    case WM_INITDIALOG: {
        s_icon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(IDI_MAINFRAME), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0);
        SendDlgItemMessageW(h, IDC_ABOUT_ICON, STM_SETICON, (WPARAM)s_icon, 0);
        RECT tr; GetClientRect(GetDlgItem(h, IDC_ABOUT_TITLE), &tr);
        LOGFONTW lf{};
        lf.lfHeight = -(tr.bottom - tr.top) * 78 / 100;
        lf.lfWeight = FW_BOLD;
        lf.lfItalic = TRUE;
        lf.lfCharSet = ANSI_CHARSET;
        lf.lfQuality = CLEARTYPE_QUALITY;
        wcscpy_s(lf.lfFaceName, L"Times New Roman");
        s_title = CreateFontIndirectW(&lf);
        SendDlgItemMessageW(h, IDC_ABOUT_TITLE, WM_SETFONT, (WPARAM)s_title, FALSE);
        CenterWindow(h, g_hFrame);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) { EndDialog(h, IDOK); return TRUE; }
        break;
    case WM_DESTROY:
        if (s_title) { DeleteObject(s_title); s_title = nullptr; }
        if (s_icon) { DestroyIcon(s_icon); s_icon = nullptr; }
        break;
    }
    return FALSE;
}
} // namespace

void DoRunDialog() { DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_RUN), g_hFrame, RunProc, 0); }
void DoAbout() { DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_ABOUT), g_hFrame, AboutProc, 0); }

// ===========================================================================
// External modification check (他のプロセスによる変更)

namespace {
struct ChangedCtx { Document* doc; int choice; std::wstring file; bool compare; };

INT_PTR CALLBACK ChangedProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    ChangedCtx* c = (ChangedCtx*)GetWindowLongPtrW(h, DWLP_USER);
    auto enable = [&]() {
        bool save = IsChecked(h, IDC_RAD1018);
        EnableWindow(GetDlgItem(h, IDC_EDIT1007), save);
        EnableWindow(GetDlgItem(h, IDC_BTN1000), save);
        EnableWindow(GetDlgItem(h, IDC_STATIC1027), save);
        EnableWindow(GetDlgItem(h, IDC_CHK1011), !IsChecked(h, IDC_RAD1017));
    };
    switch (msg) {
    case WM_INITDIALOG:
        c = (ChangedCtx*)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        SetWindowTextW(h, (L"StirForge - " + c->doc->DisplayName(true)).c_str());
        SendDlgItemMessageW(h, IDC_STATIC1129, STM_SETICON, (WPARAM)LoadIconW(nullptr, IDI_WARNING), 0);
        SetRadio(h, IDC_RAD1016, IDC_RAD1018, IDC_RAD1016);
        SetDlgItemTextW(h, IDC_EDIT1007, (c->doc->path + L".new").c_str());
        enable();
        CenterWindow(h, g_hFrame);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_RAD1016: case IDC_RAD1017: case IDC_RAD1018: enable(); return TRUE;
        case IDC_BTN1000: {
            std::wstring f = GetDlgText(h, IDC_EDIT1007);
            if (GetSaveFile(h, f)) SetDlgItemTextW(h, IDC_EDIT1007, f.c_str());
            return TRUE;
        }
        case IDOK:
            c->choice = IsChecked(h, IDC_RAD1018) ? 2 : IsChecked(h, IDC_RAD1017) ? 1 : 0;
            c->file = GetDlgText(h, IDC_EDIT1007);
            c->compare = IsChecked(h, IDC_CHK1011) && c->choice != 1;
            if (c->choice == 2) {
                if (c->file.empty()) { MsgBox(h, L"ファイル名が入力されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
                if (lstrcmpiW(c->file.c_str(), c->doc->path.c_str()) == 0) { MsgBox(h, L"別名保存するファイル名が本来のファイル名と同一です", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            }
            EndDialog(h, IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

void RunCompare(std::shared_ptr<Document> a, std::shared_ptr<Document> b);

void CheckFileChanged() {
    static bool busy = false;
    if (busy) return;
    busy = true;
    for (auto d : std::vector<std::shared_ptr<Document>>(g_docs)) {
        if (d->path.empty()) continue;
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (!GetFileAttributesExW(d->path.c_str(), GetFileExInfoStandard, &fa)) continue;
        if (CompareFileTime(&fa.ftLastWriteTime, &d->fileTime) == 0) continue;
        d->fileTime = fa.ftLastWriteTime;
        if (auto vs = ViewsOf(d.get()); !vs.empty()) ActivateView(vs[0]);
        ChangedCtx c{ d.get(), 0, L"", false };
        if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_FILECHANGED), g_hFrame, ChangedProc, (LPARAM)&c) != IDOK) continue;
        if (c.choice == 1) {
            d->Revert(g_hFrame);
            for (HexView* v : ViewsOf(d.get())) { v->caret = std::min(v->caret, d->Size()); v->ClearSel(); v->UpdateScrollBars(); v->Invalidate(); }
            UpdateStatusBar();
            continue;
        }
        std::wstring original = d->path;
        if (c.choice == 2) {
            if (!d->Save(c.file, g_hFrame)) continue;
            UpdateViewTitles(d.get());
            AddToMRU(c.file);
        }
        if (c.compare) {
            HexView* other = OpenFile(original, true);
            if (other) RunCompare(d, other->doc);
        }
    }
    busy = false;
}
