// MakeChm - HTML ヘルプ (CHM / ITSF) 書き出しツール
//
// HTML Help Workshop (hhc.exe) を使わずに CHM を作るための最小限の実装。
// ファイルはすべて無圧縮のセクション 0 に格納する（MSCompressed セクションは作らない）。
// 目次 (.hhc)・索引 (.hhk)・全文検索 ($FIftiMain) と、検索タブ付きの既定ウィンドウを作る。
//
//   MakeChm <入力フォルダ> <出力.chm> [/title タイトル] [/default 既定ページ]
//           [/toc 目次.hhc] [/index 索引.hhk] [/lcid 0x0411] [/objinst ファイル|CHM] [/nosearch 1]
// 全文検索には検索エンジンの設定データ $OBJINST が必要で、/objinst を省略するとシステムの同じ言語の
// CHM（%WINDIR%\Help\mui\<言語>\*.chm など）から読み出す。見つからなければ検索タブなしで作る。
// /title を省略すると入力フォルダの title.txt（UTF-8）をタイトルに使う（title.txt 自体は格納しない）。
//
// ビルド: tools\MakeChm.vcxproj（StirForge.slnx から本体より先に自動でビルドされる）
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#pragma comment(lib, "ole32.lib")
#include <algorithm>
#include <clocale>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <cwctype>
#include <map>
#include <string>
#include <vector>

