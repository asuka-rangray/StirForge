// StirForge re-implementation - structure editor (構造体編集) and Struct.def parser
//
// Struct.def syntax (as accepted by the original 1.31 parser):
//   // comment            /* comment */
//   struct NAME {
//       TYPE member;               TYPE a, b, c;
//       TYPE arr[10];              TYPE mat[4][4];
//       OTHERSTRUCT nested;        struct OTHERSTRUCT nested2[2];
//   };
// TYPE: char BYTE short WORD long DWORD float double, or a struct name.
#include "Frame.h"
#include <cwctype>

bool AskAddress(HWND owner, const wchar_t* title, size_t maxAddr, size_t cur, size_t& out);

int Dpi(int v);                                   // Frame.cpp

namespace {

enum BaseType { T_CHAR, T_BYTE, T_SHORT, T_WORD, T_LONG, T_DWORD, T_FLOAT, T_DOUBLE, T_STRUCT };
const wchar_t* kTypeNames[] = { L"char", L"BYTE", L"short", L"WORD", L"long", L"DWORD", L"float", L"double" };
const int kTypeSize[] = { 1, 1, 2, 2, 4, 4, 4, 8 };

struct Member {
    std::wstring name;
    std::wstring typeName;
    int type = T_BYTE;
    int structIndex = -1;
    int dim1 = 0, dim2 = 0;
};
struct StructDef {
    std::wstring name;
    std::vector<Member> members;
};
struct Item {
    std::wstring name;
    size_t offset;
    int type;
};

std::vector<StructDef> s_defs;
std::vector<std::vector<Item>> s_flat;     // flattened items per struct
std::vector<size_t> s_sizes;

// ---------------------------------------------------------------- parser
struct Token { std::wstring text; int line; };

void Error(const std::wstring& msg) { OutputAdd(msg); }

std::vector<Token> Tokenize(const std::wstring& src) {
    std::vector<Token> t;
    int line = 1;
    size_t i = 0, n = src.size();
    while (i < n) {
        wchar_t c = src[i];
        if (c == L'\n') { line++; i++; continue; }
        if (c == L' ' || c == L'\t' || c == L'\r') { i++; continue; }
        if (c == L'/' && i + 1 < n && src[i + 1] == L'/') { while (i < n && src[i] != L'\n') i++; continue; }
        if (c == L'/' && i + 1 < n && src[i + 1] == L'*') {
            i += 2;
            while (i + 1 < n && !(src[i] == L'*' && src[i + 1] == L'/')) { if (src[i] == L'\n') line++; i++; }
            i += 2;
            continue;
        }
        if (c == L'{' || c == L'}' || c == L'[' || c == L']' || c == L';' || c == L',') {
            t.push_back({ std::wstring(1, c), line }); i++; continue;
        }
        size_t s = i;
        while (i < n && (iswalnum(src[i]) || src[i] == L'_' || src[i] > 0x7F)) i++;
        if (i == s) { t.push_back({ std::wstring(1, c), line }); i++; continue; }
        t.push_back({ src.substr(s, i - s), line });
    }
    return t;
}

bool IsIdent(const std::wstring& s) {
    if (s.empty() || iswdigit(s[0])) return false;
    for (wchar_t c : s) if (!(iswalnum(c) || c == L'_' || c > 0x7F)) return false;
    return true;
}

void ParseDefs(const std::wstring& src) {
    s_defs.clear();
    auto tok = Tokenize(src);
    size_t i = 0;
    auto peek = [&](size_t k = 0) -> std::wstring { return i + k < tok.size() ? tok[i + k].text : L""; };
    auto skipToNextStruct = [&]() { while (i < tok.size() && tok[i].text != L"struct") i++; };
    while (i < tok.size()) {
        if (peek() != L"struct") { Error(L"ERROR : struct宣言が不正です"); i++; skipToNextStruct(); continue; }
        i++;
        std::wstring name = peek();
        if (!IsIdent(name)) { Error(L"ERROR : 不正な構造体名指定があります"); skipToNextStruct(); continue; }
        i++;
        if (peek() != L"{") { Error(Fmt(L"ERROR : \"%s\"構造体がくくられていません", name.c_str())); skipToNextStruct(); continue; }
        i++;
        StructDef def; def.name = name;
        bool ok = true, closed = false;
        while (i < tok.size()) {
            if (peek() == L"}") { i++; closed = true; break; }
            if (peek() == L"struct") i++;
            std::wstring type = peek();
            if (!IsIdent(type)) { Error(Fmt(L"ERROR : \"%s\"構造体中に不正な文字が使用されています", name.c_str())); ok = false; break; }
            i++;
            // declarators
            for (;;) {
                std::wstring mname = peek();
                if (!IsIdent(mname)) { Error(Fmt(L"ERROR : \"%s\"構造体のメンバー指定に誤りがあります", name.c_str())); ok = false; break; }
                i++;
                Member m; m.name = mname; m.typeName = type;
                for (int d = 0; d < 2 && peek() == L"["; d++) {
                    i++;
                    uint64_t v;
                    if (!ParseNumber(peek(), 10, v) || v == 0 || peek(1) != L"]") {
                        Error(Fmt(L"ERROR : \"%s\"構造体 \"%s\" 配列指定が不正です", name.c_str(), mname.c_str()));
                        ok = false; break;
                    }
                    (d == 0 ? m.dim1 : m.dim2) = (int)v;
                    i += 2;
                }
                if (!ok) break;
                def.members.push_back(m);
                if (peek() == L",") { i++; continue; }
                if (peek() == L";") { i++; break; }
                Error(Fmt(L"ERROR : \"%s\"構造体 \"%s\" が閉じていません", name.c_str(), mname.c_str()));
                ok = false; break;
            }
            if (!ok) break;
        }
        if (ok && !closed) { Error(Fmt(L"ERROR : \"%s\"構造体が閉じていません", name.c_str())); ok = false; }
        if (peek() == L";") i++;
        if (!ok) { skipToNextStruct(); continue; }
        if (def.members.empty()) { Error(Fmt(L"ERROR : \"%s\"構造体にメンバーが存在しません", name.c_str())); continue; }
        bool dup = false;
        for (auto& d : s_defs) if (d.name == name) dup = true;
        if (dup) { Error(Fmt(L"ERROR : \"%s\"構造体が２重定義されています", name.c_str())); continue; }
        s_defs.push_back(def);
    }
    // resolve member types
    for (auto& d : s_defs) {
        for (auto& m : d.members) {
            m.type = -1;
            for (int t = 0; t < 8; t++) if (m.typeName == kTypeNames[t]) m.type = t;
            if (m.type < 0) {
                for (size_t k = 0; k < s_defs.size(); k++) if (s_defs[k].name == m.typeName) { m.type = T_STRUCT; m.structIndex = (int)k; }
            }
        }
    }
    // drop structs that reference unknown structs
    bool changed = true;
    std::vector<bool> valid(s_defs.size(), true);
    for (size_t k = 0; k < s_defs.size(); k++)
        for (auto& m : s_defs[k].members)
            if (m.type < 0) {
                Error(Fmt(L"ERROR : \"%s\"構造体のメンバー\"%s\"構造体が定義されていません", s_defs[k].name.c_str(), m.typeName.c_str()));
                valid[k] = false;
            }
    while (changed) {
        changed = false;
        for (size_t k = 0; k < s_defs.size(); k++)
            if (valid[k]) for (auto& m : s_defs[k].members)
                if (m.type == T_STRUCT && !valid[m.structIndex]) { valid[k] = false; changed = true; }
    }
    std::vector<StructDef> keep;
    std::vector<int> remap(s_defs.size(), -1);
    for (size_t k = 0; k < s_defs.size(); k++) if (valid[k]) { remap[k] = (int)keep.size(); keep.push_back(s_defs[k]); }
    for (auto& d : keep) for (auto& m : d.members) if (m.type == T_STRUCT) m.structIndex = remap[m.structIndex];
    s_defs.swap(keep);
}

void Flatten(int si, const std::wstring& prefix, size_t& off, std::vector<Item>& out, int depth) {
    if (depth > 16) return;  // recursive definition guard
    for (auto& m : s_defs[si].members) {
        int n1 = std::max(1, m.dim1), n2 = std::max(1, m.dim2);
        for (int a = 0; a < n1; a++) for (int b = 0; b < n2; b++) {
            std::wstring nm = prefix + m.name;
            if (m.dim1 && m.dim2) nm = Fmt(L"%s[%d][%d]", nm.c_str(), a, b);
            else if (m.dim1) nm = Fmt(L"%s[%d]", nm.c_str(), a);
            if (m.type == T_STRUCT) Flatten(m.structIndex, nm + L".", off, out, depth + 1);
            else { out.push_back({ nm, off, m.type }); off += kTypeSize[m.type]; }
        }
    }
}

void LoadDefs() {
    OutputClear();
    s_flat.clear(); s_sizes.clear();
    std::wstring path = ExeDir() + L"\\Struct.def";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { s_defs.clear(); OutputAdd(Fmt(L"%sが見つかりません", path.c_str())); return; }
    DWORD sz = GetFileSize(h, nullptr), rd = 0;
    std::string raw(sz, 0);
    ReadFile(h, &raw[0], sz, &rd, nullptr);
    CloseHandle(h);
    // Struct.def is Shift-JIS (original) or UTF-8 with BOM
    UINT cp = 932;
    size_t skip = 0;
    if (raw.size() >= 3 && (uint8_t)raw[0] == 0xEF && (uint8_t)raw[1] == 0xBB && (uint8_t)raw[2] == 0xBF) { cp = CP_UTF8; skip = 3; }
    else if (!raw.empty() && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), (int)raw.size(), nullptr, 0) > 0) cp = CP_UTF8;
    int wn = MultiByteToWideChar(cp, 0, raw.data() + skip, (int)(raw.size() - skip), nullptr, 0);
    std::wstring src(wn, 0);
    MultiByteToWideChar(cp, 0, raw.data() + skip, (int)(raw.size() - skip), &src[0], wn);
    ParseDefs(src);
    for (size_t k = 0; k < s_defs.size(); k++) {
        std::vector<Item> items;
        size_t off = 0;
        Flatten((int)k, L"", off, items, 0);
        s_flat.push_back(items);
        s_sizes.push_back(off);
    }
}

