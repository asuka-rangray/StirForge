// Character-set conversion.
// EBCDIC / EBCDIK の変換表は tools\MakeEbcdicTables.ps1 が標準コードページ (37 と 20290) から生成する。
#include "App.h"
#include "EbcdicTables.inc"

const wchar_t* CharsetName(int cs) {
    static const wchar_t* n[] = { L"ASCII", L"SHIFT_JIS", L"EUC", L"Unicode", L"EBCDIC", L"EBCDIK", L"UTF-8" };
    return (cs >= 0 && cs < CS_COUNT) ? n[cs] : L"?";
}

// True when the character is drawn full-width (two cells) in a Japanese fixed-pitch font.
bool IsWideChar(wchar_t c) {
    if (c < 0x80) return false;
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF) || (c >= 0xAC00 && c <= 0xD7A3) ||
        (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFF60) ||
        (c >= 0xFFE0 && c <= 0xFFE6)) return true;
    // symbols that cp932 has as double-byte characters (○, ★, ←, Greek, Cyrillic ...) are full-width too
    char mb[4];
    BOOL bad = FALSE;
    return WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, &c, 1, mb, 4, nullptr, &bad) == 2 && !bad;
}

// Decodes one UTF-8 sequence. Returns its length (1 for an invalid byte) and the code point,
// or 0xFFFFFFFF when invalid. Overlong forms, surrogates and values above U+10FFFF are invalid.
static int DecodeUtf8(const uint8_t* p, size_t avail, uint32_t& cp) {
    cp = 0xFFFFFFFF;
    uint8_t b = p[0];
    if (b < 0x80) { cp = b; return 1; }
    int len; uint32_t v, min;
    if (b >= 0xC2 && b <= 0xDF) { len = 2; v = b & 0x1F; min = 0x80; }
    else if (b >= 0xE0 && b <= 0xEF) { len = 3; v = b & 0x0F; min = 0x800; }
    else if (b >= 0xF0 && b <= 0xF4) { len = 4; v = b & 0x07; min = 0x10000; }
    else return 1;
    if (avail < (size_t)len) return 1;
    for (int i = 1; i < len; i++) {
        if ((p[i] & 0xC0) != 0x80) return 1;
        v = (v << 6) | (p[i] & 0x3F);
    }
    if (v < min || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return 1;
    cp = v;
    return len;
}

static void JisToSjis(uint8_t& h, uint8_t& l) {
    if (h & 1) l += (l <= 0x5F) ? 0x1F : 0x20; else l += 0x7E;
    h = (uint8_t)(((h + 1) >> 1) + (h <= 0x5E ? 0x70 : 0xB0));
}
static void SjisToJis(uint8_t& h, uint8_t& l) {
    if (h <= 0x9F) h -= 0x71; else h -= 0xB1;
    h = (uint8_t)(h * 2 + 1);
    if (l > 0x7F) l--;
    if (l >= 0x9E) { l -= 0x7D; h++; } else l -= 0x1F;
}

static wchar_t Cp932ToWide(const char* p, int n) {
    wchar_t w[2] = {};
    int r = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, p, n, w, 2);
    return r == 1 ? w[0] : 0;
}

// True for code points drawn full-width (two cells). Everything outside the BMP (emoji, CJK
// extension B...) is two cells; in the BMP the emoji-like symbol blocks are too.
bool IsWideCodePoint(uint32_t cp) {
    if (cp >= 0x10000) return true;
    if ((cp >= 0x2300 && cp <= 0x23FF) || (cp >= 0x2600 && cp <= 0x27BF) || (cp >= 0x2B00 && cp <= 0x2BFF)) return true;
    return IsWideChar((wchar_t)cp);
}

// Joiners and selectors inside emoji sequences: valid characters that have no glyph of their own.
bool IsInvisibleCodePoint(uint32_t cp) {
    return cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xE0020 && cp <= 0xE007F) ||
           (cp >= 0xE0100 && cp <= 0xE01EF);
}

std::wstring CodePointToString(uint32_t cp) {
    if (cp < 0x10000) return std::wstring(1, (wchar_t)cp);
    cp -= 0x10000;
    wchar_t s[2] = { (wchar_t)(0xD800 + (cp >> 10)), (wchar_t)(0xDC00 + (cp & 0x3FF)) };
    return std::wstring(s, 2);
}