namespace {

struct Entry {
    std::string name;            // CHM 内のパス（UTF-8、先頭 "/" または "::"）
    std::vector<uint8_t> data;
    int section = 0;
    uint64_t offset = 0;
};

void Put16(std::vector<uint8_t>& b, uint32_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void Put32(std::vector<uint8_t>& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
void Put64(std::vector<uint8_t>& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (8 * i))); }
void Set32(std::vector<uint8_t>& b, size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
void Set64(std::vector<uint8_t>& b, size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
void PutGuid(std::vector<uint8_t>& b, uint32_t d1, uint16_t d2, uint16_t d3, const uint8_t (&d4)[8]) {
    Put32(b, d1); Put16(b, d2); Put16(b, d3); b.insert(b.end(), d4, d4 + 8);
}
// ENCINT: 7 ビットずつ上位から、継続ビット付き
void PutEnc(std::vector<uint8_t>& b, uint64_t v) {
    uint8_t tmp[10]; int n = 0;
    do { tmp[n++] = uint8_t(v & 0x7F); v >>= 7; } while (v);
    while (n > 1) b.push_back(uint8_t(tmp[--n] | 0x80));
    b.push_back(tmp[0]);
}

std::string ToCp(const std::wstring& s, UINT cp) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(cp, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, '\0');
    WideCharToMultiByte(cp, 0, s.c_str(), (int)s.size(), &r[0], n, nullptr, nullptr);
    return r;
}
std::string Lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a'); return s; }

// ディレクトリの並び順（大文字小文字を区別しない）
bool NameLess(const Entry& a, const Entry& b) { return Lower(a.name) < Lower(b.name); }

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
    out.resize((size_t)sz.QuadPart);
    DWORD got = 0;
    bool ok = out.empty() || (ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size());
    CloseHandle(h);
    return ok;
}

// #SYSTEM レコード
void SysRec(std::vector<uint8_t>& b, uint16_t code, const std::vector<uint8_t>& d) {
    Put16(b, code); Put16(b, (uint16_t)d.size()); b.insert(b.end(), d.begin(), d.end());
}
std::vector<uint8_t> Sz(const std::string& s) { std::vector<uint8_t> v(s.begin(), s.end()); v.push_back(0); return v; }

const uint32_t kChunk = 0x1000;
const int kDensity = 2;                       // クイックリファレンスは 1 + (1 << 2) = 5 件ごと
const int kQuickEvery = 1 + (1 << kDensity);

// エントリ列をチャンクに詰める。各チャンクのエントリは headerSize の位置から始まる。
struct Chunk { std::vector<std::vector<uint8_t>> entries; std::string firstName; };

std::vector<uint8_t> BuildChunk(const char* sig, uint32_t headerSize, const Chunk& c, int prev, int next) {
    std::vector<uint8_t> b;
    b.insert(b.end(), sig, sig + 4);
    Put32(b, 0);                                // 空き領域の長さ（後で設定）
    if (headerSize == 0x14) { Put32(b, 0); Put32(b, (uint32_t)prev); Put32(b, (uint32_t)next); }
    std::vector<uint16_t> quick;
    for (size_t i = 0; i < c.entries.size(); ++i) {
        if (i && i % kQuickEvery == 0) quick.push_back(uint16_t(b.size() - headerSize));
        b.insert(b.end(), c.entries[i].begin(), c.entries[i].end());
    }
    uint32_t used = (uint32_t)b.size();
    b.resize(kChunk, 0);
    Set32(b, 4, kChunk - used);
    // 末尾から逆向きに: 件数、続いてクイックリファレンス
    size_t p = kChunk - 2;
    b[p] = uint8_t(c.entries.size()); b[p + 1] = uint8_t(c.entries.size() >> 8);
    for (uint16_t q : quick) { p -= 2; b[p] = uint8_t(q); b[p + 1] = uint8_t(q >> 8); }
    return b;
}

std::vector<Chunk> Pack(const std::vector<std::vector<uint8_t>>& items, const std::vector<std::string>& names, uint32_t headerSize) {
    std::vector<Chunk> chunks;
    Chunk cur; uint32_t used = headerSize;
    for (size_t i = 0; i < items.size(); ++i) {
        size_t n = cur.entries.size() + 1;
        uint32_t quickBytes = 2 + 2 * uint32_t((n - 1) / kQuickEvery);
        if (!cur.entries.empty() && used + items[i].size() + quickBytes > kChunk) {
            chunks.push_back(cur); cur = Chunk(); used = headerSize;
        }
        if (cur.entries.empty()) cur.firstName = names[i];
        cur.entries.push_back(items[i]);
        used += (uint32_t)items[i].size();
    }
    if (!cur.entries.empty()) chunks.push_back(cur);
    return chunks;
}

// ===========================================================================
// 全文検索 ($FIftiMain) と、検索結果の表示に使う #TOPICS / #URLTBL / #URLSTR / #STRINGS / #WINDOWS
//
// 形式は Windows 付属の CHM を ITStorage で取り出して解析した結果に基づく:
//  - ヘッダ 0x400 バイト、続いて単語ごとの出現位置データ (WLC)、葉ノード (0x1000)、索引ノード
//  - 単語は ANSI コードページ (日本語は cp932) のバイト列。半角英数字の連続が 1 語、全角文字は 1 文字 1 語
//    (句読点も含む)。熟語の検索は出現位置の連続で判定される
//  - 同じ単語の本文での出現 (title=0) とタイトルでの出現 (title=1) は別の項目
//  - WLC は文書ごとにバイト境界から始まるビット列: 文書番号の差分, 出現数, 出現位置の差分 を
//    scale 2 / root r の可変長整数で並べる
//  - 葉の項目: 語長+1, 前の語と共通の先頭バイト数, 残りのバイト, title, 文書数(ENCINT), WLC位置, 0, WLC長(ENCINT)
//    ENCINT はここでは下位 7 ビットから並べる
// ===========================================================================

struct Topic { std::string url; std::string title; };   // url は UTF-8、title は ANSI

// HTML から <title> と本文テキストを取り出す（タグを除き、文字参照を展開）
void ParseHtml(const std::vector<uint8_t>& data, std::wstring& title, std::wstring& body) {
    std::string s(data.begin(), data.end());
    if (s.size() >= 3 && (uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF) s.erase(0, 3);
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    auto lower = [](std::wstring x) { for (auto& c : x) c = (wchar_t)towlower(c); return x; };
    std::wstring lw = lower(w);
    auto decode = [](const std::wstring& t) {
        std::wstring r;
        for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] != L'&') { r += t[i]; continue; }
            size_t e = t.find(L';', i);
            if (e == std::wstring::npos || e - i > 10) { r += t[i]; continue; }
            std::wstring ent = t.substr(i + 1, e - i - 1);
            if (ent == L"lt") r += L'<'; else if (ent == L"gt") r += L'>'; else if (ent == L"amp") r += L'&';
            else if (ent == L"quot") r += L'"'; else if (ent == L"nbsp" || ent == L"emsp" || ent == L"ensp") r += L' ';
            else if (!ent.empty() && ent[0] == L'#') {
                unsigned long v = ent.size() > 1 && (ent[1] == L'x' || ent[1] == L'X') ? wcstoul(ent.c_str() + 2, nullptr, 16) : wcstoul(ent.c_str() + 1, nullptr, 10);
                if (v < 0x10000) r += (wchar_t)v; else r += L' ';
            } else { r += t.substr(i, e - i + 1); continue; }
            i = e;
        }
        return r;
    };
    size_t a = lw.find(L"<title>"), b = lw.find(L"</title>");
    title = (a != std::wstring::npos && b != std::wstring::npos && b > a) ? decode(w.substr(a + 7, b - a - 7)) : L"";
    size_t bs = lw.find(L"<body");
    size_t i = bs == std::wstring::npos ? 0 : bs;
    std::wstring t;
    while (i < w.size()) {
        if (w[i] == L'<') {
            size_t e = w.find(L'>', i);
            if (e == std::wstring::npos) break;
            std::wstring tag = lw.substr(i + 1, std::min<size_t>(8, e - i - 1));
            if (tag.compare(0, 6, L"script") == 0 || tag.compare(0, 5, L"style") == 0) {
                size_t c = lw.find(tag.compare(0, 6, L"script") == 0 ? L"</script" : L"</style", e);
                if (c == std::wstring::npos) break;
                e = w.find(L'>', c);
                if (e == std::wstring::npos) break;
            }
            t += L' ';                  // タグは語の区切り
            i = e + 1;
        } else t += w[i++];
    }
    body = decode(t);
}

