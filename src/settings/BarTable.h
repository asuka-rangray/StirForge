// StirForge - toolbar / status bar definitions (ツールバー / ステータスバー pages).
// Tables and formats follow the original Stirling 1.31:
//   registry "ToolBar"   = DWORD array of command IDs, 0 = separator
//   registry "StatusBar" = DWORD array of indicator IDs (0xE701..0xE716), the first entry is 0
//                          (the message pane)
#pragma once
#include <cstdint>
#include <vector>

// Toolbar buttons: command ID and its image in the original's toolbar bitmap (IDB_TOOLBAR).
struct TbDef { uint16_t cmd; uint8_t image; };
extern const TbDef kTbDefs[];
extern const int kTbDefCount;                  // 54
int TbImageOf(uint32_t cmd);                   // -1 when the command has no toolbar button
std::vector<uint32_t> ToolBarDefault();
bool ToolBarValid(const std::vector<uint32_t>& v);
void ToolBarDropRemoved(std::vector<uint32_t>& v);   // drops the buttons of removed functions (印刷系)

// Status bar items, in the order the original lists them on its ステータスバー page.
enum { SBI_CAPS = 0xE701, SBI_NUM, SBI_SCRL, SBI_OVR, SBI_REC, SBI_KANA, SBI_READONLY, SBI_MODIFIED,
       SBI_ADDR16, SBI_SIZE10, SBI_WORD16, SBI_DWORD16, SBI_CHARSET, SBI_ADDR10, SBI_BYTE10, SBI_WORD10,
       SBI_DWORD10, SBI_SIZE16, SBI_BYTE16, SBI_FLOAT, SBI_DOUBLE, SBI_BYTEORDER };
struct SbDef { uint16_t id; const wchar_t* name; const wchar_t* sample; };
extern const SbDef kSbDefs[];
extern const int kSbDefCount;                  // 20
const SbDef* SbDefOf(uint32_t id);             // nullptr for ids without an item (記録中 / カナ)
std::vector<uint32_t> StatusBarDefault();
bool StatusBarValid(const std::vector<uint32_t>& v);
