// StirForge - key table data (no UI; also used by the unit tests)
#include "KeyMap.h"
#include <cstring>

// number of functions per category (ファイル系, カーソル移動系, 選択系, 編集系, 検索・置換系, メニュー系, ウィンドウ系, その他)
const int kFuncCount[FUNC_CATS] = { 18, 18, 13, 16, 14, 13, 8, 13 };

// Command executed by each function (table at VA 0x4B51E4 in the original binary)
static const UINT kFuncCmd[FUNC_CATS][18] = {
    { 0, ID_FILE_NEW, ID_FILE_OPEN, ID_FILE_CLOSE, ID_FILE_SAVE, ID_FILE_SAVE_AS, ID_FILE_SAVECLOSE,
      ID_FILE_CLOSEALL, ID_FILE_SAVEALL, ID_FILE_DISCARDALL, 0 /* 印刷 */, 0 /* 印刷プレビュー */,
      0 /* プリンタの設定 */, ID_FILE_SAVEALL_EXIT, ID_FILE_DISCARDALL_EXIT, ID_APP_EXIT, ID_FILE_DUMP,
      0 /* 範囲を指定して印刷 */ },
    { ID_CUR_LEFT, ID_CUR_RIGHT, ID_CUR_UP, ID_CUR_DOWN, ID_JUMP_TOP, ID_JUMP_END, ID_CUR_HOME,
      ID_CUR_LINEEND, ID_CUR_FASTUP, ID_CUR_FASTDOWN, ID_CUR_PAGEUP, ID_CUR_PAGEDOWN, ID_CUR_HALFUP,
      ID_CUR_HALFDOWN, ID_CUR_LINEUP, ID_CUR_LINEDOWN, ID_JUMP_ADDRESS, ID_JUMP_LASTCHANGE },
    { ID_SEL_MODE, ID_SEL_LEFT, ID_SEL_RIGHT, ID_SEL_UP, ID_SEL_DOWN, ID_SEL_TOP, ID_SEL_END, ID_SEL_HOME,
      ID_SEL_LINEEND, ID_EDIT_SELECT_ALL, ID_SEL_PAGEUP, ID_SEL_PAGEDOWN, ID_SEL_RANGE },
    { ID_EDIT_UNDO, ID_EDIT_REDO, ID_EDIT_CUT, ID_EDIT_COPY, ID_EDIT_PASTE, ID_EDIT_READONLY,
      ID_EDIT_INSMODE, ID_EDIT_CHARMODE, ID_EDIT_DELETE1, ID_EDIT_BACKSPACE, ID_EDIT_DELETESEL,
      ID_EDIT_FILL, ID_EDIT_SAVESEL, ID_EDIT_REVERT, ID_EDIT_STRUCT, ID_EDIT_STRUCT_CARET },
    { ID_EDIT_FIND, ID_SEARCH_PREV_DLG, ID_SEARCH_MODAL, ID_SEARCH_MODAL_PREV, ID_SEARCH_MISMATCH,
      ID_SEARCH_MISMATCH_PREV, ID_SEARCH_MISMATCH_MODAL, ID_SEARCH_MISMATCH_MODAL_PREV, ID_SEARCH_NEXT,
      ID_SEARCH_PREV, ID_EDIT_REPLACE, ID_SEARCH_COMPARE, ID_SEARCH_BGREP, ID_SEARCH_SYNC },
    { ID_USERMENU_FIRST, ID_USERMENU_FIRST + 1, ID_USERMENU_FIRST + 2, ID_USERMENU_FIRST + 3,
      ID_USERMENU_FIRST + 4, ID_USERMENU_FIRST + 5, ID_USERMENU_FIRST + 6, ID_USERMENU_FIRST + 7,
      ID_USERMENU_FIRST + 8, ID_USERMENU_FIRST + 9, ID_TWOSTROKE_FIRST, ID_TWOSTROKE_FIRST + 1,
      ID_TWOSTROKE_FIRST + 2 },
    { ID_WINDOW_NEW, ID_WINDOW_CASCADE, ID_WINDOW_TILE_HORZ, ID_WINDOW_TILE_VERT, ID_WINDOW_ARRANGE,
      ID_WINDOW_NEXT, ID_WINDOW_LIST, ID_WINDOW_ADJUST },
    { ID_MARK_TOGGLE, ID_MARK_NEXT, ID_MARK_PREV, ID_MARK_CLEARALL, ID_MARK_LIST, ID_TOOL_RUN,
      ID_OPT_SETTINGS, ID_OPT_EXT, ID_CS_MENU, ID_HELP_TOPICS, ID_BO_MENU, ID_MARK2_TOGGLE, ID_MARK3_TOGGLE },
};