// ---------------------------------------------------------------- pane
HWND s_pane = nullptr, s_bar = nullptr, s_list = nullptr, s_edit = nullptr, s_status = nullptr;
int s_statusH = 0;
const int kColCount = 4;
const int kDefColW[kColCount] = { 180, 160, 70, 60 };   // シンボル名, 値, オフセット, 型 (96 dpi)
int s_colRatio[kColCount] = { 180, 160, 70, 60 };       // proportions kept when 構造体アイテム幅の比率を保持 is on
bool s_fitting = false;
std::weak_ptr<Document> s_target;
size_t s_base = 0;
int s_struct = -1;
int s_allRadix = -1;                // -1: default, 0: signed dec, 1: unsigned dec, 2: hex
std::map<std::wstring, int> s_itemRadix;
int s_editItem = -1;

Document* Target() {
    auto p = s_target.lock();
    return p.get();
}

std::wstring FormatValue(const Item& it, Document* d) {
    int sz = kTypeSize[it.type];
    size_t pos = s_base + it.offset;
    bool ok;
    uint64_t v = d->ReadValue(pos, sz, &ok);
    if (!ok) return L"";
    if (it.type == T_FLOAT) { uint32_t u = (uint32_t)v; float f; memcpy(&f, &u, 4); return Fmt(L"%g", f); }
    if (it.type == T_DOUBLE) { double f; memcpy(&f, &v, 8); return Fmt(L"%.15g", f); }
    int radix = s_allRadix;
    auto r = s_itemRadix.find(it.name);
    if (r != s_itemRadix.end()) radix = r->second;
    bool isSigned = it.type == T_CHAR || it.type == T_SHORT || it.type == T_LONG;
    if (radix < 0) radix = isSigned ? 0 : 2;
    if (radix == 2) {
        if (sz == 1) return Fmt(L"0x%02X", (unsigned)v);
        if (sz == 2) return Fmt(L"0x%04X", (unsigned)v);
        return Fmt(L"0x%08X", (unsigned)v);
    }
    if (radix == 1) return Fmt(L"%llu", (unsigned long long)v);
    int64_t s = sz == 1 ? (int8_t)v : sz == 2 ? (int16_t)v : (int32_t)v;
    std::wstring out = Fmt(L"%lld", (long long)s);
    if (it.type == T_CHAR && v >= 0x20 && v < 0x7F) out += Fmt(L" '%c'", (wchar_t)v);
    return out;
}

