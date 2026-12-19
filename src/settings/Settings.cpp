// StirForge - settings persistence and small utilities.
// The original stored its settings under HKCU\Software\DDS2\Stirling.
// This re-implementation stores them in Setting.ini next to the executable (same value
// names); the original's registry settings are only read, once, to create Setting.ini.
#include "App.h"
#include "KeyMap.h"
#include "BarTable.h"
#include <cstdarg>
#include <cstring>
#include <cwctype>
#include <map>

Settings g_set;

// ---------------------------------------------------------------------------
// Utilities
std::wstring Fmt(const wchar_t* fmt, ...) {
    wchar_t buf[2048];
    va_list ap; va_start(ap, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    return buf;
}
std::wstring LoadStr(UINT id) {
    wchar_t buf[1024] = {};
    LoadStringW(g_hInst, id, buf, 1024);
    return buf;
}
thread_local bool g_creatingMessageBox = false;
int MsgBox(HWND owner, const std::wstring& text, UINT flags) {
    const bool previous = g_creatingMessageBox;
    g_creatingMessageBox = true;
    int result = MessageBoxW(owner ? owner : g_hFrame, text.c_str(), L"StirForge", flags);
    g_creatingMessageBox = previous;
    return result;
}
std::wstring GetDlgText(HWND dlg, int id) {
    HWND h = GetDlgItem(dlg, id);
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, 0);
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}
std::wstring ExeDir() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    PathRemoveFileSpecW(p);
    return p;
}
std::wstring FileNameOf(const std::wstring& path) {
    size_t p = path.find_last_of(L"\\/");
    return p == std::wstring::npos ? path : path.substr(p + 1);
}
std::wstring ToLower(std::wstring s) {
    CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}
void CenterWindow(HWND hwnd, HWND parent) {
    RECT rc, rp;
    GetWindowRect(hwnd, &rc);
    if (!parent || !IsWindowVisible(parent)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &rp, 0);
    else GetWindowRect(parent, &rp);
    int x = rp.left + ((rp.right - rp.left) - (rc.right - rc.left)) / 2;
    int y = rp.top + ((rp.bottom - rp.top) - (rc.bottom - rc.top)) / 2;
    SetWindowPos(hwnd, nullptr, std::max(0, x), std::max(0, y), 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}
void FillCombo(HWND combo, const std::vector<std::wstring>& items) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (auto& s : items) SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)s.c_str());
}
void AddHistory(std::vector<std::wstring>& h, const std::wstring& s, size_t max) {
    if (s.empty()) return;
    h.erase(std::remove(h.begin(), h.end(), s), h.end());
    h.insert(h.begin(), s);
    if (h.size() > max) h.resize(max);
}
static int CALLBACK BrowseCB(HWND hwnd, UINT msg, LPARAM, LPARAM data) {
    if (msg == BFFM_INITIALIZED && data) SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}
bool BrowseFolder(HWND owner, const wchar_t* title, std::wstring& folder) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    bi.lpfn = BrowseCB;
    bi.lParam = (LPARAM)folder.c_str();
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t p[MAX_PATH];
    bool ok = SHGetPathFromIDListW(pidl, p) != FALSE;
    CoTaskMemFree(pidl);
    if (ok) folder = p;
    return ok;
}

// ---------------------------------------------------------------------------
// Settings store: Setting.ini next to the executable.
// The INI keeps the registry layout of the original: one [section] per registry key
// ("Settings", "Settings\UserMenu", "Settings\Ext\<ext>", "Recent File List", ...) and the
// same value names. Numbers are decimal, binary values are hex digits, strings are as is
// ('%', CR and LF are written as %25 %0D %0A; in names also '=').
// When Setting.ini does not exist, the original's settings (HKCU\Software\DDS2\Stirling) are
// imported and converted once, and Setting.ini is created from them.
std::wstring CaretKeyName(const std::wstring& path);