static bool PrintableCodePoint(uint32_t cp) {
    return cp >= 0x20 && cp != 0x7F && !(cp >= 0x80 && cp < 0xA0) && cp != 0xFEFF &&
           !(cp >= 0xD800 && cp <= 0xDFFF) && (cp & 0xFFFE) != 0xFFFE && cp <= 0x10FFFF;
}

int DecodeCodePoint(const uint8_t* p, size_t avail, int cs, int bo, uint32_t& cp, bool& wide) {
    cp = 0; wide = false;
    if (avail == 0) return 1;
    uint8_t b = p[0];
    switch (cs) {
    case CS_ASCII:
        if (b >= 0x20 && b < 0x7F) cp = b;
        return 1;
    case CS_SJIS:
        if (b >= 0x20 && b < 0x7F) { cp = b; return 1; }
        if (b >= 0xA1 && b <= 0xDF) { char c = (char)b; cp = Cp932ToWide(&c, 1); return 1; }
        if (IsSjisLead(b) && avail >= 2 && IsSjisTrail(p[1])) {
            char c[2] = { (char)b, (char)p[1] };
            cp = Cp932ToWide(c, 2); wide = true;
            return 2;
        }
        return 1;
    case CS_EUC:
        if (b >= 0x20 && b < 0x7F) { cp = b; return 1; }
        if (b == 0x8E && avail >= 2 && p[1] >= 0xA1 && p[1] <= 0xDF) {
            char c = (char)p[1]; cp = Cp932ToWide(&c, 1); return 2;
        }
        if (IsEucByte(b) && avail >= 2 && IsEucByte(p[1])) {
            uint8_t h = b & 0x7F, l = p[1] & 0x7F;
            JisToSjis(h, l);
            char c[2] = { (char)h, (char)l };
            cp = Cp932ToWide(c, 2); wide = true;
            return 2;
        }
        return 1;
    case CS_UNICODE: {
        if (avail < 2) return 1;
        auto unit = [&](const uint8_t* q) { return bo == BO_BIG ? (uint32_t)((q[0] << 8) | q[1]) : (uint32_t)((q[1] << 8) | q[0]); };
        uint32_t w = unit(p);
        wide = true;
        if (w >= 0xD800 && w <= 0xDBFF && avail >= 4) {
            // surrogate pair (emoji etc.): one character of 4 bytes
            uint32_t lo = unit(p + 2);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                uint32_t v = 0x10000 + ((w - 0xD800) << 10) + (lo - 0xDC00);
                if (PrintableCodePoint(v)) cp = v;
                return 4;
            }
        }
        if (PrintableCodePoint(w)) cp = w;
        return 2;
    }
    case CS_EBCDIC: {
        uint8_t a = kEbcdicToAscii[b];
        if (a >= 0x20 && a < 0x7F) cp = a;
        return 1;
    }
    case CS_EBCDIK: {
        uint8_t a = kEbcdikToJis8[b];
        if (a >= 0x20 && a < 0x7F) cp = a;
        else if (a >= 0xA1 && a <= 0xDF) { char c = (char)a; cp = Cp932ToWide(&c, 1); }
        return 1;
    }
    case CS_UTF8: {
        uint32_t v;
        int len = DecodeUtf8(p, avail, v);
        // Control characters and the BOM show as '.'; emoji and other characters outside the BMP
        // are shown too (drawn two cells wide).
        if (v != 0xFFFFFFFF && PrintableCodePoint(v)) { cp = v; wide = IsWideCodePoint(v); }
        return len;
    }
    }
    return 1;
}

int DecodeChar(const uint8_t* p, size_t avail, int cs, int bo, bool, wchar_t& ch, bool& wide) {
    uint32_t cp;
    int len = DecodeCodePoint(p, avail, cs, bo, cp, wide);
    ch = cp < 0x10000 ? (wchar_t)cp : 0;   // single UTF-16 unit only
    return len;
}