void SetAddrText() {
    if (!s_bar) return;
    SetDlgItemTextW(s_bar, IDC_STATIC1029, (g_set.addressBase == 16 ? Fmt(L"0x%08llX", (unsigned long long)s_base) : Fmt(L"%llu", (unsigned long long)s_base)).c_str());
}

void UpdateStatus();
void FitColumns();

void Refresh() {
    if (!s_list) return;
    SetAddrText();
    UpdateStatus();
    Document* d = Target();
    int count = (s_struct >= 0 && s_struct < (int)s_flat.size()) ? (int)s_flat[s_struct].size() : 0;
    SendMessageW(s_list, WM_SETREDRAW, FALSE, 0);
    if (ListView_GetItemCount(s_list) != count) {
        ListView_DeleteAllItems(s_list);
        for (int i = 0; i < count; i++) {
            LVITEMW li{};
            li.mask = LVIF_TEXT;
            li.iItem = i;
            li.pszText = (LPWSTR)s_flat[s_struct][i].name.c_str();
            ListView_InsertItem(s_list, &li);
        }
    }
    for (int i = 0; i < count; i++) {
        const Item& it = s_flat[s_struct][i];
        ListView_SetItemText(s_list, i, 0, (LPWSTR)it.name.c_str());
        std::wstring val = d ? FormatValue(it, d) : L"";
        ListView_SetItemText(s_list, i, 1, (LPWSTR)val.c_str());
        std::wstring off = Fmt(L"+%04X", (unsigned)it.offset);
        ListView_SetItemText(s_list, i, 2, (LPWSTR)off.c_str());
        ListView_SetItemText(s_list, i, 3, (LPWSTR)kTypeNames[it.type]);
    }
    SendMessageW(s_list, WM_SETREDRAW, TRUE, 0);
    FitColumns();                      // the vertical scroll bar may have come or gone
    InvalidateRect(s_list, nullptr, FALSE);
    if (d) InvalidateDocViews(d);
}