// テキストを語に分ける。pos はその語の位置（全角の英数字の連続は半角の語も同じ位置に加える）
void Tokenize(const std::wstring& text, UINT cp, std::vector<std::pair<std::string, uint32_t>>& out) {
    uint32_t pos = 0;
    std::string ascii; std::string wide; uint32_t wideStart = 0; int wideLen = 0;
    auto flushAscii = [&]() { if (!ascii.empty()) { out.push_back({ ascii.substr(0, 99), pos++ }); ascii.clear(); } };
    auto flushWide = [&]() { if (wideLen >= 2) out.push_back({ wide.substr(0, 99), wideStart }); wide.clear(); wideLen = 0; };
    for (size_t i = 0; i < text.size(); ++i) {
        wchar_t c = text[i];
        if (c >= 0xD800 && c <= 0xDFFF) { flushAscii(); flushWide(); continue; }   // 絵文字など（ANSI にない）
        if ((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) {
            flushWide();
            ascii += (char)towlower(c);
            continue;
        }
        flushAscii();
        if (c < 0x80) { flushWide(); continue; }                                  // 半角の記号・空白は区切り
        char mb[4]; BOOL bad = FALSE;
        int n = WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, &c, 1, mb, sizeof(mb), nullptr, &bad);
        if (n <= 0 || bad) { flushWide(); continue; }
        if (c == 0x3000) { flushWide(); continue; }                                // 全角空白は区切り
        bool fwAlnum = (c >= 0xFF10 && c <= 0xFF19) || (c >= 0xFF21 && c <= 0xFF3A) || (c >= 0xFF41 && c <= 0xFF5A);
        if (fwAlnum) {
            if (!wideLen) wideStart = pos;
            wide += (char)towlower((wchar_t)(c - 0xFEE0)); wideLen++;
        } else flushWide();
        out.push_back({ std::string(mb, n), pos++ });
    }
    flushAscii(); flushWide();
}

struct BitWriter {
    std::vector<uint8_t> b; int bit = 0;      // bit: 現在のバイトで使用済みのビット数
    void Put(int v) { if (bit == 0) b.push_back(0); if (v) b.back() |= uint8_t(0x80 >> bit); bit = (bit + 1) & 7; }
    void Align() { bit = 0; }
    void SR(uint64_t x, int r) {
        if (x < (1ull << r)) { Put(0); for (int i = r - 1; i >= 0; --i) Put(int((x >> i) & 1)); return; }
        int nb = 0; while ((x >> nb) > 1) nb++;     // nb = 最上位ビットの位置
        int count = nb - r + 1;
        for (int i = 0; i < count; ++i) Put(1);
        Put(0);
        for (int i = nb - 1; i >= 0; --i) Put(int((x >> i) & 1));
    }
};
int SRBits(uint64_t x, int r) {
    if (x < (1ull << r)) return 1 + r;
    int nb = 0; while ((x >> nb) > 1) nb++;
    return (nb - r + 1) + 1 + nb;
}
// 下位 7 ビットずつ、継続ビット付き
void PutFtsEnc(std::vector<uint8_t>& b, uint64_t v) {
    do { uint8_t c = uint8_t(v & 0x7F); v >>= 7; if (v) c |= 0x80; b.push_back(c); } while (v);
}

struct WordKey {
    std::string word; int title;
    bool operator<(const WordKey& o) const { int c = word.compare(o.word); return c ? c < 0 : title < o.title; }
};
using Postings = std::vector<std::pair<uint32_t, std::vector<uint32_t>>>;   // (文書番号, 出現位置)

