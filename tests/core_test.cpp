// Console tests for the non-UI core (charset conversion, document editing / undo).
// Build: tests\core_test.vcxproj (StirForge.slnx). Runs automatically after the build.
#include "Document.h"   // src\core
#include "KeyMap.h"     // src\settings
#include "BarTable.h"   // src\settings
#include <cstdio>
#include <cstring>

HINSTANCE g_hInst;
HWND g_hFrame;
HWND g_hMDIClient;
void NotifyDocChanged(Document*, size_t, size_t, size_t) {}
void OutputAdd(const std::wstring&) {}
void OutputClear() {}
void OutputShow(bool) {}

static int failures = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL core_test.cpp:%d  %s\n", __LINE__, #c); failures++; } } while (0)

int main() {
    ResetColorsAndFont(g_set);
    // --- EBCDIC tables
    CHECK(kEbcdicToAscii[0xC1] == 'A');
    CHECK(kEbcdicToAscii[0x81] == 'a');
    CHECK(kEbcdicToAscii[0xF0] == '0');
    CHECK(kEbcdicToAscii[0x40] == ' ');
    CHECK(kAsciiToEbcdic['A'] == 0xC1);
    CHECK(kAsciiToEbcdic['z'] == 0xA9);
    for (int c = 0x20; c < 0x7F; c++)
        if (kAsciiToEbcdic[c]) CHECK(kEbcdicToAscii[kAsciiToEbcdic[c]] == c);
    CHECK(kEbcdikToJis8[0x81] == 0xB1);   // ｱ
    // 標準コードページ (37 / 20290) から生成した表: 印字可能な ASCII はすべて EBCDIC で表せ、往復できる
    for (int c = 0x20; c < 0x7F; c++) CHECK(kAsciiToEbcdic[c] != 0);
    CHECK(kAsciiToEbcdic['['] == 0xBA && kAsciiToEbcdic[']'] == 0xBB && kAsciiToEbcdic['^'] == 0xB0);
    CHECK(kEbcdicToAscii[0x5A] == '!' && kEbcdicToAscii[0xE0] == '\\' && kEbcdicToAscii[0x4A] == 0);   // 0x4A は ¢ (ASCII に無い)
    // EBCDIK: 半角カナ・英大文字・英小文字・円記号が往復できる
    for (int c = 0x20; c < 0xE0; c++)
        if (kJis8ToEbcdik[c]) CHECK(kEbcdikToJis8[kJis8ToEbcdik[c]] == c);
    for (int c = 0xA1; c <= 0xDF; c++) CHECK(kJis8ToEbcdik[c] != 0);
    CHECK(kJis8ToEbcdik['a'] == 0x62 && kEbcdikToJis8[0x62] == 'a');
    CHECK(kJis8ToEbcdik[0x5C] == 0x5B);   // 円記号
    {
        auto e = EncodeString(L"Abc[1]ｱｲｳ", CS_EBCDIK, BO_LITTLE);
        CHECK(DecodeBytes(e.data(), e.size(), CS_EBCDIK, BO_LITTLE) == L"Abc[1]ｱｲｳ");
        auto f = EncodeString(L"Hello, [World]^~", CS_EBCDIC, BO_LITTLE);
        CHECK(DecodeBytes(f.data(), f.size(), CS_EBCDIC, BO_LITTLE) == L"Hello, [World]^~");
    }

    // --- string encode / decode round trips
    std::wstring jp = L"ABCあいう漢字ｶﾅ";
    for (int cs : { CS_SJIS, CS_EUC, CS_UNICODE, CS_UTF8 }) {
        for (int bo : { BO_LITTLE, BO_BIG }) {
            auto b = EncodeString(jp, cs, bo);
            std::wstring back = DecodeBytes(b.data(), b.size(), cs, bo);
            CHECK(back == jp);
        }
    }
    auto sj = EncodeString(L"あ", CS_SJIS, 0);
    CHECK(sj.size() == 2 && sj[0] == 0x82 && sj[1] == 0xA0);
    auto eu = EncodeString(L"あ", CS_EUC, 0);
    CHECK(eu.size() == 2 && eu[0] == 0xA4 && eu[1] == 0xA2);
    auto kana = EncodeString(L"ｱ", CS_EUC, 0);
    CHECK(kana.size() == 2 && kana[0] == 0x8E && kana[1] == 0xB1);
    auto eb = EncodeString(L"HELLO", CS_EBCDIC, 0);
    CHECK(DecodeBytes(eb.data(), eb.size(), CS_EBCDIC, 0) == L"HELLO");
    auto ek = EncodeString(L"ｱｲｳ123", CS_EBCDIK, 0);
    CHECK(DecodeBytes(ek.data(), ek.size(), CS_EBCDIK, 0) == L"ｱｲｳ123");

    // --- UTF-8 (addition)
    auto u8 = EncodeString(L"aé漢", CS_UTF8, 0);
    CHECK(u8.size() == 6 && u8[1] == 0xC3 && u8[2] == 0xA9 && u8[3] == 0xE6 && u8[4] == 0xBC && u8[5] == 0xA2);
    {
        wchar_t c; bool wide;
        const uint8_t kan[] = { 0xE6, 0xBC, 0xA2 };
        CHECK(DecodeChar(kan, 3, CS_UTF8, 0, true, c, wide) == 3 && c == L'漢' && wide);
        CHECK(DecodeChar(kan, 2, CS_UTF8, 0, true, c, wide) == 1 && c == 0);   // truncated
        const uint8_t e[] = { 0xC3, 0xA9 };
        CHECK(DecodeChar(e, 2, CS_UTF8, 0, true, c, wide) == 2 && c == L'é' && !wide);
        const uint8_t overlong[] = { 0xC0, 0xAF };
        CHECK(DecodeChar(overlong, 2, CS_UTF8, 0, true, c, wide) == 1 && c == 0);
        const uint8_t surrogate[] = { 0xED, 0xA0, 0x80 };
        CHECK(DecodeChar(surrogate, 3, CS_UTF8, 0, true, c, wide) == 1 && c == 0);
        const uint8_t emoji[] = { 0xF0, 0x9F, 0x98, 0x80 };                // U+1F600: kept as one 4-byte unit
        CHECK(DecodeChar(emoji, 4, CS_UTF8, 0, true, c, wide) == 4 && c == 0);
        const uint8_t bom[] = { 0xEF, 0xBB, 0xBF };
        CHECK(DecodeChar(bom, 3, CS_UTF8, 0, true, c, wide) == 3 && c == 0);
        const uint8_t stray = 0x80;
        CHECK(DecodeChar(&stray, 1, CS_UTF8, 0, true, c, wide) == 1 && c == 0);
    }
    CHECK(wcscmp(CharsetName(CS_UTF8), L"UTF-8") == 0);

    // --- emoji (characters outside the BMP) in UTF-8 / UTF-16
    {
        uint32_t cp; bool wide;
        const uint8_t emoji[] = { 0xF0, 0x9F, 0x98, 0x80 };                // U+1F600
        CHECK(DecodeCodePoint(emoji, 4, CS_UTF8, 0, cp, wide) == 4 && cp == 0x1F600 && wide);
        CHECK(DecodeCodePoint(emoji, 3, CS_UTF8, 0, cp, wide) == 1 && cp == 0);   // truncated
        const uint8_t u16le[] = { 0x3D, 0xD8, 0x00, 0xDE };                // D83D DE00 little endian
        CHECK(DecodeCodePoint(u16le, 4, CS_UNICODE, BO_LITTLE, cp, wide) == 4 && cp == 0x1F600);
        const uint8_t u16be[] = { 0xD8, 0x3D, 0xDE, 0x00 };
        CHECK(DecodeCodePoint(u16be, 4, CS_UNICODE, BO_BIG, cp, wide) == 4 && cp == 0x1F600);
        CHECK(DecodeCodePoint(u16be, 2, CS_UNICODE, BO_BIG, cp, wide) == 2 && cp == 0);   // lone high surrogate
        const uint8_t lone[] = { 0xD8, 0x3D, 0x00, 0x41 };
        CHECK(DecodeCodePoint(lone, 4, CS_UNICODE, BO_BIG, cp, wide) == 2 && cp == 0);
        const uint8_t a16[] = { 0x00, 0x41 };
        CHECK(DecodeCodePoint(a16, 2, CS_UNICODE, BO_BIG, cp, wide) == 2 && cp == L'A');
        std::wstring smile = L"A\U0001F600\u2764\uFE0F";
        for (int cs : { CS_UTF8, CS_UNICODE }) {
            auto b = EncodeString(smile, cs, BO_LITTLE);
            CHECK(DecodeBytes(b.data(), b.size(), cs, BO_LITTLE) == smile);
        }
        CHECK(EncodeString(smile, CS_UTF8, 0).size() == 1 + 4 + 3 + 3);
        CHECK(CodePointToString(0x1F600) == L"\U0001F600");
        CHECK(IsInvisibleCodePoint(0x200D) && IsInvisibleCodePoint(0xFE0F) && !IsInvisibleCodePoint(0x1F600));
        CHECK(IsWideCodePoint(0x1F600) && IsWideCodePoint(0x2764) && !IsWideCodePoint('A'));
    }

    // --- hex parsing
    std::vector<uint8_t> hx;
    CHECK(ParseHexBytes(L"12 34abCD", hx) && hx.size() == 4 && hx[3] == 0xCD);
    CHECK(!ParseHexBytes(L"12 3G", hx));
    uint64_t n;
    CHECK(ParseNumber(L"0x1F", 10, n) && n == 31);
    CHECK(ParseNumber(L"1F", 16, n) && n == 31);
    CHECK(ParseNumber(L"100", 10, n) && n == 100);
    CHECK(!ParseNumber(L"1F", 10, n));

    // --- document editing and undo / redo
    Document d;
    d.data = { 1, 2, 3, 4, 5 };
    d.MarkSaved();
    CHECK(!d.IsModified());
    uint8_t x[] = { 9, 9 };
    d.Insert(1, x, 2);
    CHECK(d.data == std::vector<uint8_t>({ 1, 9, 9, 2, 3, 4, 5 }));
    CHECK(d.IsModified());
    d.Erase(0, 1);
    CHECK(d.data == std::vector<uint8_t>({ 9, 9, 2, 3, 4, 5 }));
    uint8_t y = 7;
    d.Overwrite(6, &y, 1);  // append at EOF
    CHECK(d.data.size() == 7 && d.data[6] == 7);
    size_t c;
    d.Undo(c); d.Undo(c); d.Undo(c);
    CHECK(d.data == std::vector<uint8_t>({ 1, 2, 3, 4, 5 }));
    CHECK(!d.IsModified());
    d.Redo(c);
    CHECK(d.data == std::vector<uint8_t>({ 1, 9, 9, 2, 3, 4, 5 }));
    // grouped operations undo together
    d.BeginGroup();
    d.Erase(0, 1); d.Erase(0, 1);
    d.EndGroup();
    d.Undo(c);
    CHECK(d.data == std::vector<uint8_t>({ 1, 9, 9, 2, 3, 4, 5 }));
    // new edit after undo invalidates the saved state
    d.Undo(c);
    CHECK(!d.IsModified());
    d.Undo(c); // nothing more
    // byte order
    d.data = { 0x12, 0x34, 0x56, 0x78 };
    d.byteOrder = BO_LITTLE;
    CHECK(d.ReadValue(0, 4) == 0x78563412);
    d.byteOrder = BO_BIG;
    CHECK(d.ReadValue(0, 4) == 0x12345678);
    // dynamic marks follow inserts
    g_set.dynamicMark = true;
    d.marks[2] = 1;
    d.Insert(0, x, 2);
    CHECK(d.marks.count(4) == 1);

    // --- key assignment table (matches the original layout) ---
    uint16_t kt[KEYTABLE_SIZE];
    KeyTableOriginalDefault(kt);
    CHECK(KeyTableValid(kt));
    CHECK(kt[0 * 64 + VkToKey(VK_F1)] == 0x709);              // F1: ヘルプ
    CHECK(FuncCommand(0x709) == ID_HELP_TOPICS);
    CHECK(kt[1 * 64 + VkToKey(VK_F3)] == 0x409);              // Shift+F3: 前検索
    CHECK(FuncCommand(kt[2 * 64 + VkToKey('C')]) == ID_EDIT_COPY);
    CHECK(FuncCommand(kt[2 * 64 + VkToKey('Z')]) == ID_EDIT_UNDO);
    CHECK(FuncCommand(kt[3 * 64 + VkToKey('Z')]) == ID_EDIT_REDO);
    CHECK(FuncCommand(kt[2 * 64 + VkToKey(VK_F4)]) == ID_FILE_CLOSE);
    CHECK(kt[0 * 64 + VkToKey(VK_LEFT)] == 0);                 // plain cursor keys: view default
    KeyTableDefault(kt);
    CHECK(KeyTableValid(kt));
    CHECK(FuncCommand(kt[2 * 64 + VkToKey('S')]) == ID_FILE_SAVE);
    CHECK(kt[0 * 64 + VkToKey(VK_F1)] == 0x709);               // original entries are kept
    kt[5] = 0x0812;                                            // invalid category
    CHECK(!KeyTableValid(kt));
    kt[5] = 0x0012;                                            // index out of range (file has 18)
    CHECK(!KeyTableValid(kt));
    KeyTableDefault(kt);
    CHECK(CommandFunc(ID_EDIT_PASTE) == 0x304);
    CHECK(FuncDisplayCode(0, 6) == 16);                        // ダンプイメージの保存 listed after 名前を付けて保存
    CHECK(VkToKey(VK_TAB) == KEY_COUNT - 1 && KeyToVk(0) == VK_F1);
    // KDF round trip
    std::vector<uint32_t> um[USERMENU_COUNT];
    UserMenuDefaultContext(um[UM_CONTEXT]);
    um[UM_TWOSTROKE].push_back(MakeMenuItem(0x400, L'F'));
    um[UM_TWOSTROKE].push_back(0);
    std::vector<uint8_t> kdf = KdfSerialize(kt, um);
    CHECK(kdf.size() == 30 + 512 + 1 + 15 + 4 * (7 + 2));
    uint16_t kt2[KEYTABLE_SIZE] = {};
    std::vector<uint32_t> um2[USERMENU_COUNT];
    CHECK(KdfParse(kdf, kt2, um2) == 0);
    CHECK(memcmp(kt, kt2, sizeof(kt)) == 0);
    CHECK(um2[UM_CONTEXT] == um[UM_CONTEXT] && um2[UM_TWOSTROKE] == um[UM_TWOSTROKE]);
    CHECK(MenuItemAccel(um2[UM_CONTEXT][0]) == L'T' && MenuItemFunc(um2[UM_CONTEXT][0]) == 0x302);
    std::vector<uint8_t> bad = kdf; bad.push_back(0);
    CHECK(KdfParse(bad, kt2, um2) == 1019);                    // trailing garbage
    bad = kdf; bad[3] = 'x';
    CHECK(KdfParse(bad, kt2, um2) == 1019);                    // header
    bad = kdf; bad[30] = 0xFF; bad[31] = 0x09;
    CHECK(KdfParse(bad, kt2, um2) == 1019);                    // invalid key table entry

    // --- toolbar / status bar settings (tables of the original)
    {
        CHECK(kTbDefCount == 51 && kSbDefCount == 20);     // 印刷系 3 ボタンは削除
        auto tb = ToolBarDefault();
        CHECK(tb.size() == 30 && ToolBarValid(tb));
        const uint32_t orig[31] = { 57600, 57601, 57603, 0, 57643, 57644, 0, 57635, 57634, 57637, 32805, 32814, 0, 57636,
            32818, 32823, 32822, 57641, 32824, 32825, 0, 32782, 32783, 32794, 0, 32842, 32843, 32844, 0, 57607, 32855 };
        std::vector<uint32_t> o(orig, orig + 31);
        CHECK(!ToolBarValid(o));                            // オリジナルの既定ツールバーには印刷ボタンがある
        ToolBarDropRemoved(o);
        CHECK(o == tb && ToolBarValid(o));
        std::vector<uint32_t> onlyPrint = { 0, 57607, 0, 57609, 0, 57600 };
        ToolBarDropRemoved(onlyPrint);
        CHECK(onlyPrint.size() == 1 && onlyPrint[0] == 57600);
        // 印刷系の機能はキー表・ユーザーメニューから取り除く（コード自体はオリジナルの設定を読めるよう有効のまま）
        uint16_t pk[KEYTABLE_SIZE] = {}; pk[5] = 0x00A; pk[6] = 0x011; pk[7] = 0x001;
        CHECK(KeyTableValid(pk) && FuncRemoved(0x00A) && !FuncRemoved(0x001));
        KeyTableDropRemoved(pk);
        CHECK(pk[5] == 0 && pk[6] == 0 && pk[7] == 0x001);
        std::vector<uint32_t> pm = { 0x00A, 0, 0x001, 0, 0x00B };
        UserMenuDropRemoved(pm);
        CHECK(pm.size() == 1 && pm[0] == 0x001);
        for (int i = 0; i < kTbDefCount; i++) CHECK(TbImageOf(kTbDefs[i].cmd) == kTbDefs[i].image);
        tb.push_back(12345);
        CHECK(!ToolBarValid(tb));
        auto sb = StatusBarDefault();
        const uint32_t sorig[7] = { 0, 0xE709, 0xE708, 0xE707, 0xE704, 0xE70A, 0xE70D };
        CHECK(sb.size() == 7 && memcmp(sb.data(), sorig, sizeof(sorig)) == 0 && StatusBarValid(sb));
        sb[0] = 0xE701;
        CHECK(!StatusBarValid(sb));
        sb[0] = 0; sb.push_back(0xE717);
        CHECK(!StatusBarValid(sb));
        CHECK(SbDefOf(0xE705) == nullptr && SbDefOf(0xE716) != nullptr);
    }

    // Setting.ini: オリジナルのレジストリ設定の引き継ぎと、INI への保存・読み込み
    {
        // テスト用に「オリジナルと同じ構成の設定」を作るレジストリキー (オリジナルの Software\DDS2\Stirling は使わない)
        const wchar_t* testKey = L"Software\\StirForge\\CoreTest";
        RegDeleteTreeW(HKEY_CURRENT_USER, testKey);
        auto put = [&](const std::wstring& sub, const wchar_t* name, DWORD type, const void* data, DWORD size) {
            HKEY h;
            RegCreateKeyExW(HKEY_CURRENT_USER, (std::wstring(testKey) + L"\\" + sub).c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &h, nullptr);
            RegSetValueExW(h, name, 0, type, (const BYTE*)data, size);
            RegCloseKey(h);
        };
        auto putInt = [&](const std::wstring& sub, const wchar_t* name, DWORD v) { put(sub, name, REG_DWORD, &v, 4); };
        auto putStr = [&](const std::wstring& sub, const wchar_t* name, const std::wstring& v) { put(sub, name, REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * 2)); };
        // オリジナルと同じ構成: 表示設定は拡張子 "*"（すべてのファイル）に、履歴は History に、キャレット位置は MRU の隣に
        putInt(L"Settings", L"ScrollLines", 1);
        putInt(L"Settings", L"2StrokeTimeOut", 3);
        putInt(L"Settings", L"DockingBitImage", 0);                 // ドッキング不可 → フローティング
        putInt(L"Settings", L"StructEditPlacement", 0);             // オリジナル: 0 上 1 下 2 フローティング
        putInt(L"Settings", L"StructEditStatusPlacement", 2);       // 非表示
        putInt(L"Settings", L"SaveItemRatio", 1);
        putInt(L"Settings", L"FixedStructEdit", 1);                 // 再実装版では使わない値
        putStr(L"Settings", L"BgrepType", L"*.bin");
        putInt(L"Settings\\Ext", L"ExtNum", 2);
        putStr(L"Settings\\Ext", L"Ext1", L"*");
        putStr(L"Settings\\Ext", L"Ext2", L"txt");
        putStr(L"Settings\\Ext\\*", L"Comment", L"すべてのファイル");
        putStr(L"Settings\\Ext\\*", L"FaceName", L"FixedSys");
        putInt(L"Settings\\Ext\\*", L"Height", 18);
        putInt(L"Settings\\Ext\\*", L"DataBack", 0x123456);
        putInt(L"Settings\\Ext\\*", L"LineSize", 32);
        putInt(L"Settings\\Ext\\*", L"AddressBase", 0);
        putInt(L"Settings\\Ext\\*", L"CharcterSet", CS_EUC);
        putStr(L"Settings\\Ext\\txt", L"Comment", L"テキスト");
        putInt(L"Settings\\Ext\\txt", L"LineSize", 8);
        const uint8_t s0[] = { 1, 3, 'w', 'a', 'v' }, s1[] = { 0, 2, 0xE7, 0x30 }, r0[] = { 1, 4, 0x82, 0xA0, 0x82, 0xA2 };
        put(L"History", L"Search0", REG_BINARY, s0, sizeof(s0));
        put(L"History", L"Search1", REG_BINARY, s1, sizeof(s1));
        put(L"History", L"Replace0", REG_BINARY, r0, sizeof(r0));
        putStr(L"Recent File List", L"File1", L"C:\\data\\a.bin");
        putInt(L"Recent File List", L"Address1", 475);

        wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
        std::wstring ini = std::wstring(tmp) + L"StirForgeCoreTest.ini";
        DeleteFileW(ini.c_str());
        SetSettingsLocation(ini, testKey);
        g_set = Settings();
        LoadSettings();                                             // Setting.ini が無い → 引き継ぎ
        CHECK(GetFileAttributesW(ini.c_str()) != INVALID_FILE_ATTRIBUTES);
        CHECK(g_set.scrollLines == 1 && g_set.twoStrokeTimeout == 3);
                HDC dc = GetDC(nullptr); int dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc);
        CHECK(wcscmp(g_set.font.lfFaceName, L"FixedSys") == 0 && g_set.font.lfHeight == MulDiv(18, dpi, 96));
        CHECK(g_set.colors[CK_DATA].back == 0x123456);
        CHECK(g_set.lineSize == 32 && g_set.addressBase == 10 && g_set.charset == CS_EUC);
        CHECK(g_set.ext.size() == 1 && g_set.ext.count(L"txt") && g_set.ext[L"txt"].lineSize == 8 && g_set.ext[L"txt"].comment == L"テキスト");
        CHECK(g_set.searchHist.size() == 2 && g_set.searchHist[0] == L"wav" && g_set.searchHist[1] == L"E7 30" && !g_set.searchHexMode);
        CHECK(g_set.replaceHist.size() == 1 && g_set.replaceHist[0] == L"あい");
        CHECK(g_set.bgrepTypeHist.size() == 1 && g_set.bgrepTypeHist[0] == L"*.bin");
        CHECK(g_set.mru.size() == 1 && g_set.mru[0] == L"C:\\data\\a.bin");
        CHECK(!g_set.dockBitImage && !g_set.bitImageDocked && g_set.structBarTop && g_set.structStatus == 2 && g_set.keepItemRatio);
        uint64_t addr = 0;
        CHECK(LoadCaretMemory(L"C:\\DATA\\A.BIN", addr) && addr == 475);

        // 2 回目以降は Setting.ini を使う（レジストリを消しても同じ設定が読める）
        RegDeleteTreeW(HKEY_CURRENT_USER, testKey);
        {   // 親キー Software\StirForge も、空 (サブキーも値も無い) のときだけ消す
            HKEY parent;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\StirForge", 0, KEY_READ, &parent) == ERROR_SUCCESS) {
                DWORD subKeys = 1, values = 1;
                RegQueryInfoKeyW(parent, nullptr, nullptr, nullptr, &subKeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
                RegCloseKey(parent);
                if (subKeys == 0 && values == 0) RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\StirForge");
            }
        }
        g_set.lineSize = 24;
        g_set.searchHist = { L"100%=ok" };
        g_set.homeFolder = L"D:\\作業";
        g_set.structColWidths = { 150, 120, 60, 50 };
        // ダークモード: ライト用はオリジナルと同じ名前、ダーク用は Dark が付いた名前で別々に保存する
        CHECK(!g_set.darkMode && g_set.altColors[CK_DATA].back == RGB(30, 30, 30));
        g_set.darkMode = true;
        std::swap(g_set.colors, g_set.altColors);
        g_set.colors[CK_DATA].back = RGB(1, 2, 3);
        g_set.bitImageFloat = { -100, 20, 200, 500 };
        SaveSettings();
        SaveCaretMemory(L"C:\\data\\b.bin", 0x1234);
        g_set = Settings();
        LoadSettings();
        CHECK(g_set.lineSize == 24 && g_set.altColors[CK_DATA].back == 0x123456 && g_set.ext.size() == 1);   // ダークモード中なのでライト用は altColors
        CHECK(g_set.searchHist.size() == 1 && g_set.searchHist[0] == L"100%=ok" && g_set.homeFolder == L"D:\\作業");
        CHECK(LoadCaretMemory(L"C:\\data\\b.bin", addr) && addr == 0x1234);
        CHECK(LoadCaretMemory(L"C:\\data\\a.bin", addr) && addr == 475);
        CHECK(g_set.structColWidths == std::vector<int>({ 150, 120, 60, 50 }) && g_set.bitImageFloat.left == -100 && g_set.bitImageFloat.bottom == 500);
        CHECK(!g_set.dockBitImage && g_set.structBarTop && g_set.structStatus == 2 && g_set.keepItemRatio);
        CHECK(g_set.darkMode && g_set.colors[CK_DATA].back == RGB(1, 2, 3) && g_set.altColors[CK_DATA].back == 0x123456);
        // 再実装版で使わない値は残さない
        HANDLE h = CreateFileW(ini.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        char buf[65536] = {}; DWORD got = 0;
        ReadFile(h, buf, sizeof(buf) - 1, &got, nullptr); CloseHandle(h);
        CHECK(strstr(buf, "FixedStructEdit") == nullptr && strstr(buf, "[History]") == nullptr && strstr(buf, "Address1") == nullptr);
        CHECK(strstr(buf, "DockingBitImage=0") != nullptr && strstr(buf, "StructItemWidths=150,120,60,50") != nullptr);
        CHECK(strstr(buf, "DataBack=1193046") != nullptr && strstr(buf, "DarkDataBack=197121") != nullptr && strstr(buf, "DarkMode=1") != nullptr);
        DeleteFileW(ini.c_str());
        SetSettingsLocation(L"", L"Software\\DDS2\\Stirling");
    }

    if (failures == 0) printf("All core tests passed\n");
    return failures ? 1 : 0;
}