// ---- status strip of the bar (編集禁止マーク, キャラクターセット, バイトオーダー from the left)
void UpdateStatus() {
    if (!s_status) return;
    Document* d = Target();
    std::wstring ro = d && d->readOnly ? L"編集禁止" : L"";
    std::wstring cs = d ? CharsetName(d->charset) : L"";
    std::wstring bo = d ? (d->byteOrder == BO_BIG ? L"Big Endian" : L"Little Endian") : L"";
    const std::wstring* texts[3] = { &ro, &cs, &bo };
    for (int i = 0; i < 3; i++) {
        wchar_t cur[64] = {};
        if (LOWORD(SendMessageW(s_status, SB_GETTEXTLENGTHW, i, 0)) < 64) SendMessageW(s_status, SB_GETTEXTW, i, (LPARAM)cur);
        if (*texts[i] != cur) SendMessageW(s_status, SB_SETTEXTW, i, (LPARAM)texts[i]->c_str());
    }
}

void SetupStatusParts(int width) {
    if (!s_status) return;
    int parts[3] = { Dpi(64), Dpi(64) + Dpi(120), -1 };
    if (width > 0 && parts[1] > width - Dpi(40)) { parts[0] = width / 4; parts[1] = width / 2; }
    SendMessageW(s_status, SB_SETPARTS, 3, (LPARAM)parts);
}

// ---- item widths
void StoreColumnWidths() {
    if (!s_list) return;
    std::vector<int> w;
    for (int i = 0; i < kColCount; i++) {
        int px = std::max(1, ListView_GetColumnWidth(s_list, i));
        s_colRatio[i] = px;
        w.push_back(std::clamp(MulDiv(px, 96, Dpi(96)), 8, 2000));
    }
    g_set.structColWidths = w;
}

