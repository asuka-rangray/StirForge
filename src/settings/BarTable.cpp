// Toolbar / status bar tables taken from the original Stirling.exe:
//   button table  VA 0x4B6AD0 (54 x {command, image})
//   default bar   VA 0x4B6A50 (31 entries)
//   status bar default and validation: functions 0x42572E / 0x4257D0
#include "BarTable.h"
#include "resource.h"
#include <algorithm>

const TbDef kTbDefs[] = {
    { ID_FILE_NEW, 0 }, { ID_FILE_OPEN, 1 }, { ID_FILE_CLOSE, 2 }, { ID_FILE_SAVE, 3 }, { ID_FILE_SAVE_AS, 4 },
    { ID_FILE_SAVECLOSE, 5 }, { ID_FILE_SAVEALL, 6 }, { ID_APP_EXIT, 8 },
    { ID_JUMP_TOP, 9 }, { ID_JUMP_END, 10 }, { ID_JUMP_ADDRESS, 11 }, { ID_JUMP_LASTCHANGE, 12 },
    { ID_SEL_TOP, 13 }, { ID_SEL_END, 14 }, { ID_EDIT_SELECT_ALL, 15 }, { ID_EDIT_UNDO, 16 }, { ID_EDIT_REDO, 17 },
    { ID_EDIT_CUT, 18 }, { ID_EDIT_COPY, 19 }, { ID_EDIT_PASTE, 20 }, { ID_EDIT_READONLY, 21 },
    { ID_EDIT_INSMODE, 22 }, { ID_EDIT_CHARMODE, 23 }, { ID_EDIT_DELETESEL, 24 }, { ID_EDIT_FILL, 25 },
    { ID_EDIT_REVERT, 26 }, { ID_EDIT_STRUCT, 27 }, { ID_EDIT_FIND, 28 }, { ID_SEARCH_MISMATCH, 29 },
    { ID_SEARCH_NEXT, 30 }, { ID_SEARCH_PREV, 31 }, { ID_EDIT_REPLACE, 32 }, { ID_SEARCH_COMPARE, 33 },
    { ID_SEARCH_BGREP, 34 }, { ID_WINDOW_NEW, 35 }, { ID_WINDOW_CASCADE, 36 }, { ID_WINDOW_TILE_HORZ, 37 },
    { ID_WINDOW_TILE_VERT, 38 }, { ID_WINDOW_ARRANGE, 39 }, { ID_WINDOW_NEXT, 40 }, { ID_WINDOW_LIST, 41 },
    { ID_WINDOW_ADJUST, 42 }, { ID_MARK_TOGGLE, 43 }, { ID_MARK_NEXT, 44 }, { ID_MARK_PREV, 45 },
    { ID_MARK_LIST, 46 }, { ID_TOOL_RUN, 47 }, { ID_HELP_TOPICS, 48 },
    { ID_MARK2_TOGGLE, 50 }, { ID_MARK3_TOGGLE, 51 }, { ID_FILE_DUMP, 52 },
    // 印刷 (7)、印刷プレビュー (49)、範囲を指定して印刷 (53) のボタンは印刷機能とともに削除
};
const int kTbDefCount = (int)(sizeof(kTbDefs) / sizeof(kTbDefs[0]));

int TbImageOf(uint32_t cmd) {
    for (int i = 0; i < kTbDefCount; i++) if (kTbDefs[i].cmd == cmd) return kTbDefs[i].image;
    return -1;
}

std::vector<uint32_t> ToolBarDefault() {
    return { ID_FILE_NEW, ID_FILE_OPEN, ID_FILE_SAVE, 0, ID_EDIT_UNDO, ID_EDIT_REDO, 0,
             ID_EDIT_CUT, ID_EDIT_COPY, ID_EDIT_PASTE, ID_EDIT_READONLY, ID_EDIT_STRUCT, 0,
             ID_EDIT_FIND, ID_SEARCH_MISMATCH, ID_SEARCH_NEXT, ID_SEARCH_PREV, ID_EDIT_REPLACE,
             ID_SEARCH_COMPARE, ID_SEARCH_BGREP, 0, ID_JUMP_TOP, ID_JUMP_END, ID_JUMP_ADDRESS, 0,
             ID_MARK_TOGGLE, ID_MARK_NEXT, ID_MARK_PREV, 0, ID_HELP_TOPICS };
}