std::vector<uint8_t> EncodeString(const std::wstring& s, int cs, int bo) {
    std::vector<uint8_t> out;
    if (s.empty()) return out;
    if (cs == CS_UNICODE) {
        for (wchar_t w : s) {
            if (bo == BO_BIG) { out.push_back((uint8_t)(w >> 8)); out.push_back((uint8_t)w); }
            else { out.push_back((uint8_t)w); out.push_back((uint8_t)(w >> 8)); }
        }
        return out;
    }
    if (cs == CS_UTF8) {
        int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
        out.resize(n);
        WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), (char*)out.data(), n, nullptr, nullptr);
        return out;
    }
    int n = WideCharToMultiByte(932, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string mb(n, 0);
    WideCharToMultiByte(932, 0, s.c_str(), (int)s.size(), &mb[0], n, nullptr, nullptr);
    for (size_t i = 0; i < mb.size(); i++) {
        uint8_t b = (uint8_t)mb[i];
        switch (cs) {
        case CS_ASCII:
        case CS_SJIS:
            out.push_back(b);
            break;
        case CS_EUC:
            if (IsSjisLead(b) && i + 1 < mb.size()) {
                uint8_t h = b, l = (uint8_t)mb[++i];
                SjisToJis(h, l);
                out.push_back(h | 0x80); out.push_back(l | 0x80);
            } else if (b >= 0xA1 && b <= 0xDF) {
                out.push_back(0x8E); out.push_back(b);
            } else out.push_back(b);
            break;
        case CS_EBCDIC:
            if (IsSjisLead(b) && i + 1 < mb.size()) { i++; out.push_back(0x6F); }
            else out.push_back(kAsciiToEbcdic[b] ? kAsciiToEbcdic[b] : (b == 0 ? 0 : 0x6F));
            break;
        case CS_EBCDIK:
            if (IsSjisLead(b) && i + 1 < mb.size()) { i++; out.push_back(0x6F); }
            else {
                uint8_t c = b;
                // 表に無い英小文字は大文字で書く (コードページ 20290 には英小文字があるので通常は使われない)
                if (!kJis8ToEbcdik[c] && c >= 'a' && c <= 'z') c = (uint8_t)(c - 'a' + 'A');
                out.push_back(kJis8ToEbcdik[c] ? kJis8ToEbcdik[c] : (c == 0 ? 0 : 0x6F));
            }
            break;
        }
    }
    return out;
}

std::wstring DecodeBytes(const uint8_t* p, size_t n, int cs, int bo) {
    std::wstring r;
    size_t i = 0;
    while (i < n) {
        uint32_t cp; bool wide;
        int len = DecodeCodePoint(p + i, n - i, cs, bo, cp, wide);
        if (cp) r += CodePointToString(cp); else r += L'.';
        i += len;
    }
    return r;
}

bool ParseHexBytes(const std::wstring& s, std::vector<uint8_t>& out) {
    out.clear();
    int nib = -1;
    for (wchar_t c : s) {
        int v;
        if (c >= L'0' && c <= L'9') v = c - L'0';
        else if (c >= L'a' && c <= L'f') v = c - L'a' + 10;
        else if (c >= L'A' && c <= L'F') v = c - L'A' + 10;
        else if (c == L' ' || c == L'\t' || c == L',' || c == L'\r' || c == L'\n') {
            if (nib >= 0) { out.push_back((uint8_t)nib); nib = -1; }
            continue;
        } else return false;
        if (nib < 0) nib = v; else { out.push_back((uint8_t)(nib * 16 + v)); nib = -1; }
    }
    if (nib >= 0) out.push_back((uint8_t)nib);
    return !out.empty();
}

std::wstring ToHexString(const uint8_t* p, size_t n, bool spaces) {
    static const wchar_t* hx = L"0123456789ABCDEF";
    std::wstring r;
    r.reserve(n * 3);
    for (size_t i = 0; i < n; i++) {
        if (spaces && i) r += L' ';
        r += hx[p[i] >> 4]; r += hx[p[i] & 15];
    }
    return r;
}

bool ParseNumber(const std::wstring& str, int base, uint64_t& out) {
    std::wstring s;
    for (wchar_t c : str) if (c != L' ' && c != L'\t') s += c;
    if (s.empty()) return false;
    if (s.size() > 2 && s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) { s = s.substr(2); base = 16; }
    else if (!s.empty() && (s.back() == L'h' || s.back() == L'H')) { s.pop_back(); base = 16; }
    if (s.empty()) return false;
    uint64_t v = 0;
    for (wchar_t c : s) {
        int d;
        if (c >= L'0' && c <= L'9') d = c - L'0';
        else if (c >= L'a' && c <= L'f') d = c - L'a' + 10;
        else if (c >= L'A' && c <= L'F') d = c - L'A' + 10;
        else return false;
        if (d >= base) return false;
        v = v * base + d;
    }
    out = v;
    return true;
}