// 構造体アイテム幅の比率を保持: the items share the width of the list in the stored proportions
void FitColumns() {
    if (!s_list || !g_set.keepItemRatio || s_fitting) return;
    RECT rc; GetClientRect(s_list, &rc);
    int total = rc.right - rc.left;
    if (total < kColCount * 8) return;
    int sum = 0;
    for (int i = 0; i < kColCount; i++) sum += std::max(1, s_colRatio[i]);
    s_fitting = true;
    int used = 0;
    for (int i = 0; i < kColCount; i++) {
        int w = i == kColCount - 1 ? total - used : MulDiv(total, std::max(1, s_colRatio[i]), sum);
        w = std::max(8, w);
        used += w;
        if (ListView_GetColumnWidth(s_list, i) != w) ListView_SetColumnWidth(s_list, i, w);
    }
    s_fitting = false;
}

void LayoutPane(HWND h) {
    RECT rc; GetClientRect(h, &rc);
    int W = rc.right, H = rc.bottom;
    bool st = s_status && g_set.structStatus != 2;
    if (s_status) ShowWindow(s_status, st ? SW_SHOW : SW_HIDE);
    int sh = st ? s_statusH : 0;
    RECT br; GetWindowRect(s_bar, &br);
    int bh = br.bottom - br.top + 2;
    int top = 0, bottom = H;
    if (st && g_set.structStatus == 0) { MoveWindow(s_status, 0, 0, W, sh, TRUE); top = sh; }
    if (st && g_set.structStatus == 1) { MoveWindow(s_status, 0, std::max(0, H - sh), W, sh, TRUE); bottom = std::max(0, H - sh); }
    if (st) SetupStatusParts(W);
    MoveWindow(s_bar, 0, top + 1, W, bh - 2, TRUE);
    MoveWindow(s_list, 0, top + bh, W, std::max(0, bottom - top - bh), TRUE);
    FitColumns();
}

void FillStructCombo() {
    HWND cb = GetDlgItem(s_bar, IDC_COMBO1053);
    std::wstring prev;
    if (s_struct >= 0 && s_struct < (int)s_defs.size()) prev = s_defs[s_struct].name;
    SendMessageW(cb, CB_RESETCONTENT, 0, 0);
    for (size_t k = 0; k < s_defs.size(); k++)
        SendMessageW(cb, CB_ADDSTRING, 0, (LPARAM)Fmt(L"%s (%dByte)", s_defs[k].name.c_str(), (int)s_sizes[k]).c_str());
    s_struct = s_defs.empty() ? -1 : 0;
    for (size_t k = 0; k < s_defs.size(); k++) if (s_defs[k].name == prev) s_struct = (int)k;
    SendMessageW(cb, CB_SETCURSEL, s_struct, 0);
}

size_t CurSize() { return (s_struct >= 0 && s_struct < (int)s_sizes.size()) ? s_sizes[s_struct] : 0; }

void CommitEdit(bool save) {
    if (!s_edit) return;
    HWND e = s_edit;
    s_edit = nullptr;
    std::wstring text;
    int n = GetWindowTextLengthW(e);
    text.resize(n + 1);
    GetWindowTextW(e, &text[0], n + 1);
    text.resize(n);
    DestroyWindow(e);
    Document* d = Target();
    if (!save || !d || s_editItem < 0 || s_struct < 0) return;
    const Item& it = s_flat[s_struct][s_editItem];
    if (d->readOnly) { MessageBeep(MB_ICONASTERISK); return; }
    int sz = kTypeSize[it.type];
    uint64_t raw = 0;
    if (it.type == T_FLOAT || it.type == T_DOUBLE) {
        wchar_t* endp;
        double f = wcstod(text.c_str(), &endp);
        if (endp == text.c_str()) { MsgBox(s_pane, L"データの指定が不正です", MB_OK | MB_ICONEXCLAMATION); return; }
        if (it.type == T_FLOAT) { float ff = (float)f; uint32_t u; memcpy(&u, &ff, 4); raw = u; }
        else memcpy(&raw, &f, 8);
    } else {
        std::wstring t = text;
        bool neg = false;
        while (!t.empty() && t[0] == L' ') t.erase(0, 1);
        if (!t.empty() && t[0] == L'-') { neg = true; t.erase(0, 1); }
        if (!ParseNumber(t, 10, raw)) { MsgBox(s_pane, L"データの指定が不正です", MB_OK | MB_ICONEXCLAMATION); return; }
        if (neg) raw = (uint64_t)(-(int64_t)raw);
    }
    std::vector<uint8_t> bytes(sz);
    for (int i = 0; i < sz; i++) {
        uint8_t b = (uint8_t)(raw >> (8 * i));
        bytes[d->byteOrder == BO_LITTLE ? i : sz - 1 - i] = b;
    }
    size_t pos = s_base + it.offset;
    if (pos > d->Size()) {
        MsgBox(s_pane, L"ドキュメントに構造体を編集するのに十分なサイズがありません\n書き込み時にドキュメントの末尾にデータを付加します");
        d->BeginGroup();
        std::vector<uint8_t> pad(pos - d->Size(), 0);
        d->Insert(d->Size(), pad.data(), pad.size());
        d->Overwrite(pos, bytes.data(), bytes.size());
        d->EndGroup();
    } else d->Overwrite(pos, bytes.data(), bytes.size());
    Refresh();
}