// Display order in the function lists (table at VA 0x4B5424)
static const uint8_t kFuncOrder[FUNC_CATS][18] = {
    { 0, 1, 2, 3, 4, 5, 16, 6, 7, 8, 9, 10, 11, 17, 12, 13, 14, 15 },
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17 },
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 9 },
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 },
    { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 },
    { 0, 1, 2, 3, 4, 5, 6, 7 },
    { 0, 11, 12, 1, 2, 3, 4, 5, 6, 7, 8, 10, 9 },
};

// Virtual keys of the assignable keys (string IDs 5000..5058)
static const UINT kKeyVk[KEY_COUNT] = {
    VK_F1, VK_F2, VK_F3, VK_F4, VK_F5, VK_F6, VK_F7, VK_F8, VK_F9, VK_F10, VK_F11, VK_F12,
    VK_OEM_3,   // @ (Japanese keyboard)
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R',
    'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
    VK_OEM_4,   // [
    VK_OEM_5,   // ¥ (backslash)
    VK_OEM_6,   // ]
    VK_OEM_7,   // ^
    VK_OEM_102, // _
    VK_OEM_COMMA, VK_OEM_PERIOD,
    VK_HOME, VK_END, VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_PRIOR, VK_NEXT,
    VK_INSERT, VK_DELETE, VK_BACK, VK_RETURN, VK_TAB,
};

bool FuncValid(uint16_t code) {
    int cat = FuncCat(code), idx = FuncIdx(code);
    return cat < FUNC_CATS && idx < kFuncCount[cat];
}

bool FuncRemoved(uint16_t code) {
    return code == 0x00A || code == 0x00B || code == 0x00C || code == 0x011;   // 印刷, 印刷プレビュー, プリンタの設定, 範囲を指定して印刷
}

void KeyTableDropRemoved(uint16_t* t) {
    for (int i = 0; i < KEYTABLE_SIZE; i++) if (FuncRemoved(t[i])) t[i] = 0;
}

void UserMenuDropRemoved(std::vector<uint32_t>& m) {
    size_t n = m.size();
    m.erase(std::remove_if(m.begin(), m.end(), [](uint32_t it) { return it != 0 && FuncRemoved(MenuItemFunc(it)); }), m.end());
    if (m.size() == n) return;
    // separators left at the ends or doubled by the removal
    std::vector<uint32_t> r;
    for (uint32_t it : m) if (!(it == 0 && (r.empty() || r.back() == 0))) r.push_back(it);
    while (!r.empty() && r.back() == 0) r.pop_back();
    m = r;
}

uint16_t FuncDisplayCode(int cat, int pos) {
    if (cat < 0 || cat >= FUNC_CATS || pos < 0 || pos >= kFuncCount[cat]) return 0;
    return MakeFunc(cat, kFuncOrder[cat][pos]);
}

UINT FuncCommand(uint16_t code) {
    if (!FuncValid(code)) return 0;
    return kFuncCmd[FuncCat(code)][FuncIdx(code)];
}

uint16_t CommandFunc(UINT cmd) {
    if (!cmd) return 0;
    for (int c = 0; c < FUNC_CATS; c++)
        for (int i = 0; i < kFuncCount[c]; i++)
            if (kFuncCmd[c][i] == cmd) return MakeFunc(c, i);
    return 0;
}

int VkToKey(UINT vk) {
    for (int i = 0; i < KEY_COUNT; i++) if (kKeyVk[i] == vk) return i;
    return -1;
}

UINT KeyToVk(int key) { return key >= 0 && key < KEY_COUNT ? kKeyVk[key] : 0; }

static int KeyIndexOf(UINT vk) { return VkToKey(vk); }

void KeyTableOriginalDefault(uint16_t* t) {
    // exactly the entries written by the original initialisation routine (0x41972B)
    memset(t, 0, KEYTABLE_SIZE * sizeof(uint16_t));
    t[0x00 / 2] = 0x709;  t[0x04 / 2] = 0x408;  t[0x5C / 2] = 0x106;  t[0x5E / 2] = 0x107;
    t[0x6C / 2] = 0x306;  t[0x84 / 2] = 0x409;  t[0xDC / 2] = 0x207;  t[0xDE / 2] = 0x208;
    t[0xEC / 2] = 0x304;  t[0xEE / 2] = 0x309;  t[0xF0 / 2] = 0x309;  t[0xE0 / 2] = 0x201;
    t[0xE2 / 2] = 0x202;  t[0xE4 / 2] = 0x203;  t[0xE6 / 2] = 0x204;  t[0xE8 / 2] = 0x20A;
    t[0xEA / 2] = 0x20B;  t[0x106 / 2] = 0x003; t[0x10A / 2] = 0x605; t[0x15C / 2] = 0x104;
    t[0x15E / 2] = 0x105; t[0x16C / 2] = 0x303; t[0x160 / 2] = 0x106; t[0x162 / 2] = 0x107;
    t[0x11E / 2] = 0x303; t[0x124 / 2] = 0x400; t[0x144 / 2] = 0x304; t[0x148 / 2] = 0x302;
    t[0x14C / 2] = 0x300; t[0x1DC / 2] = 0x205; t[0x1DE / 2] = 0x206; t[0x1CC / 2] = 0x301;
}