std::vector<uint8_t> BuildFts(const std::vector<std::wstring>& titles, const std::vector<std::wstring>& bodies, UINT cp, uint32_t lcid) {
    std::map<WordKey, Postings> words;
    uint64_t totalIndexed = 0;
    for (uint32_t d = 0; d < bodies.size(); ++d) {
        for (int t = 0; t < 2; ++t) {
            std::vector<std::pair<std::string, uint32_t>> toks;
            Tokenize(t ? titles[d] : bodies[d], cp, toks);
            totalIndexed += toks.size();
            for (auto& tk : toks) {
                Postings& p = words[{ tk.first, t }];
                if (p.empty() || p.back().first != d) p.push_back({ d, {} });
                p.back().second.push_back(tk.second);
            }
        }
    }
    for (auto& w : words) for (auto& d : w.second) std::sort(d.second.begin(), d.second.end());
    // root の選択: 各カテゴリで総ビット数が最小になる値
    auto best = [&](int kind) {
        int br = 1; uint64_t bb = ~0ull;
        for (int r = 1; r <= 12; ++r) {
            uint64_t bits = 0;
            for (auto& w : words) {
                uint32_t prev = 0;
                for (auto& d : w.second) {
                    if (kind == 0) bits += SRBits(d.first - prev, r);
                    else if (kind == 1) bits += SRBits(d.second.size(), r);
                    else { uint32_t lp = 0; for (uint32_t l : d.second) { bits += SRBits(l - lp, r); lp = l; } }
                    prev = d.first;
                }
            }
            if (bits < bb) { bb = bits; br = r; }
        }
        return br;
    };
    const int dr = best(0), cr = best(1), lr = best(2);
    const uint32_t kNode = 0x1000;

    std::vector<uint8_t> f(0x400, 0);
    struct Item { const std::string* word; int title; uint32_t docs; uint32_t wlcOff; uint32_t wlcSize; };
    std::vector<Item> items;
    for (auto& w : words) {
        BitWriter bw;
        uint32_t prev = 0;
        for (auto& d : w.second) {
            bw.Align();
            bw.SR(d.first - prev, dr);
            bw.SR(d.second.size(), cr);
            uint32_t lp = 0;
            for (uint32_t l : d.second) { bw.SR(l - lp, lr); lp = l; }
            prev = d.first;
        }
        items.push_back({ &w.first.word, w.first.title, (uint32_t)w.second.size(), (uint32_t)f.size(), (uint32_t)bw.b.size() });
        f.insert(f.end(), bw.b.begin(), bw.b.end());
    }
    // 葉ノード
    struct Leaf { std::vector<uint8_t> body; std::string last; };
    std::vector<Leaf> leaves;
    {
        Leaf cur; std::string prevWord;
        for (auto& it : items) {
            const std::string& w = *it.word;
            size_t pre = 0;
            if (!cur.body.empty()) while (pre < w.size() && pre < prevWord.size() && pre < 255 && w[pre] == prevWord[pre]) pre++;
            auto entry = [&](size_t p) {
                std::vector<uint8_t> e;
                e.push_back(uint8_t(w.size() - p + 1)); e.push_back(uint8_t(p));
                e.insert(e.end(), w.begin() + p, w.end());
                e.push_back(uint8_t(it.title));
                PutFtsEnc(e, it.docs);
                Put32(e, it.wlcOff); Put16(e, 0);
                PutFtsEnc(e, it.wlcSize);
                return e;
            };
            std::vector<uint8_t> e = entry(pre);
            if (!cur.body.empty() && 8 + cur.body.size() + e.size() > kNode) {
                leaves.push_back(cur); cur = Leaf(); e = entry(0);
            }
            cur.body.insert(cur.body.end(), e.begin(), e.end());
            cur.last = w; prevWord = w;
        }
        if (!cur.body.empty() || leaves.empty()) leaves.push_back(cur);
    }
    const uint32_t firstLeaf = (uint32_t)f.size();
    for (size_t i = 0; i < leaves.size(); ++i) {
        std::vector<uint8_t> n;
        Put32(n, i + 1 < leaves.size() ? firstLeaf + uint32_t(i + 1) * kNode : 0);
        Put16(n, 0);
        Put16(n, uint16_t(kNode - 8 - leaves[i].body.size()));
        n.insert(n.end(), leaves[i].body.begin(), leaves[i].body.end());
        n.resize(kNode, 0);
        f.insert(f.end(), n.begin(), n.end());
    }
    uint32_t root = firstLeaf; uint16_t depth = 1;
    if (leaves.size() > 1) {
        // 索引ノード: 各葉の最後の語 → 葉の位置
        std::vector<uint8_t> body; std::string prev;
        for (size_t i = 0; i < leaves.size(); ++i) {
            const std::string& w = leaves[i].last;
            size_t pre = 0;
            while (pre < w.size() && pre < prev.size() && pre < 255 && w[pre] == prev[pre]) pre++;
            body.push_back(uint8_t(w.size() - pre + 1)); body.push_back(uint8_t(pre));
            body.insert(body.end(), w.begin() + pre, w.end());
            Put32(body, firstLeaf + uint32_t(i) * kNode); Put16(body, 0);
            prev = w;
        }
        if (2 + body.size() > kNode) { fprintf(stderr, "全文検索の索引が大きすぎます\n"); exit(1); }
        root = (uint32_t)f.size();
        std::vector<uint8_t> n;
        Put16(n, uint16_t(kNode - 2 - body.size()));
        n.insert(n.end(), body.begin(), body.end());
        n.resize(kNode, 0);
        f.insert(f.end(), n.begin(), n.end());
        depth = 2;
    }
    // ヘッダ
    uint32_t longest = 0, uniqueLen = 0, uniqueCount = 0;
    std::string lastWord;
    for (auto& it : items) {
        longest = std::max<uint32_t>(longest, (uint32_t)it.word->size());
        if (*it.word != lastWord || uniqueCount == 0) { uniqueCount++; uniqueLen += (uint32_t)it.word->size(); lastWord = *it.word; }
    }
    uint32_t nDocs = (uint32_t)bodies.size();
    f[0] = 0; f[1] = 0; f[2] = 0x28; f[3] = 0;
    Set32(f, 0x04, nDocs);
    Set32(f, 0x08, root);
    Set32(f, 0x10, (uint32_t)leaves.size());
    Set32(f, 0x14, root);
    f[0x18] = uint8_t(depth); f[0x19] = 0;
    Set32(f, 0x1A, 7);
    f[0x1E] = 2; f[0x1F] = uint8_t(dr); f[0x20] = 2; f[0x21] = uint8_t(cr); f[0x22] = 2; f[0x23] = uint8_t(lr);
    Set32(f, 0x2E, kNode);
    Set32(f, 0x32, 1);
    Set32(f, 0x3E, longest);
    Set32(f, 0x42, (uint32_t)totalIndexed);
    Set32(f, 0x46, uniqueCount);
    Set32(f, 0x52, uniqueLen);
    Set32(f, 0x56, uint32_t(kNode - 8 - leaves.back().body.size()));
    Set32(f, 0x5E, nDocs ? nDocs - 1 : 0);
    Set32(f, 0x7A, cp);
    Set32(f, 0x7E, lcid);
    return f;
}