void BeginEdit(int item) {
    if (item < 0 || !Target()) return;
    CommitEdit(false);
    RECT r;
    ListView_GetSubItemRect(s_list, item, 1, LVIR_LABEL, &r);
    s_editItem = item;
    wchar_t buf[256] = {};
    ListView_GetItemText(s_list, item, 1, buf, 256);
    s_edit = CreateWindowExW(0, L"EDIT", buf, WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
        r.left, r.top, std::max<LONG>(r.right - r.left, 80), r.bottom - r.top, s_list, nullptr, g_hInst, nullptr);
    SendMessageW(s_edit, WM_SETFONT, SendMessageW(s_list, WM_GETFONT, 0, 0), 0);
    SendMessageW(s_edit, EM_SETSEL, 0, -1);
    SetFocus(s_edit);
    SetWindowSubclass(s_edit, [](HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) -> LRESULT {
        if (msg == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
        if (msg == WM_KEYDOWN && wp == VK_RETURN) { CommitEdit(true); return 0; }
        if (msg == WM_KEYDOWN && wp == VK_ESCAPE) { CommitEdit(false); return 0; }
        if (msg == WM_KILLFOCUS) { LRESULT r = DefSubclassProc(h, msg, wp, lp); PostMessageW(s_pane, WM_APP + 10, 0, 0); return r; }
        return DefSubclassProc(h, msg, wp, lp);
    }, 1, 0);
}

INT_PTR CALLBACK BarProc(HWND h, UINT msg, WPARAM wp, LPARAM) {
    if (msg == WM_INITDIALOG) return TRUE;
    if (msg == WM_COMMAND) { SendMessageW(s_pane, WM_COMMAND, wp, 0); return TRUE; }
    return FALSE;
}

void MoveBase(int64_t newBase) {
    Document* d = Target();
    int64_t maxB = d ? (int64_t)d->Size() : 0;
    s_base = (size_t)std::clamp<int64_t>(newBase, 0, std::max<int64_t>(0, maxB));
    Refresh();
}

LRESULT CALLBACK PaneProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        s_bar = CreateDialogParamW(g_hInst, MAKEINTRESOURCEW(IDD_STRUCTBAR), h, BarProc, 0);
        s_list = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, nullptr,
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 0, 0, 0, 0, h, (HMENU)1, g_hInst, nullptr);
        ListView_SetExtendedListViewStyle(s_list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
        const wchar_t* cols[kColCount] = { L"シンボル名", L"値", L"オフセット", L"型" };
        bool stored = g_set.structColWidths.size() == (size_t)kColCount;
        for (int i = 0; i < kColCount; i++) {
            LVCOLUMNW c{};
            c.mask = LVCF_TEXT | LVCF_WIDTH;
            c.pszText = (LPWSTR)cols[i];
            c.cx = Dpi(stored ? g_set.structColWidths[i] : kDefColW[i]);
            s_colRatio[i] = c.cx;
            ListView_InsertColumn(s_list, i, &c);
        }
        s_status = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr, WS_CHILD | CCS_NOPARENTALIGN | CCS_NORESIZE | CCS_NODIVIDER,
            0, 0, 0, 0, h, (HMENU)(INT_PTR)IDC_SE_STATUS, g_hInst, nullptr);
        EnableStatusBarTheme(s_status);
        {
            HDC dc = GetDC(s_status);
            HFONT f = (HFONT)SendMessageW(s_status, WM_GETFONT, 0, 0);
            HGDIOBJ old = SelectObject(dc, f ? (HGDIOBJ)f : GetStockObject(DEFAULT_GUI_FONT));
            TEXTMETRICW tm; GetTextMetricsW(dc, &tm);
            SelectObject(dc, old);
            ReleaseDC(s_status, dc);
            s_statusH = tm.tmHeight + Dpi(7);
        }
        LoadDefs();
        FillStructCombo();
        return 0;
    }
    case WM_SIZE:
        LayoutPane(h);
        return 0;
    case WM_APP + 11:                  // a column was resized by the user
        StoreColumnWidths();
        FitColumns();
        return 0;
    case WM_APP + 10:
        if (s_edit && GetFocus() != s_edit) CommitEdit(true);
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        size_t ssz = CurSize();
        Document* d = Target();
        switch (id) {
        case IDC_BTN1114:
            if (MsgBox(h, L"構造体定義ファイルを再読み込みします", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) break;
            LoadDefs(); FillStructCombo(); ListView_DeleteAllItems(s_list); Refresh();
            if (SendMessageW(Output_Hwnd(), LB_GETCOUNT, 0, 0)) OutputShow(true);
            break;
        case IDC_COMBO1053:
            if (code == CBN_SELCHANGE) { s_struct = (int)SendMessageW((HWND)GetDlgItem(s_bar, IDC_COMBO1053), CB_GETCURSEL, 0, 0); ListView_DeleteAllItems(s_list); Refresh(); }
            break;
        case IDC_BTN1123: MoveBase(0); break;
        case IDC_BTN1124: MoveBase((int64_t)s_base - (int64_t)std::max<size_t>(ssz, 1)); break;
        case IDC_BTN1125: MoveBase((int64_t)s_base + (int64_t)std::max<size_t>(ssz, 1)); break;
        case IDC_BTN1122:
            if (d && ssz) MoveBase((int64_t)(d->Size() >= ssz ? (d->Size() - ssz) / ssz * ssz + (s_base % ssz) : 0));
            break;
        case IDC_BTN1056:
            if (d) for (HexView* v : ViewsOf(d)) { ActivateView(v); v->ClearSel(); v->Select(s_base, std::min(s_base + ssz, d->Size())); break; }
            break;
        case IDC_BTN1057: StructPane_Show(false); LayoutFrame(); break;
        case IDC_STATIC1029:
            if (code == STN_CLICKED && d) { size_t a; if (AskAddress(h, L"先頭アドレスの指定", d->Size(), s_base, a)) MoveBase((int64_t)a); }
            break;
        }
        return 0;
    }
    case WM_NOTIFY: {
        auto nm = (NMHDR*)lp;
        if (s_list && nm->hwndFrom == ListView_GetHeader(s_list) && !s_fitting &&
            (nm->code == HDN_ENDTRACKW || nm->code == HDN_ENDTRACKA || nm->code == HDN_DIVIDERDBLCLICKW || nm->code == HDN_DIVIDERDBLCLICKA)) {
            PostMessageW(h, WM_APP + 11, 0, 0);   // the new width is set after this notification
            return 0;
        }
        if (nm->hwndFrom == s_list) {
            if (nm->code == NM_DBLCLK) { BeginEdit(((NMITEMACTIVATE*)lp)->iItem); return 0; }
            if (nm->code == LVN_KEYDOWN && ((NMLVKEYDOWN*)lp)->wVKey == VK_RETURN) { BeginEdit(ListView_GetNextItem(s_list, -1, LVNI_SELECTED)); return 0; }
            if (nm->code == NM_RCLICK) {
                POINT pt; GetCursorPos(&pt);
                HMENU m = LoadMenuW(g_hInst, MAKEINTRESOURCEW(IDR_POPUP_STRUCT));
                TrackPopupMenu(GetSubMenu(m, 0), TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hFrame, nullptr);
                DestroyMenu(m);
                return 0;
            }
            if (nm->code == NM_CUSTOMDRAW) {
                auto cd = (NMLVCUSTOMDRAW*)lp;
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    cd->clrText = g_set.colors[CK_STRUCT].text;
                    cd->clrTextBk = g_set.colors[CK_STRUCT].back;
                    return CDRF_DODEFAULT;
                }
            }
        }
        break;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

} // namespace