namespace {
bool NoCaseEq(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
struct NoCaseLess { bool operator()(const std::wstring& a, const std::wstring& b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; } };

struct IniSection {
    std::vector<std::pair<std::wstring, std::wstring>> items;   // kept in insertion order
    const std::wstring* Find(const std::wstring& name) const {
        for (auto& it : items) if (NoCaseEq(it.first, name)) return &it.second;
        return nullptr;
    }
    void Set(const std::wstring& name, const std::wstring& v) {
        for (auto& it : items) if (NoCaseEq(it.first, name)) { it.second = v; return; }
        items.push_back({ name, v });
    }
    void Erase(const std::wstring& name) {
        items.erase(std::remove_if(items.begin(), items.end(), [&](auto& it) { return NoCaseEq(it.first, name); }), items.end());
    }
};
std::map<std::wstring, IniSection, NoCaseLess> s_ini;
std::wstring s_iniPath;                                     // empty: <exe folder>\Setting.ini
std::wstring s_origKey = L"Software\\DDS2\\Stirling";      // the original's registry key
bool s_saveErrorShown = false;

std::wstring HexOf(const void* p, size_t n) { return ToHexString((const uint8_t*)p, n, false); }
bool HexDecode(const std::wstring& s, std::vector<uint8_t>& out) {
    out.clear();
    if (s.size() % 2) return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        auto nib = [](wchar_t c) { return c >= L'0' && c <= L'9' ? c - L'0' : c >= L'A' && c <= L'F' ? c - L'A' + 10 : c >= L'a' && c <= L'f' ? c - L'a' + 10 : -1; };
        int a = nib(s[i]), b = nib(s[i + 1]);
        if (a < 0 || b < 0) return false;
        out.push_back((uint8_t)(a * 16 + b));
    }
    return true;
}

// Accessor for one section. (The name is kept from the registry version.)
struct RegKey {
    IniSection* sec = nullptr;
    RegKey(const std::wstring& sub, bool write) {
        if (write) sec = &s_ini[sub];
        else { auto it = s_ini.find(sub); if (it != s_ini.end()) sec = &it->second; }
    }
    bool Has(const std::wstring& name) const { return sec && sec->Find(name); }
    int Int(const wchar_t* name, int def) const {
        const std::wstring* v = sec ? sec->Find(name) : nullptr;
        if (!v || v->empty()) return def;
        wchar_t* end = nullptr;
        long long n = wcstoll(v->c_str(), &end, 0);
        return (end && *end == 0) ? (int)(uint32_t)n : def;
    }
    bool Bool(const wchar_t* name, bool def) const { return Int(name, def ? 1 : 0) != 0; }
    std::wstring Str(const wchar_t* name, const std::wstring& def) const {
        const std::wstring* v = sec ? sec->Find(name) : nullptr;
        return v ? *v : def;
    }
    bool Bin(const wchar_t* name, void* p, DWORD size) const {
        std::vector<uint8_t> b;
        const std::wstring* v = sec ? sec->Find(name) : nullptr;
        if (!v || !HexDecode(*v, b) || b.size() != size) return false;
        memcpy(p, b.data(), size);
        return true;
    }
    std::vector<uint8_t> Blob(const wchar_t* name) const {
        std::vector<uint8_t> b;
        const std::wstring* v = sec ? sec->Find(name) : nullptr;
        if (v) HexDecode(*v, b);
        return b;
    }
    void SetInt(const wchar_t* name, int v) { if (sec) sec->Set(name, Fmt(L"%d", v)); }
    void SetBool(const wchar_t* name, bool v) { SetInt(name, v ? 1 : 0); }
    void SetStr(const wchar_t* name, const std::wstring& s) { if (sec) sec->Set(name, s); }
    void SetBin(const wchar_t* name, const void* p, DWORD size) { if (sec) sec->Set(name, HexOf(p, size)); }
    void Delete(const wchar_t* name) { if (sec) sec->Erase(name); }
};

void LoadList(const RegKey& k, const wchar_t* fmt, std::vector<std::wstring>& out, int max) {
    out.clear();
    for (int i = 0; i < max; i++) {
        std::wstring s = k.Str(Fmt(fmt, i).c_str(), L"");
        if (s.empty()) break;
        out.push_back(s);
    }
}
void SaveList(RegKey& k, const wchar_t* fmt, const std::vector<std::wstring>& v, int max) {
    for (int i = 0; i < max; i++) {
        if (i < (int)v.size()) k.SetStr(Fmt(fmt, i).c_str(), v[i]);
        else k.Delete(Fmt(fmt, i).c_str());
    }
}

// ---- Setting.ini read / write ----
std::wstring IniEscape(const std::wstring& s, bool name) {
    std::wstring r;
    for (size_t i = 0; i < s.size(); i++) {
        wchar_t c = s[i];
        bool esc = c == L'%' || c == L'\r' || c == L'\n' ||
                   (name && (c == L'=' || (i == 0 && (c == L';' || c == L'[' || c == L' ' || c == L'\t'))));
        if (esc) r += Fmt(L"%%%02X", (unsigned)c); else r += c;
    }
    return r;
}
std::wstring IniUnescape(const std::wstring& s) {
    std::wstring r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == L'%' && i + 2 < s.size() + 0 && iswxdigit(s[i + 1]) && iswxdigit(s[i + 2])) {
            r += (wchar_t)wcstoul(s.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else r += s[i];
    }
    return r;
}
bool ReadIni(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::string bytes;
    LARGE_INTEGER size{};
    GetFileSizeEx(h, &size);
    bytes.resize((size_t)size.QuadPart);
    DWORD got = 0;
    if (!bytes.empty()) ReadFile(h, &bytes[0], (DWORD)bytes.size(), &got, nullptr);
    CloseHandle(h);
    bytes.resize(got);
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) bytes.erase(0, 3);
    UINT cp = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.c_str(), (int)bytes.size(), nullptr, 0) || bytes.empty() ? CP_UTF8 : CP_ACP;
    int n = MultiByteToWideChar(cp, 0, bytes.c_str(), (int)bytes.size(), nullptr, 0);
    std::wstring text(n, L'\0');
    if (n) MultiByteToWideChar(cp, 0, bytes.c_str(), (int)bytes.size(), &text[0], n);

    s_ini.clear();
    IniSection* cur = nullptr;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t e = text.find(L'\n', pos);
        if (e == std::wstring::npos) e = text.size();
        std::wstring line = text.substr(pos, e - pos);
        pos = e + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        size_t b = line.find_first_not_of(L" \t");
        if (b == std::wstring::npos) continue;
        line.erase(0, b);
        if (line[0] == L';' || line[0] == L'#') continue;
        if (line[0] == L'[') {
            size_t c = line.find(L']');
            cur = &s_ini[line.substr(1, c == std::wstring::npos ? std::wstring::npos : c - 1)];
            continue;
        }
        size_t eq = line.find(L'=');
        if (!cur || eq == std::wstring::npos) continue;
        std::wstring name = line.substr(0, eq);
        while (!name.empty() && (name.back() == L' ' || name.back() == L'\t')) name.pop_back();
        cur->Set(IniUnescape(name), IniUnescape(line.substr(eq + 1)));
    }
    return true;
}
bool WriteIni(const std::wstring& path) {
    std::wstring t =
        L"; StirForge の設定ファイル\r\n"
        L"; このファイルが無いと、起動時にオリジナルの Stirling 1.31 の設定 (レジストリ) を引き継いで作り直します。\r\n"
        L"; 数値は 10 進、バイナリ値は 16 進で記録しています。\r\n";
    for (auto& s : s_ini) {
        if (s.second.items.empty()) continue;
        t += L"\r\n[" + s.first + L"]\r\n";
        for (auto& it : s.second.items) t += IniEscape(it.first, true) + L"=" + IniEscape(it.second, false) + L"\r\n";
    }
    int n = WideCharToMultiByte(CP_UTF8, 0, t.c_str(), (int)t.size(), nullptr, 0, nullptr, nullptr);
    std::string u = "\xEF\xBB\xBF";
    size_t off = u.size();
    u.resize(off + n);
    WideCharToMultiByte(CP_UTF8, 0, t.c_str(), (int)t.size(), &u[off], n, nullptr, nullptr);
    // write to a temporary file first so that a failed write never destroys the settings
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    BOOL ok = WriteFile(h, u.data(), (DWORD)u.size(), &wrote, nullptr) && wrote == u.size();
    CloseHandle(h);
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
std::wstring IniPath() { return s_iniPath.empty() ? ExeDir() + L"\\Setting.ini" : s_iniPath; }
void FlushIni() {
    if (WriteIni(IniPath()) || s_saveErrorShown) return;
    s_saveErrorShown = true;
    MsgBox(nullptr, L"設定を保存できませんでした。\n" + IniPath() + L"\nに書き込めるか確認してください。", MB_OK | MB_ICONEXCLAMATION);
}

// ---- import of the original's registry settings ----
void ReadRegTree(HKEY parent, const std::wstring& sub, const std::wstring& section) {
    HKEY h;
    if (RegOpenKeyExW(parent, sub.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return;
    DWORD nVals = 0, maxName = 0, maxData = 0, nKeys = 0, maxKey = 0;
    RegQueryInfoKeyW(h, nullptr, nullptr, nullptr, &nKeys, &maxKey, nullptr, &nVals, &maxName, &maxData, nullptr, nullptr);
    if (!section.empty()) {
        IniSection& sec = s_ini[section];
        std::vector<wchar_t> name(maxName + 2);
        std::vector<BYTE> data(maxData + 4);
        for (DWORD i = 0; i < nVals; i++) {
            DWORD nl = (DWORD)name.size(), dl = (DWORD)data.size() - 2, type = 0;
            if (RegEnumValueW(h, i, name.data(), &nl, nullptr, &type, data.data(), &dl) != ERROR_SUCCESS) continue;
            std::wstring n(name.data(), nl);
            if (type == REG_DWORD && dl == 4) { DWORD v; memcpy(&v, data.data(), 4); sec.Set(n, Fmt(L"%d", (int)v)); }
            else if (type == REG_SZ || type == REG_EXPAND_SZ) {
                data[dl] = data[dl + 1] = 0;
                sec.Set(n, std::wstring((const wchar_t*)data.data()));
            } else if (type == REG_BINARY) sec.Set(n, HexOf(data.data(), dl));
        }
    }
    std::vector<wchar_t> key(maxKey + 2);
    for (DWORD i = 0; i < nKeys; i++) {
        DWORD kl = (DWORD)key.size();
        if (RegEnumKeyExW(h, i, key.data(), &kl, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) continue;
        std::wstring k(key.data(), kl);
        ReadRegTree(h, k, section.empty() ? k : section + L"\\" + k);
    }
    RegCloseKey(h);
}
// Converts the original's layout to this program's layout.
void ConvertOriginal() {
    RegKey set(L"Settings", true);
    // Extension settings: the original numbers Ext1..ExtNum and keeps the display settings
    // (colors, font, line size, character set ...) per extension; "*" (すべてのファイル) is the
    // default. Here those are the global settings in [Settings] and the list starts at Ext0.
    {
        RegKey ext(L"Settings\\Ext", true);
        int num = ext.Int(L"ExtNum", 0);
        std::vector<std::wstring> names;
        for (int i = 0; i <= num; i++) {
            std::wstring e = ext.Str(Fmt(L"Ext%d", i).c_str(), L"");
            if (!e.empty() && std::find(names.begin(), names.end(), e) == names.end()) names.push_back(e);
        }
        ext.sec->items.clear();
        int out = 0;
        for (auto& e : names) {
            std::wstring secName = L"Settings\\Ext\\" + e;
            auto it = s_ini.find(secName);
            if (e == L"*") {
                if (it != s_ini.end()) {
                    for (auto& v : it->second.items) {
                        if (NoCaseEq(v.first, L"Comment")) continue;
                        if (NoCaseEq(v.first, L"AddressBase")) set.SetInt(L"AddressBase", v.second == L"0" ? 10 : 16);
                        else if (NoCaseEq(v.first, L"Height")) {
                            // オリジナルは DPI 非対応 (96 dpi 相当) なので、同じ見た目の大きさになるよう換算する
                            HDC dc = GetDC(nullptr);
                            int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
                            if (dc) ReleaseDC(nullptr, dc);
                            set.SetInt(L"Height", MulDiv(_wtoi(v.second.c_str()), dpi, 96));
                        }
                        else set.SetStr(v.first.c_str(), v.second);
                    }
                    s_ini.erase(it);
                }
                continue;
            }
            if (it == s_ini.end()) continue;
            ext.SetStr(Fmt(L"Ext%d", out++).c_str(), e);
        }
        ext.SetInt(L"ExtNum", out);
    }
    // Search / replace history: the original keeps [hex flag][length][bytes] per entry
    // (flag 1 = text in Shift_JIS, 0 = hex bytes) in "History".
    {
        auto it = s_ini.find(L"History");
        if (it != s_ini.end()) {
            RegKey hist(L"History", false);
            for (const wchar_t* kind : { L"Search", L"Replace" }) {
                int outN = 0;
                for (int i = 0; i < 16; i++) {
                    std::vector<uint8_t> b = hist.Blob(Fmt(L"%s%d", kind, i).c_str());
                    if (b.size() < 2) continue;
                    size_t len = std::min<size_t>(b[1], b.size() - 2);
                    std::wstring text;
                    if (b[0]) {
                        int n = MultiByteToWideChar(932, 0, (const char*)&b[2], (int)len, nullptr, 0);
                        text.resize(n);
                        if (n) MultiByteToWideChar(932, 0, (const char*)&b[2], (int)len, &text[0], n);
                    } else text = ToHexString(&b[2], len, true);
                    if (text.empty()) continue;
                    if (outN == 0) set.SetBool(wcscmp(kind, L"Search") == 0 ? L"SearchHex" : L"ReplaceHex", b[0] == 0);
                    set.SetStr(Fmt(L"%s%d", kind, outN++).c_str(), text);
                }
            }
            s_ini.erase(L"History");
        }
    }
    // Structure edit bar position: the original's radio buttons are 0: 上 1: 下 2: フローティング;
    // here 1 means top (floating is not supported and becomes bottom)
    if (set.Has(L"StructEditPlacement")) set.SetInt(L"StructEditPlacement", set.Int(L"StructEditPlacement", 1) == 0 ? 1 : 0);
    // The original shows the bit image as a floating window unless it is dockable
    if (set.Has(L"DockingBitImage") && !set.Bool(L"DockingBitImage", true)) set.SetBool(L"BitImageDocked", false);
    // BGREP file type: a single string in the original, a history list here
    {
        std::wstring t = set.Str(L"BgrepType", L"");
        set.Delete(L"BgrepType");
        if (!t.empty()) set.SetStr(L"BgrepType0", t);
    }
    // Recent files: the original stores the caret address of each file next to it
    {
        RegKey mru(L"Recent File List", true);
        RegKey caret(L"Settings\\Caret", true);
        for (int i = 1; i <= 16; i++) {
            std::wstring f = mru.Str(Fmt(L"File%d", i).c_str(), L"");
            int a = mru.Int(Fmt(L"Address%d", i).c_str(), 0);
            mru.Delete(Fmt(L"Address%d", i).c_str());
            if (!f.empty() && a > 0) caret.SetStr(CaretKeyName(f).c_str(), Fmt(L"%X", (unsigned)a));
        }
    }
}
} // namespace

// For the tests: use another INI file / another registry key as "the original"
void SetSettingsLocation(const std::wstring& iniPath, const std::wstring& originalRegKey) {
    s_iniPath = iniPath;
    if (!originalRegKey.empty()) s_origKey = originalRegKey;
}
std::wstring SettingsFilePath() { return IniPath(); }

void DefaultColors(ColorPair* c, bool dark) {
    if (!dark) {
        c[CK_HEADER]  = { RGB(0, 0, 0), RGB(192, 192, 192) };
        c[CK_ADDRESS] = { RGB(0, 0, 128), RGB(224, 224, 224) };
        c[CK_DATA]    = { RGB(0, 0, 0), RGB(255, 255, 255) };
        c[CK_MARK1]   = { RGB(255, 255, 255), RGB(255, 0, 0) };
        c[CK_MARK2]   = { RGB(255, 255, 255), RGB(0, 128, 0) };
        c[CK_MARK3]   = { RGB(255, 255, 255), RGB(0, 0, 255) };
        c[CK_COMPARE] = { RGB(255, 0, 0), RGB(255, 255, 192) };
        c[CK_STRUCT]  = { RGB(0, 0, 0), RGB(204, 232, 255) };
        c[CK_HILITE]  = { RGB(0, 0, 255), RGB(255, 255, 255) };
        return;
    }
    // ダークモード: 暗い背景に明るい文字。マーク・比較結果などは見分けやすい落ち着いた色にする
    c[CK_HEADER]  = { RGB(200, 200, 200), RGB(51, 51, 55) };
    c[CK_ADDRESS] = { RGB(120, 175, 255), RGB(37, 37, 40) };
    c[CK_DATA]    = { RGB(214, 214, 214), RGB(30, 30, 30) };
    c[CK_MARK1]   = { RGB(255, 255, 255), RGB(176, 48, 48) };
    c[CK_MARK2]   = { RGB(255, 255, 255), RGB(36, 122, 58) };
    c[CK_MARK3]   = { RGB(255, 255, 255), RGB(48, 88, 190) };
    c[CK_COMPARE] = { RGB(255, 128, 128), RGB(72, 62, 24) };
    c[CK_STRUCT]  = { RGB(214, 214, 214), RGB(36, 48, 62) };
    c[CK_HILITE]  = { RGB(100, 180, 255), RGB(30, 30, 30) };
}

void ResetColorsAndFont(Settings& s) {
    DefaultColors(s.colors, s.darkMode);
    LOGFONTW lf{};
    HDC dc = GetDC(nullptr);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    lf.lfHeight = -MulDiv(10, dpi, 72);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = SHIFTJIS_CHARSET;
    lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    wcscpy_s(lf.lfFaceName, L"ＭＳ ゴシック");
    s.font = lf;
}

static const wchar_t* kColorNames[CK_COUNT][2] = {
    { L"HeaderText", L"HeaderBack" }, { L"AddressText", L"AddressBack" }, { L"DataText", L"DataBack" },
    { L"Mark1Text", L"Mark1Back" }, { L"Mark2Text", L"Mark2Back" }, { L"Mark3Text", L"Mark3Back" },
    { L"CompareResultText", L"CompareResultBack" }, { L"StructEditText", L"StructEditBack" },
    { L"HighlightText", L"HighlightBack" },
};

void LoadSettings() {
    Settings& s = g_set;
    ResetColorsAndFont(s);
    // Setting.ini があればそれを、無ければオリジナルの設定 (レジストリ) を読み込んで変換する
    bool imported = false;
    if (!ReadIni(IniPath())) {
        s_ini.clear();
        ReadRegTree(HKEY_CURRENT_USER, s_origKey, L"");
        ConvertOriginal();
        imported = true;
    }
    RegKey k(L"Settings", false);
    // 配色: オリジナルと同じ名前の値がライト用、先頭に Dark が付いた値がダークモード用
    {
        ColorPair light[CK_COUNT], dark[CK_COUNT];
        DefaultColors(light, false);
        DefaultColors(dark, true);
        for (int i = 0; i < CK_COUNT; i++) {
            light[i].text = (COLORREF)k.Int(kColorNames[i][0], (int)light[i].text);
            light[i].back = (COLORREF)k.Int(kColorNames[i][1], (int)light[i].back);
            dark[i].text = (COLORREF)k.Int((std::wstring(L"Dark") + kColorNames[i][0]).c_str(), (int)dark[i].text);
            dark[i].back = (COLORREF)k.Int((std::wstring(L"Dark") + kColorNames[i][1]).c_str(), (int)dark[i].back);
        }
        s.darkMode = k.Bool(L"DarkMode", false);
        int iconWidth = k.Int(L"ToolbarIconWidth", 24);
        s.toolbarIconWidth = (iconWidth == 16 || iconWidth == 32) ? iconWidth : 24;
        s.hwRender = k.Bool(L"HardwareRendering", true);
        memcpy(s.colors, s.darkMode ? dark : light, sizeof(s.colors));
        memcpy(s.altColors, s.darkMode ? light : dark, sizeof(s.altColors));
    }
    s.font.lfHeight = k.Int(L"Height", s.font.lfHeight);
    s.font.lfWeight = k.Int(L"Weight", s.font.lfWeight);
    s.font.lfItalic = (BYTE)k.Int(L"Italic", s.font.lfItalic);
    s.font.lfCharSet = (BYTE)k.Int(L"CharSet", s.font.lfCharSet);
    wcscpy_s(s.font.lfFaceName, k.Str(L"FaceName", s.font.lfFaceName).c_str());

    s.lineSize = std::clamp(k.Int(L"LineSize", 16), 1, 256);
    s.scrollAddress = k.Bool(L"ScrollAddress", false);
    s.disableOpen = k.Bool(L"DisableOpen", false);
    s.insertOpen = k.Bool(L"InsertOpen", false);
    s.charOpen = k.Bool(L"CharOpen", false);
    s.charset = std::clamp(k.Int(L"CharcterSet", CS_SJIS), 0, CS_COUNT - 1);
    s.addressBase = k.Int(L"AddressBase", 16) == 10 ? 10 : 16;
    s.byteOrder = k.Int(L"ByteOrder", BO_LITTLE) ? BO_BIG : BO_LITTLE;

    s.scrollLines = std::clamp(k.Int(L"ScrollLines", 3), 1, 100);
    s.overwritePaste = k.Bool(L"OverwritePaste", true);
    s.searchFailMessage = k.Bool(L"SearchFailMessage", true);
    s.enableEscMenu = k.Bool(L"EnableEscapeMenu", false);
    s.escCancelSelect = k.Bool(L"EscCancelSelect", true);
    s.clearSelect = k.Bool(L"ClearSelect", false);
    s.clearUndo = k.Bool(L"ClearUndo", false);
    s.showSubCaret = k.Bool(L"ShowSubCaret", true);
    s.selectBoth = k.Bool(L"SelectBoth", true);
    s.realTimeImage = k.Bool(L"RealTimeImage", true);
    s.twoStrokeTimeout = std::clamp(k.Int(L"2StrokeTimeOut", 2), 0, 10);

    // キーアサイン: 512 byte binary "KeyAssign" (same layout as the original)
    KeyTableDefault(s.keyTable);
    {
        uint16_t t[KEYTABLE_SIZE];
        if (k.Bin(L"KeyAssign", t, sizeof(t))) {
            if (KeyTableValid(t)) { KeyTableDropRemoved(t); memcpy(s.keyTable, t, sizeof(t)); }
            else if (MsgBox(nullptr, L"キーアサインテーブルが不正です\nキーアサインテーブルを初期化して起動しますか", MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
                ExitProcess(0);
        }
    }
    // ユーザーメニュー: Settings\UserMenu\Menu1..Menu15 (DWORD arrays)
    {
        RegKey ku(L"Settings\\UserMenu", false);
        bool bad = false;
        for (int i = 0; i < USERMENU_COUNT; i++) {
            s.userMenus[i].clear();
            if (!ku.Has(Fmt(L"Menu%d", i + 1))) {
                if (i == UM_CONTEXT) UserMenuDefaultContext(s.userMenus[i]);
                continue;
            }
            std::vector<uint8_t> b = ku.Blob(Fmt(L"Menu%d", i + 1).c_str());
            for (size_t j = 0; j + 4 <= b.size(); j += 4) {
                uint32_t v; memcpy(&v, &b[j], 4);
                if (!UserMenuItemValid(v)) { bad = true; v = 0; }
                s.userMenus[i].push_back(v);
            }
            UserMenuDropRemoved(s.userMenus[i]);
        }
        if (bad) MsgBox(nullptr, L"ユーザーメニューの設定に誤りがあります。不正項目をセパレータに置き換えます。", MB_OK | MB_ICONEXCLAMATION);
    }
    // ツールバー / ステータスバー: DWORD arrays "ToolBar" / "StatusBar" (same format as the original)
    {
        auto readList = [&](const wchar_t* name, std::vector<uint32_t>& out, std::vector<uint32_t> (*def)(),
                            bool (*valid)(const std::vector<uint32_t>&), const wchar_t* msg) {
            out = def();
            if (!k.Has(name)) return;
            std::vector<uint8_t> b = k.Blob(name);
            std::vector<uint32_t> v(b.size() / 4);
            if (!v.empty()) memcpy(v.data(), b.data(), v.size() * 4);
            if (wcscmp(name, L"ToolBar") == 0) ToolBarDropRemoved(v);
            if (b.size() % 4 == 0 && valid(v)) out = v;
            else if (MsgBox(nullptr, msg, MB_OKCANCEL | MB_ICONSTOP) != IDOK) ExitProcess(0);
        };
        readList(L"ToolBar", s.toolBar, ToolBarDefault, ToolBarValid,
            L"ツールバーの設定に不正な値があります\nツールバーを初期化して起動しますか");
        readList(L"StatusBar", s.statusBar, StatusBarDefault, StatusBarValid,
            L"ステータスバーの設定に不正な値があります\nステータスバーを初期化して起動しますか");
        if (s.statusBar.empty()) s.statusBar.push_back(0);
    }

    s.mruNum = std::clamp(k.Int(L"MRUNum", 8), 0, 16);
    s.restoreCaret = k.Bool(L"RestoreCaret", false);
    s.autoSetSEAddress = k.Bool(L"AutoSetSEAddress", false);
    s.alwaysEditNew = k.Bool(L"AlwaysEditNewDocument", true);
    s.autoInsert = k.Bool(L"AutoInsert", true);
    s.dynamicMark = k.Bool(L"DynamicMark", true);

    s.backup = k.Bool(L"Backup", false);
    s.backupGen = std::clamp(k.Int(L"BackupGeneration", 1), 1, 9);
    s.useBackupFolder = k.Bool(L"UseBackupFolder", false);
    s.backupFolder = k.Str(L"BackupFolder", L"");
    s.exclusive = std::clamp(k.Int(L"Exclusive", 0), 0, 2);
    s.openLinkFile = k.Bool(L"OpenLinkFile", false);
    s.openInRunning = k.Bool(L"OpenInRunningInstance", true);
    s.useHomeFolder = k.Bool(L"UseHomeFolder", false);
    s.homeFolder = k.Str(L"HomeFolder", L"");

    s.placementMode = std::clamp(k.Int(L"WindowPlacement", 1), 0, 3);
    s.windowRect.left = k.Int(L"WindowLeft", CW_USEDEFAULT);
    s.windowRect.top = k.Int(L"WindowTop", CW_USEDEFAULT);
    s.windowRect.right = k.Int(L"WindowRight", 0);
    s.windowRect.bottom = k.Int(L"WindowBottom", 0);
    s.windowMaximized = k.Bool(L"WindowMaximized", false);
    s.maximizeDoc = k.Bool(L"MaximizeDocument", false);
    s.fullPath = k.Bool(L"FullPath", true);
    s.showToolBar = k.Bool(L"ShowToolBar", true);
    s.showStatusBar = k.Bool(L"ShowStatusBar", true);
    s.structBarTop = k.Int(L"StructEditPlacement", 0) == 1;
    s.showOutput = k.Bool(L"ShowOutput", false);
    s.showBitImage = k.Bool(L"ShowBitImage", false);
    int depth = k.Int(L"BitImageDepth", 1);
    s.bitImageDepth = depth == 2 || depth == 4 || depth == 8 ? depth : 1;
    s.reflectBitImage = k.Bool(L"ReflectBitImage", false);
    s.dockBitImage = k.Bool(L"DockingBitImage", true);
    s.bitImageDocked = k.Bool(L"BitImageDocked", true);
    s.bitImageSide = k.Int(L"BitImageDockSide", 1) ? 1 : 0;
    s.bitImageFloat.left = k.Int(L"BitImageFloatLeft", 0);
    s.bitImageFloat.top = k.Int(L"BitImageFloatTop", 0);
    s.bitImageFloat.right = k.Int(L"BitImageFloatRight", 0);
    s.bitImageFloat.bottom = k.Int(L"BitImageFloatBottom", 0);
    s.structStatus = std::clamp(k.Int(L"StructEditStatusPlacement", 1), 0, 2);
    s.keepItemRatio = k.Bool(L"SaveItemRatio", false);
    s.structColWidths.clear();
    {
        std::wstring w = k.Str(L"StructItemWidths", L"");
        for (size_t p = 0; p < w.size();) {
            size_t c = w.find(L',', p);
            if (c == std::wstring::npos) c = w.size();
            int v = _wtoi(w.substr(p, c - p).c_str());
            s.structColWidths.push_back(std::clamp(v, 8, 2000));
            p = c + 1;
        }
        if (s.structColWidths.size() != 4) s.structColWidths.clear();
    }
    s.hiliteCodes = k.Blob(L"HighlightCodes");

    LoadList(k, L"Search%d", s.searchHist, 16);
    LoadList(k, L"Replace%d", s.replaceHist, 16);
    LoadList(k, L"Execute%d", s.execHist, 16);
    LoadList(k, L"BgrepType%d", s.bgrepTypeHist, 16);
    s.searchHexMode = k.Bool(L"SearchHex", true);
    s.replaceHexMode = k.Bool(L"ReplaceHex", true);
    s.bgrepCharset = std::clamp(k.Int(L"BgrepCharset", CS_SJIS), 0, CS_COUNT - 1);
    s.bgrepFolder = k.Str(L"BgrepFolder", L"");
    s.bgrepSub = k.Bool(L"SearchSubFolder", true);
    s.bgrepExceptSys = k.Bool(L"ExceptSystemFile", true);

    // per extension settings: Settings\Ext (ExtNum, Ext%d) + Settings\Ext\<ext>
    s.ext.clear();
    RegKey ke(L"Settings\\Ext", false);
    int n = ke.Int(L"ExtNum", 0);
    for (int i = 0; i < n; i++) {
        std::wstring e = ke.Str(Fmt(L"Ext%d", i).c_str(), L"");
        if (e.empty()) continue;
        RegKey kx(L"Settings\\Ext\\" + e, false);
        ExtSetting x;
        x.comment = kx.Str(L"Comment", L"");
        x.lineSize = std::clamp(kx.Int(L"LineSize", 16), 1, 256);
        x.disableOpen = kx.Bool(L"DisableOpen", false);
        x.insertOpen = kx.Bool(L"InsertOpen", false);
        x.charOpen = kx.Bool(L"CharOpen", false);
        x.charset = std::clamp(kx.Int(L"CharcterSet", CS_SJIS), 0, CS_COUNT - 1);
        x.byteOrder = kx.Int(L"ByteOrder", 0) ? BO_BIG : BO_LITTLE;
        s.ext[ToLower(e)] = x;
    }

    // MFC-compatible MRU list
    RegKey km(L"Recent File List", false);
    s.mru.clear();
    for (int i = 1; i <= 16; i++) {
        std::wstring f = km.Str(Fmt(L"File%d", i).c_str(), L"");
        if (!f.empty()) s.mru.push_back(f);
    }
    if (imported) SaveSettings();       // 以降は Setting.ini を使う
}

void SaveSettings() {
    Settings& s = g_set;
    // キャレット位置の記憶以外は毎回作り直す（オリジナルから引き継いだ未使用の値は残さない）
    for (auto it = s_ini.begin(); it != s_ini.end();) {
        if (NoCaseEq(it->first, L"Settings\\Caret")) ++it; else it = s_ini.erase(it);
    }
    RegKey k(L"Settings", true);
    {
        const ColorPair* light = s.darkMode ? s.altColors : s.colors;
        const ColorPair* dark = s.darkMode ? s.colors : s.altColors;
        for (int i = 0; i < CK_COUNT; i++) {
            k.SetInt(kColorNames[i][0], (int)light[i].text);
            k.SetInt(kColorNames[i][1], (int)light[i].back);
        }
        k.SetBool(L"DarkMode", s.darkMode);
        k.SetInt(L"ToolbarIconWidth", s.toolbarIconWidth);
        k.SetBool(L"HardwareRendering", s.hwRender);
        for (int i = 0; i < CK_COUNT; i++) {
            k.SetInt((std::wstring(L"Dark") + kColorNames[i][0]).c_str(), (int)dark[i].text);
            k.SetInt((std::wstring(L"Dark") + kColorNames[i][1]).c_str(), (int)dark[i].back);
        }
    }
    k.SetInt(L"Height", s.font.lfHeight);
    k.SetInt(L"Weight", s.font.lfWeight);
    k.SetInt(L"Italic", s.font.lfItalic);
    k.SetInt(L"CharSet", s.font.lfCharSet);
    k.SetStr(L"FaceName", s.font.lfFaceName);
    k.SetInt(L"LineSize", s.lineSize);
    k.SetBool(L"ScrollAddress", s.scrollAddress);
    k.SetBool(L"DisableOpen", s.disableOpen);
    k.SetBool(L"InsertOpen", s.insertOpen);
    k.SetBool(L"CharOpen", s.charOpen);
    k.SetInt(L"CharcterSet", s.charset);
    k.SetInt(L"AddressBase", s.addressBase);
    k.SetInt(L"ByteOrder", s.byteOrder);
    k.SetInt(L"ScrollLines", s.scrollLines);
    k.SetBool(L"OverwritePaste", s.overwritePaste);
    k.SetBool(L"SearchFailMessage", s.searchFailMessage);
    k.SetBool(L"EnableEscapeMenu", s.enableEscMenu);
    k.SetBool(L"EscCancelSelect", s.escCancelSelect);
    k.SetBool(L"ClearSelect", s.clearSelect);
    k.SetBool(L"ClearUndo", s.clearUndo);
    k.SetBool(L"ShowSubCaret", s.showSubCaret);
    k.SetBool(L"SelectBoth", s.selectBoth);
    k.SetBool(L"RealTimeImage", s.realTimeImage);
    k.SetInt(L"2StrokeTimeOut", s.twoStrokeTimeout);
    k.SetBin(L"KeyAssign", s.keyTable, sizeof(s.keyTable));
    k.SetBin(L"ToolBar", s.toolBar.data(), (DWORD)(s.toolBar.size() * 4));
    k.SetBin(L"StatusBar", s.statusBar.data(), (DWORD)(s.statusBar.size() * 4));
    {
        RegKey ku(L"Settings\\UserMenu", true);
        for (int i = 0; i < USERMENU_COUNT; i++)
            ku.SetBin(Fmt(L"Menu%d", i + 1).c_str(), s.userMenus[i].data(), (DWORD)(s.userMenus[i].size() * 4));
    }
    k.SetInt(L"MRUNum", s.mruNum);
    k.SetBool(L"RestoreCaret", s.restoreCaret);
    k.SetBool(L"AutoSetSEAddress", s.autoSetSEAddress);
    k.SetBool(L"AlwaysEditNewDocument", s.alwaysEditNew);
    k.SetBool(L"AutoInsert", s.autoInsert);
    k.SetBool(L"DynamicMark", s.dynamicMark);
    k.SetBool(L"Backup", s.backup);
    k.SetInt(L"BackupGeneration", s.backupGen);
    k.SetBool(L"UseBackupFolder", s.useBackupFolder);
    k.SetStr(L"BackupFolder", s.backupFolder);
    k.SetInt(L"Exclusive", s.exclusive);
    k.SetBool(L"OpenLinkFile", s.openLinkFile);
    k.SetBool(L"OpenInRunningInstance", s.openInRunning);
    k.SetBool(L"UseHomeFolder", s.useHomeFolder);
    k.SetStr(L"HomeFolder", s.homeFolder);
    k.SetInt(L"WindowPlacement", s.placementMode);
    k.SetInt(L"WindowLeft", s.windowRect.left);
    k.SetInt(L"WindowTop", s.windowRect.top);
    k.SetInt(L"WindowRight", s.windowRect.right);
    k.SetInt(L"WindowBottom", s.windowRect.bottom);
    k.SetBool(L"WindowMaximized", s.windowMaximized);
    k.SetBool(L"MaximizeDocument", s.maximizeDoc);
    k.SetBool(L"FullPath", s.fullPath);
    k.SetBool(L"ShowToolBar", s.showToolBar);
    k.SetBool(L"ShowStatusBar", s.showStatusBar);
    k.SetInt(L"StructEditPlacement", s.structBarTop ? 1 : 0);
    k.SetBool(L"ShowOutput", s.showOutput);
    k.SetBool(L"ShowBitImage", s.showBitImage);
    k.SetInt(L"BitImageDepth", s.bitImageDepth);
    k.SetBool(L"ReflectBitImage", s.reflectBitImage);
    k.SetBool(L"DockingBitImage", s.dockBitImage);
    k.SetBool(L"BitImageDocked", s.bitImageDocked);
    k.SetInt(L"BitImageDockSide", s.bitImageSide);
    k.SetInt(L"BitImageFloatLeft", s.bitImageFloat.left);
    k.SetInt(L"BitImageFloatTop", s.bitImageFloat.top);
    k.SetInt(L"BitImageFloatRight", s.bitImageFloat.right);
    k.SetInt(L"BitImageFloatBottom", s.bitImageFloat.bottom);
    k.SetInt(L"StructEditStatusPlacement", s.structStatus);
    k.SetBool(L"SaveItemRatio", s.keepItemRatio);
    {
        std::wstring w;
        for (int v : s.structColWidths) w += (w.empty() ? L"" : L",") + std::to_wstring(v);
        k.SetStr(L"StructItemWidths", w);
    }
    k.SetBin(L"HighlightCodes", s.hiliteCodes.data(), (DWORD)s.hiliteCodes.size());
    SaveList(k, L"Search%d", s.searchHist, 16);
    SaveList(k, L"Replace%d", s.replaceHist, 16);
    SaveList(k, L"Execute%d", s.execHist, 16);
    SaveList(k, L"BgrepType%d", s.bgrepTypeHist, 16);
    k.SetBool(L"SearchHex", s.searchHexMode);
    k.SetBool(L"ReplaceHex", s.replaceHexMode);
    k.SetInt(L"BgrepCharset", s.bgrepCharset);
    k.SetStr(L"BgrepFolder", s.bgrepFolder);
    k.SetBool(L"SearchSubFolder", s.bgrepSub);
    k.SetBool(L"ExceptSystemFile", s.bgrepExceptSys);

    RegKey ke(L"Settings\\Ext", true);
    ke.SetInt(L"ExtNum", (int)s.ext.size());
    int i = 0;
    for (auto& e : s.ext) {
        ke.SetStr(Fmt(L"Ext%d", i++).c_str(), e.first);
        RegKey kx(L"Settings\\Ext\\" + e.first, true);
        kx.SetStr(L"Comment", e.second.comment);
        kx.SetInt(L"LineSize", e.second.lineSize);
        kx.SetBool(L"DisableOpen", e.second.disableOpen);
        kx.SetBool(L"InsertOpen", e.second.insertOpen);
        kx.SetBool(L"CharOpen", e.second.charOpen);
        kx.SetInt(L"CharcterSet", e.second.charset);
        kx.SetInt(L"ByteOrder", e.second.byteOrder);
    }

    RegKey km(L"Recent File List", true);
    for (int j = 1; j <= 16; j++) {
        if (j <= (int)s.mru.size()) km.SetStr(Fmt(L"File%d", j).c_str(), s.mru[j - 1]);
    }
    FlushIni();
}

// Caret position memory (キャレット位置の自動復元)
std::wstring CaretKeyName(const std::wstring& path) {
    std::wstring k = ToLower(path);
    for (auto& c : k) if (c == L'\\') c = L'/';
    return k;
}
bool LoadCaretMemory(const std::wstring& path, uint64_t& addr) {
    RegKey k(L"Settings\\Caret", false);
    std::wstring v = k.Str(CaretKeyName(path).c_str(), L"");
    return !v.empty() && ParseNumber(v, 16, addr);
}
void SaveCaretMemory(const std::wstring& path, uint64_t addr) {
    RegKey k(L"Settings\\Caret", true);
    k.SetStr(CaretKeyName(path).c_str(), Fmt(L"%llX", (unsigned long long)addr));
    FlushIni();
}