// ---------------------------------------------------------------------------
// $OBJINST: 全文検索エンジン（文字種・並び順の表など）の設定データ。検索タブが動くのに必要。
// 中身は Microsoft の CHM コンパイラがコードページごとに出力する固定データなので、このツールには含めず、
// ビルドする PC の Windows に入っている同じ言語の CHM から ITStorage (itss.dll) で読み出して使う。

struct IITStorage : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE StgCreateDocfile(const WCHAR*, DWORD, DWORD, IStorage**) = 0;
    virtual HRESULT STDMETHODCALLTYPE StgCreateDocfileOnILockBytes(ILockBytes*, DWORD, DWORD, IStorage**) = 0;
    virtual HRESULT STDMETHODCALLTYPE StgIsStorageFile(const WCHAR*) = 0;
    virtual HRESULT STDMETHODCALLTYPE StgIsStorageILockBytes(ILockBytes*) = 0;
    virtual HRESULT STDMETHODCALLTYPE StgOpenStorage(const WCHAR*, IStorage*, DWORD, SNB, DWORD, IStorage**) = 0;
};

bool ReadChmStream(const std::wstring& chm, const wchar_t* name, std::vector<uint8_t>& out) {
    static const CLSID clsid = { 0x5d02926a, 0x212e, 0x11d0, { 0x9d, 0xf9, 0x00, 0xa0, 0xc9, 0x22, 0xe6, 0xec } };
    static const IID iid = { 0x88cc31de, 0x27ab, 0x11d0, { 0x9d, 0xf9, 0x00, 0xa0, 0xc9, 0x22, 0xe6, 0xec } };
    IITStorage* its = nullptr;
    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, iid, (void**)&its))) return false;
    IStorage* stg = nullptr; IStream* s = nullptr;
    bool ok = false;
    if (SUCCEEDED(its->StgOpenStorage(chm.c_str(), nullptr, STGM_READ | STGM_SHARE_DENY_WRITE, nullptr, 0, &stg)) &&
        SUCCEEDED(stg->OpenStream(name, nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &s))) {
        out.clear();
        uint8_t buf[4096]; ULONG got = 0;
        while (SUCCEEDED(s->Read(buf, sizeof(buf), &got)) && got) out.insert(out.end(), buf, buf + got);
        ok = !out.empty();
    }
    if (s) s->Release();
    if (stg) stg->Release();
    its->Release();
    return ok;
}

// 指定ファイル、またはシステムの CHM から、コードページと言語が一致する $OBJINST を探す
bool FindObjInst(const std::wstring& explicitPath, UINT cp, uint32_t lcid, std::vector<uint8_t>& out, std::wstring& from) {
    auto matches = [&](const std::vector<uint8_t>& d) {
        return d.size() > 0x38 && *(const uint32_t*)&d[0x30] == cp && *(const uint32_t*)&d[0x34] == lcid;
    };
    if (!explicitPath.empty()) {
        if (_wcsicmp(explicitPath.c_str() + std::max<size_t>(explicitPath.size(), 4) - 4, L".chm") == 0)
            { if (ReadChmStream(explicitPath, L"$OBJINST", out) && matches(out)) { from = explicitPath; return true; } }
        else if (ReadFileBytes(explicitPath, out) && matches(out)) { from = explicitPath; return true; }
        return false;
    }
    wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
    wchar_t lang[8]; swprintf(lang, 8, L"%04x", lcid);
    std::vector<std::wstring> dirs = { std::wstring(win) + L"\\Help\\mui\\" + lang, std::wstring(win) + L"\\Help" };
    for (auto& d : dirs) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((d + L"\\*.chm").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            std::wstring p = d + L"\\" + fd.cFileName;
            if (ReadChmStream(p, L"$OBJINST", out) && matches(out)) { FindClose(h); from = p; return true; }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return false;
}

// #STRINGS（先頭は 0。同じ文字列は共有）
struct StringTable {
    std::vector<uint8_t> data{ 0 };
    std::map<std::string, uint32_t> seen;
    uint32_t Add(const std::string& s) {
        auto it = seen.find(s);
        if (it != seen.end()) return it->second;
        uint32_t o = (uint32_t)data.size();
        data.insert(data.end(), s.begin(), s.end()); data.push_back(0);
        seen[s] = o;
        return o;
    }
};

} // namespace

