// StirForge - key assignment (キーアサイン), user menus and 2-stroke keys
//
// Layout follows the original Stirling 1.31:
//  * A function is a 16-bit code: high byte = category (0..7), low byte = index in the category.
//    Code 0 means "なし" (not assigned / separator).
//  * The key table has 256 entries: index = modifier * 64 + key, where modifier is
//    0: none, 1: Shift, 2: Ctrl, 3: Ctrl+Shift and key is 0..58 (F1..F12, @, A..Z, ..., Tab).
//    It is stored as the 512 byte binary registry value "KeyAssign".
//  * 15 user menus (メニュー1-10, ２ストローク機能1-3, Esc メニュー, コンテキストメニュー).
//    Each item is a DWORD: low word = function code (0 = separator), high word = accelerator character.
//  * KDF file: "StirlingKeyDefineFile Ver.1.00" + key table (512 bytes) + BYTE 15 +
//    for each menu: BYTE item count + count * DWORD.
#pragma once
#include "App.h"

constexpr int KEY_COUNT = 59;
constexpr int KEYTABLE_SIZE = 256;
constexpr int FUNC_CATS = 8;
constexpr int USERMENU_COUNT = 15;
constexpr int UM_TWOSTROKE = 10;   // 10..12
constexpr int UM_ESC = 13;
constexpr int UM_CONTEXT = 14;
constexpr int FUNC_CAT_MENU = 5;

extern const int kFuncCount[FUNC_CATS];

inline int FuncCat(uint16_t c) { return c >> 8; }
inline int FuncIdx(uint16_t c) { return c & 0xFF; }
inline uint16_t MakeFunc(int cat, int idx) { return (uint16_t)((cat << 8) | idx); }
inline uint16_t MenuItemFunc(uint32_t item) { return (uint16_t)(item & 0xFFFF); }
inline wchar_t MenuItemAccel(uint32_t item) { return (wchar_t)((item >> 16) & 0xFF); }
inline uint32_t MakeMenuItem(uint16_t func, wchar_t accel) { return (uint32_t)func | ((uint32_t)(accel & 0xFF) << 16); }

bool FuncValid(uint16_t code);
// Functions of the original that this program removed (印刷系). Their codes stay valid so that key tables,
// user menus and KDF files of the original still load; they are dropped when loaded and never listed.
bool FuncRemoved(uint16_t code);
void KeyTableDropRemoved(uint16_t* t);
void UserMenuDropRemoved(std::vector<uint32_t>& m);
uint16_t FuncDisplayCode(int cat, int pos);   // display order inside a category (as the original)
UINT FuncCommand(uint16_t code);              // menu command ID executed by a function (0: none)
uint16_t CommandFunc(UINT cmd);               // reverse lookup (0: none)
int VkToKey(UINT vk);                         // -1 when the key cannot be assigned
UINT KeyToVk(int key);

void KeyTableOriginalDefault(uint16_t* t);    // defaults of the original Stirling
void KeyTableDefault(uint16_t* t);            // original defaults + common Windows shortcuts in empty slots
bool KeyTableValid(const uint16_t* t);
bool UserMenuItemValid(uint32_t item);
void UserMenuDefaultContext(std::vector<uint32_t>& m);

std::vector<uint8_t> KdfSerialize(const uint16_t* table, const std::vector<uint32_t>* menus);
// returns 0 on success, otherwise the string ID of the error message (1019)
int KdfParse(const std::vector<uint8_t>& data, uint16_t* table, std::vector<uint32_t>* menus);

// ---- UI side (KeyMap.cpp) ----
std::wstring FuncName(uint16_t code);
std::wstring KeyName(int key);
std::wstring KeyComboName(int index, bool compact = false);   // "Ctrl + Shift + F1" / "Ctrl+Shift+F1"
std::wstring UserMenuName(int menu);
std::wstring MenuItemText(uint32_t item);                     // text shown in a popup ("切り取り(&T)")

bool KeyMap_PreTranslate(MSG& m);         // call from the message loop; true when the key was consumed
void KeyMap_Execute(uint16_t code);
void KeyMap_ShowUserMenu(int menu, const POINT* screenPt = nullptr);
void KeyMap_StartTwoStroke(int n);        // n: 0..2 = ２ストローク機能, 3 = Esc メニュー
bool KeyMap_TwoStrokePending();
void KeyMap_UpdateMenuText(HMENU menu);   // shows the assigned keys after the menu item texts