void ToolBarDropRemoved(std::vector<uint32_t>& v) {
    auto removed = [](uint32_t c) { return c == ID_FILE_PRINT || c == ID_FILE_PRINT_PREVIEW || c == ID_FILE_PRINT_RANGE; };
    if (std::none_of(v.begin(), v.end(), removed)) return;
    std::vector<uint32_t> r;
    for (uint32_t c : v) {
        if (removed(c)) continue;
        if (c == 0 && (r.empty() || r.back() == 0)) continue;     // separators left at the start or doubled
        r.push_back(c);
    }
    while (!r.empty() && r.back() == 0) r.pop_back();
    v = r;
}

bool ToolBarValid(const std::vector<uint32_t>& v) {
    for (uint32_t c : v) if (c != 0 && TbImageOf(c) < 0) return false;
    return true;
}

// Names: strings of the original's CStatusbarProperty; samples: its indicator strings (59137..).
const SbDef kSbDefs[] = {
    { SBI_CAPS, L"Caps Lock 表示", L"CAP" },
    { SBI_NUM, L"Num Lock 表示", L"NUM" },
    { SBI_SCRL, L"Scroll Lock 表示", L"SCRL" },
    { SBI_OVR, L"挿入／上書表示", L"上書" },
    { SBI_READONLY, L"編集禁止表示", L"編禁" },
    { SBI_MODIFIED, L"変更有表示", L"更新" },
    { SBI_SIZE10, L"ドキュメントサイズ（10進）表示", L"9,999,999,999 Bytes" },
    { SBI_SIZE16, L"ドキュメントサイズ（16進）表示", L"0xBBBBBBBB Bytes" },
    { SBI_ADDR10, L"アドレス表示（10進）", L"9999999999" },
    { SBI_ADDR16, L"アドレス表示（16進）", L"0xBBBBBBBB" },
    { SBI_BYTE10, L"BYTE値表示（10進）", L"B : 999" },
    { SBI_BYTE16, L"BYTE値表示（16進）", L"B : 0xBB" },
    { SBI_WORD10, L"WORD値表示（10進）", L"W : 99999" },
    { SBI_WORD16, L"WORD値表示（16進）", L"W : 0xBBBB" },
    { SBI_DWORD10, L"DWORD値表示（10進）", L"DW : 9999999999" },
    { SBI_DWORD16, L"DWORD値表示（16進）", L"DW : 0xBBBBBBBB" },
    { SBI_FLOAT, L"float値表示", L"f : -9.999999e+99" },
    { SBI_DOUBLE, L"double値表示", L"d : -9.999999999999999e+999" },
    { SBI_CHARSET, L"キャラクターセット表示", L"SHIFT_JIS" },
    { SBI_BYTEORDER, L"バイトオーダー表示", L"Little Endian" },
};
const int kSbDefCount = (int)(sizeof(kSbDefs) / sizeof(kSbDefs[0]));

const SbDef* SbDefOf(uint32_t id) {
    for (int i = 0; i < kSbDefCount; i++) if (kSbDefs[i].id == id) return &kSbDefs[i];
    return nullptr;
}

std::vector<uint32_t> StatusBarDefault() {
    return { 0, SBI_ADDR16, SBI_MODIFIED, SBI_READONLY, SBI_OVR, SBI_SIZE10, SBI_CHARSET };
}

bool StatusBarValid(const std::vector<uint32_t>& v) {
    for (size_t i = 0; i < v.size(); i++) {
        if (i == 0) { if (v[i] != 0) return false; }
        else if (v[i] < SBI_CAPS || v[i] > SBI_BYTEORDER) return false;
    }
    return true;
}