int wmain(int argc, wchar_t** argv) {
    _wsetlocale(LC_ALL, L"");
    if (argc < 3) {
        fwprintf(stderr, L"使い方: MakeChm <入力フォルダ> <出力.chm> [/title T] [/default F] [/toc F] [/index F] [/lcid N]\n");
        return 2;
    }
    std::wstring src = argv[1], out = argv[2];
    std::wstring title = L"Help", def = L"index.htm", toc, idx;
    uint32_t lcid = 0x0411;
    bool titleGiven = false, noSearch = false;
    std::wstring objinstPath;
    for (int i = 3; i + 1 < argc; i += 2) {
        std::wstring k = argv[i], v = argv[i + 1];
        if (k == L"/title") { title = v; titleGiven = true; }
        else if (k == L"/default") def = v;
        else if (k == L"/toc") toc = v;
        else if (k == L"/index") idx = v;
        else if (k == L"/lcid") lcid = wcstoul(v.c_str(), nullptr, 0);
        else if (k == L"/objinst") objinstPath = v;
        else if (k == L"/nosearch") noSearch = v != L"0";
    }
    UINT cp = 0;
    {
        wchar_t buf[16]{};
        if (GetLocaleInfoW(lcid, LOCALE_IDEFAULTANSICODEPAGE, buf, 16)) cp = (UINT)_wtoi(buf);
        if (!cp) cp = CP_ACP;
    }

    // ---- 入力ファイル ----
    std::vector<Entry> files;
    WIN32_FIND_DATAW fd;
    HANDLE hf = FindFirstFileW((src + L"\\*").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) { fwprintf(stderr, L"入力フォルダが開けません: %s\n", src.c_str()); return 1; }
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring n = fd.cFileName;
        std::wstring ext = n.size() > 4 ? n.substr(n.size() - 4) : L"";
        if (_wcsicmp(ext.c_str(), L".hhp") == 0 || _wcsicmp(ext.c_str(), L".chm") == 0) continue;
        if (_wcsicmp(n.c_str(), L"title.txt") == 0) {
            // /title がなければ title.txt（UTF-8）をタイトルにする
            std::vector<uint8_t> t;
            if (!titleGiven && ReadFileBytes(src + L"\\" + n, t)) {
                size_t s = (t.size() >= 3 && t[0] == 0xEF && t[1] == 0xBB && t[2] == 0xBF) ? 3 : 0;
                std::string u(t.begin() + s, t.end());
                while (!u.empty() && (u.back() == '\r' || u.back() == '\n' || u.back() == ' ')) u.pop_back();
                int wn = MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), nullptr, 0);
                title.assign(wn, L'\0');
                MultiByteToWideChar(CP_UTF8, 0, u.c_str(), (int)u.size(), &title[0], wn);
            }
            continue;
        }
        Entry e;
        e.name = "/" + Lower(ToCp(n, CP_UTF8));
        if (!ReadFileBytes(src + L"\\" + n, e.data)) { fwprintf(stderr, L"読み込めません: %s\n", n.c_str()); return 1; }
        files.push_back(std::move(e));
    } while (FindNextFileW(hf, &fd));
    FindClose(hf);

    // ---- トピック (HTML ファイル) と全文検索 ----
    std::sort(files.begin(), files.end(), NameLess);
    StringTable strings;
    std::vector<uint8_t> topicsBin, urltbl, urlstr{ 0 };
    std::vector<std::wstring> titles, bodies;
    for (auto& f : files) {
        std::string ln = Lower(f.name);
        bool html = (ln.size() > 4 && ln.compare(ln.size() - 4, 4, ".htm") == 0) || (ln.size() > 5 && ln.compare(ln.size() - 5, 5, ".html") == 0);
        if (!html) continue;
        std::wstring t, b;
        ParseHtml(f.data, t, b);
        uint32_t topicNo = (uint32_t)titles.size();
        titles.push_back(t); bodies.push_back(b);
        uint32_t so = t.empty() ? 0xFFFFFFFF : strings.Add(ToCp(t, cp));
        uint32_t uo = (uint32_t)urlstr.size();
        Put32(urlstr, 0); Put32(urlstr, 0);
        std::string url = f.name.substr(1);
        urlstr.insert(urlstr.end(), url.begin(), url.end()); urlstr.push_back(0);
        Put32(topicsBin, 0); Put32(topicsBin, so); Put32(topicsBin, (uint32_t)urltbl.size()); Put16(topicsBin, 2); Put16(topicsBin, 0);
        Put32(urltbl, topicNo); Put32(urltbl, topicNo); Put32(urltbl, uo);   // 先頭はハッシュの代わりにトピック番号（昇順）
    }
    if (titles.size() > 341) { fprintf(stderr, "トピックが多すぎます (#URLTBL は 1 ブロックのみ対応)\n"); return 1; }
    std::vector<uint8_t> objinst; std::wstring objFrom;
    bool fts = false;
    if (!titles.empty() && !noSearch) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        fts = FindObjInst(objinstPath, cp, lcid, objinst, objFrom);
        if (fts) wprintf(L"全文検索: $OBJINST を %s から取得\n", objFrom.c_str());
        else fwprintf(stderr, L"警告: 言語 0x%04X の $OBJINST が見つからないため、検索タブなしで作成します (/objinst で指定可能)\n", lcid);
    }
    if (fts) { Entry e; e.name = "/$OBJINST"; e.data = objinst; files.push_back(std::move(e)); }
    if (fts) {
        Entry e; e.name = "/$FIftiMain"; e.data = BuildFts(titles, bodies, cp, lcid); files.push_back(std::move(e));
        Entry t; t.name = "/#TOPICS"; t.data = topicsBin; files.push_back(std::move(t));
        Entry u; u.name = "/#URLTBL"; u.data = urltbl; files.push_back(std::move(u));
        Entry s; s.name = "/#URLSTR"; s.data = urlstr; files.push_back(std::move(s));
    }
    // ---- #WINDOWS（既定ウィンドウ "main"：目次・キーワード・検索タブ）----
    {
        std::vector<uint8_t> w;
        Put32(w, 1); Put32(w, 0xC4);
        size_t at = w.size();
        w.resize(at + 0xC4, 0);
        auto setw = [&](size_t o, uint32_t v) { Set32(w, at + o, v); };
        setw(0x00, 0xC4);
        setw(0x08, strings.Add("main"));
        setw(0x0C, 0x532);                                       // PROPERTIES | RECT | NAV_WIDTH | TB_FLAGS | TABPOS
        setw(0x10, 0x20 | 0x100 | (fts ? 0x400 : 0) | 0x2000 | 0x40000);   // 3 ペイン, 自動同期, 検索タブ, タイトル変更, 位置保存
        setw(0x14, strings.Add(ToCp(title, cp)));
        setw(0x20, 120); setw(0x24, 80); setw(0x28, 1220); setw(0x2C, 900);
        setw(0x4C, 260);                                         // ナビゲーション ペインの幅
        if (!toc.empty()) setw(0x60, strings.Add(Lower(ToCp(toc, CP_UTF8))));
        if (!idx.empty()) setw(0x64, strings.Add(Lower(ToCp(idx, CP_UTF8))));
        setw(0x68, strings.Add(Lower(ToCp(def, CP_UTF8))));
        setw(0x6C, strings.Add(Lower(ToCp(def, CP_UTF8))));
        setw(0x70, 0x10304E);                                    // 非表示/表示, 戻る, 進む, ホーム, 印刷, オプション
        Entry e; e.name = "/#WINDOWS"; e.data = w; files.push_back(std::move(e));
    }
    { Entry e; e.name = "/#STRINGS"; e.data = strings.data; files.push_back(std::move(e)); }

    // ---- #SYSTEM ----
    {
        Entry e; e.name = "/#SYSTEM";
        auto& b = e.data;
        Put32(b, 3);                                            // バージョン
        std::vector<uint8_t> r4;
        FILETIME ft; GetSystemTimeAsFileTime(&ft);
        Put32(r4, lcid); Put32(r4, 0);
        Put32(r4, fts ? 1 : 0); Put32(r4, 0); Put32(r4, 0);     // 全文検索あり、KLink/ALink なし
        Put32(r4, ft.dwLowDateTime); Put32(r4, ft.dwHighDateTime);
        Put32(r4, 0); Put32(r4, 0);
        SysRec(b, 10, [&] { std::vector<uint8_t> v; Put32(v, (uint32_t)time(nullptr)); return v; }());
        SysRec(b, 9, Sz("HHA Version 4.74.8702"));
        SysRec(b, 4, r4);
        if (!toc.empty()) SysRec(b, 0, Sz(Lower(ToCp(toc, CP_UTF8))));
        if (!idx.empty()) SysRec(b, 1, Sz(Lower(ToCp(idx, CP_UTF8))));
        SysRec(b, 2, Sz(Lower(ToCp(def, CP_UTF8))));
        SysRec(b, 3, Sz(ToCp(title, cp)));
        std::wstring base = out.substr(out.find_last_of(L"\\/") + 1);
        if (base.size() > 4) base.resize(base.size() - 4);
        SysRec(b, 6, Sz(Lower(ToCp(base, cp))));
        SysRec(b, 5, Sz("main"));                               // 既定のウィンドウ
        files.push_back(std::move(e));
    }
    // ---- ::DataSpace/NameList（セクション 0「Uncompressed」のみ）----
    {
        Entry e; e.name = "::DataSpace/NameList";
        const wchar_t* names[] = { L"Uncompressed" };
        std::vector<uint8_t> body;
        Put16(body, 1);
        for (auto* n : names) {
            size_t len = wcslen(n);
            Put16(body, (uint16_t)len);
            for (size_t i = 0; i < len; ++i) Put16(body, n[i]);
            Put16(body, 0);
        }
        Put16(e.data, uint16_t((body.size() + 2) / 2));
        e.data.insert(e.data.end(), body.begin(), body.end());
        files.push_back(std::move(e));
    }
    { Entry e; e.name = "/"; files.push_back(std::move(e)); }

    std::sort(files.begin(), files.end(), NameLess);
    for (size_t i = 1; i < files.size(); ++i)
        if (Lower(files[i].name) == Lower(files[i - 1].name)) { fprintf(stderr, "重複した名前: %s\n", files[i].name.c_str()); return 1; }

    // ---- セクション 0 の配置 ----
    uint64_t off = 0;
    for (auto& f : files) { f.offset = f.data.empty() ? 0 : off; off += f.data.size(); }

    // ---- ディレクトリ (PMGL / PMGI) ----
    std::vector<std::vector<uint8_t>> items; std::vector<std::string> names;
    for (auto& f : files) {
        std::vector<uint8_t> it;
        PutEnc(it, f.name.size()); it.insert(it.end(), f.name.begin(), f.name.end());
        PutEnc(it, (uint64_t)f.section); PutEnc(it, f.offset); PutEnc(it, f.data.size());
        items.push_back(it); names.push_back(f.name);
    }
    std::vector<Chunk> listing = Pack(items, names, 0x14);
    std::vector<std::vector<uint8_t>> chunks;
    for (size_t i = 0; i < listing.size(); ++i)
        chunks.push_back(BuildChunk("PMGL", 0x14, listing[i], i ? int(i - 1) : -1, i + 1 < listing.size() ? int(i + 1) : -1));
    int depth = 1, root = -1;
    if (listing.size() > 1) {
        // 索引チャンク（1 段で収まる範囲を想定: 約 4000 バイト / 20 バイト程度 = 200 チャンク分）
        std::vector<std::vector<uint8_t>> idxItems; std::vector<std::string> idxNames;
        for (size_t i = 0; i < listing.size(); ++i) {
            std::vector<uint8_t> it;
            PutEnc(it, listing[i].firstName.size()); it.insert(it.end(), listing[i].firstName.begin(), listing[i].firstName.end());
            PutEnc(it, i);
            idxItems.push_back(it); idxNames.push_back(listing[i].firstName);
        }
        std::vector<Chunk> ix = Pack(idxItems, idxNames, 8);
        if (ix.size() != 1) { fprintf(stderr, "ディレクトリが大きすぎます\n"); return 1; }
        root = (int)chunks.size();
        chunks.push_back(BuildChunk("PMGI", 8, ix[0], -1, -1));
        depth = 2;
    }

    // ---- ITSF ヘッダ ----
    const uint8_t g1[8] = { 0x9E, 0x0C, 0x00, 0xA0, 0xC9, 0x22, 0xE6, 0xEC };
    const uint8_t g3[8] = { 0x9D, 0xF9, 0x00, 0xA0, 0xC9, 0x22, 0xE6, 0xEC };
    std::vector<uint8_t> f;
    f.insert(f.end(), { 'I', 'T', 'S', 'F' });
    Put32(f, 3); Put32(f, 0x60); Put32(f, 1);
    uint32_t ts = (uint32_t)time(nullptr);
    f.push_back(uint8_t(ts >> 24)); f.push_back(uint8_t(ts >> 16)); f.push_back(uint8_t(ts >> 8)); f.push_back(uint8_t(ts));
    Put32(f, lcid);
    PutGuid(f, 0x7C01FD10, 0x7BAA, 0x11D0, g1);
    PutGuid(f, 0x7C01FD11, 0x7BAA, 0x11D0, g1);
    const uint64_t hs0 = 0x60, hs0len = 0x18, hs1 = hs0 + hs0len;
    const uint64_t hs1len = 0x54 + uint64_t(chunks.size()) * kChunk;
    const uint64_t content = hs1 + hs1len;
    Put64(f, hs0); Put64(f, hs0len); Put64(f, hs1); Put64(f, hs1len); Put64(f, content);
    // ヘッダセクション 0
    Put32(f, 0x01FE); Put32(f, 0); size_t sizeAt = f.size(); Put64(f, 0); Put32(f, 0); Put32(f, 0);
    // ヘッダセクション 1: ITSP
    f.insert(f.end(), { 'I', 'T', 'S', 'P' });
    Put32(f, 1); Put32(f, 0x54); Put32(f, 0x0A); Put32(f, kChunk); Put32(f, kDensity);
    Put32(f, (uint32_t)depth); Put32(f, (uint32_t)root);
    Put32(f, 0); Put32(f, uint32_t(listing.size() - 1)); Put32(f, 0xFFFFFFFF);
    Put32(f, (uint32_t)chunks.size()); Put32(f, lcid);
    PutGuid(f, 0x5D02926A, 0x212E, 0x11D0, g3);
    Put32(f, 0x54); Put32(f, 0xFFFFFFFF); Put32(f, 0xFFFFFFFF); Put32(f, 0xFFFFFFFF);
    for (auto& c : chunks) f.insert(f.end(), c.begin(), c.end());
    if (f.size() != content) { fprintf(stderr, "内部エラー: ヘッダ長\n"); return 1; }
    for (auto& e : files) f.insert(f.end(), e.data.begin(), e.data.end());
    Set64(f, sizeAt, f.size());

    HANDLE ho = CreateFileW(out.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (ho == INVALID_HANDLE_VALUE) { fwprintf(stderr, L"書き込めません: %s\n", out.c_str()); return 1; }
    DWORD wr = 0;
    bool ok = WriteFile(ho, f.data(), (DWORD)f.size(), &wr, nullptr) && wr == f.size();
    CloseHandle(ho);
    if (!ok) { fwprintf(stderr, L"書き込みに失敗しました: %s\n", out.c_str()); return 1; }
    wprintf(L"%s: %u ファイル, %u バイト, ディレクトリ %u チャンク\n", out.c_str(), (unsigned)files.size(), (unsigned)f.size(), (unsigned)chunks.size());
    return 0;
}