void KeyTableDefault(uint16_t* t) {
    KeyTableOriginalDefault(t);
    // Common shortcuts placed only in slots the original leaves empty
    auto add = [&](int mod, UINT vk, uint16_t code) {
        int k = KeyIndexOf(vk);
        if (k >= 0 && t[mod * 64 + k] == 0) t[mod * 64 + k] = code;
    };
    add(0, VK_F2, 0x701);     // 次のマーク位置
    add(1, VK_F2, 0x702);     // 前のマーク位置
    add(2, VK_F2, 0x700);     // マーク登録／解除
    add(3, VK_F2, 0x70B);     // マーク２登録／解除
    add(2, 'N', 0x001);       // 新規作成
    add(2, 'O', 0x002);       // 開く
    add(2, 'S', 0x004);       // 上書保存
    add(2, 'Y', 0x301);       // やり直し
    add(2, 'A', 0x209);       // 全て選択
    add(2, 'R', 0x40A);       // 置換
    add(2, 'H', 0x40A);
    add(2, 'G', 0x110);       // 指定アドレスへ移動
    add(2, 'J', 0x110);
    add(2, 'Q', 0x111);       // 最終変更箇所へ移動
    add(2, 'E', 0x30E);       // 構造体編集
    add(3, 'E', 0x30F);       // キャレット位置を構造体編集
    add(2, VK_TAB, 0x605);    // 次のウィンドウ
}

bool KeyTableValid(const uint16_t* t) {
    for (int i = 0; i < KEYTABLE_SIZE; i++) if (!FuncValid(t[i])) return false;
    return true;
}

bool UserMenuItemValid(uint32_t item) {
    if (item == 0) return true;   // separator
    uint16_t f = MenuItemFunc(item);
    if (f == 0 || !FuncValid(f)) return false;
    return (item >> 24) == 0;
}

void UserMenuDefaultContext(std::vector<uint32_t>& m) {
    // default コンテキストメニュー of the original (0x4202FC)
    m = { 0x540302, 0x430303, 0x500304, 0, 0x53030C, 0x44030A, 0x49030B };
}

static const char kKdfHeader[] = "StirlingKeyDefineFile Ver.1.00";

std::vector<uint8_t> KdfSerialize(const uint16_t* table, const std::vector<uint32_t>* menus) {
    std::vector<uint8_t> out(kKdfHeader, kKdfHeader + sizeof(kKdfHeader) - 1);
    const uint8_t* p = (const uint8_t*)table;
    out.insert(out.end(), p, p + KEYTABLE_SIZE * 2);
    out.push_back((uint8_t)USERMENU_COUNT);
    for (int i = 0; i < USERMENU_COUNT; i++) {
        size_t n = std::min<size_t>(menus[i].size(), 127);
        out.push_back((uint8_t)n);
        for (size_t j = 0; j < n; j++) {
            uint32_t v = menus[i][j];
            for (int b = 0; b < 4; b++) out.push_back((uint8_t)(v >> (b * 8)));
        }
    }
    return out;
}

int KdfParse(const std::vector<uint8_t>& data, uint16_t* table, std::vector<uint32_t>* menus) {
    const size_t hl = sizeof(kKdfHeader) - 1;
    if (data.size() < hl + 0x210 || memcmp(data.data(), kKdfHeader, hl) != 0) return 1019;
    uint16_t t[KEYTABLE_SIZE];
    memcpy(t, data.data() + hl, sizeof(t));
    if (!KeyTableValid(t)) return 1019;
    size_t p = hl + KEYTABLE_SIZE * 2;
    const size_t end = data.size();
    if ((int8_t)data[p++] != USERMENU_COUNT) return 1019;
    std::vector<uint32_t> m[USERMENU_COUNT];
    for (int i = 0; i < USERMENU_COUNT; i++) {
        if (p >= end) return 1019;
        int n = (int8_t)data[p++];
        for (int j = 0; j < n; j++) {
            if (p + 4 > end) return 1019;
            uint32_t v = (uint32_t)data[p] | ((uint32_t)data[p + 1] << 8) | ((uint32_t)data[p + 2] << 16) | ((uint32_t)data[p + 3] << 24);
            if (!UserMenuItemValid(v)) return 1019;
            m[i].push_back(v);
            p += 4;
        }
    }
    if (p != end) return 1019;
    KeyTableDropRemoved(t);
    memcpy(table, t, sizeof(t));
    for (int i = 0; i < USERMENU_COUNT; i++) { UserMenuDropRemoved(m[i]); menus[i] = m[i]; }
    return 0;
}