bool StructRange(Document* doc, size_t& start, size_t& end) {
    if (!s_pane || !IsWindowVisible(s_pane) || Target() != doc || s_struct < 0) return false;
    start = s_base;
    end = s_base + CurSize();
    return end > start;
}

HWND StructPane_Create(HWND parent) {
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = PaneProc;
    wc.hInstance = g_hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"StirForgeStructPane";
    RegisterClassExW(&wc);
    s_pane = CreateWindowExW(0, wc.lpszClassName, nullptr, WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, parent, nullptr, g_hInst, nullptr);
    return s_pane;
}

HWND StructPane_Hwnd() { return s_pane; }
bool StructPane_Visible() { return s_pane && IsWindowVisible(s_pane); }

void StructPane_Show(bool show) {
    if (!s_pane) return;
    ShowWindow(s_pane, show ? SW_SHOW : SW_HIDE);
    HexView* v = ActiveView();
    if (show && v) {
        if (Target() != v->doc.get()) { s_target = v->doc; }
        if (s_defs.empty() && SendMessageW(Output_Hwnd(), LB_GETCOUNT, 0, 0)) OutputShow(true);
        Refresh();
    }
    for (HexView* x : g_views) x->Invalidate();
}

void StructPane_SetAddress(Document* doc, size_t addr) {
    for (auto& d : g_docs) if (d.get() == doc) s_target = d;
    s_base = addr;
    if (s_struct >= 0 && CurSize() && addr + CurSize() > doc->Size())
        OutputAdd(L"ドキュメントに構造体を表示するのに十分なサイズがありません");
    Refresh();
}

void StructPane_OnCaret(HexView* v) {
    if (!StructPane_Visible()) return;
    if (!v) { Refresh(); return; }
    bool changed = Target() != v->doc.get();
    if (changed) s_target = v->doc;
    if (g_set.autoSetSEAddress) { if (s_base != v->caret) { s_base = v->caret; changed = true; } }
    if (changed) Refresh();
}

void StructPane_OnEdited(Document* doc) {
    if (StructPane_Visible() && Target() == doc && !s_edit) Refresh();
}

void StructPane_DocClosed(Document*) { Refresh(); }

void StructPane_ApplySettings() {
    if (!s_pane) return;
    // 一覧の余白も構造体編集の背景色にする（ダークモードで白い部分が残らないように）
    if (s_list) {
        ListView_SetBkColor(s_list, g_set.colors[CK_STRUCT].back);
        DarkMode_ApplyToWindow(s_list);
        InvalidateRect(s_list, nullptr, TRUE);
    }
    LayoutPane(s_pane);
    UpdateStatus();
}

void StructPane_SaveLayout() { StoreColumnWidths(); }

void StructPane_UpdateStatus() { if (StructPane_Visible()) UpdateStatus(); }

void StructPane_Command(int id) {
    int sel = s_list ? ListView_GetNextItem(s_list, -1, LVNI_SELECTED) : -1;
    std::wstring name = (sel >= 0 && s_struct >= 0) ? s_flat[s_struct][sel].name : L"";
    switch (id) {
    case ID_SE_EDIT: BeginEdit(sel); return;
    case ID_SE_ALL_DEFAULT: s_allRadix = -1; s_itemRadix.clear(); break;
    case ID_SE_ALL_SDEC: s_allRadix = 0; s_itemRadix.clear(); break;
    case ID_SE_ALL_UDEC: s_allRadix = 1; s_itemRadix.clear(); break;
    case ID_SE_ALL_HEX: s_allRadix = 2; s_itemRadix.clear(); break;
    case ID_SE_ITEM_DEFAULT: if (!name.empty()) s_itemRadix.erase(name); break;
    case ID_SE_ITEM_SDEC: if (!name.empty()) s_itemRadix[name] = 0; break;
    case ID_SE_ITEM_UDEC: if (!name.empty()) s_itemRadix[name] = 1; break;
    case ID_SE_ITEM_HEX: if (!name.empty()) s_itemRadix[name] = 2; break;
    }
    Refresh();
}
