// StirForge re-implementation - common declarations
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <imm.h>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <algorithm>
#include "resource.h"

// ---------------------------------------------------------------------------
// Enumerations
// CS_UTF8 is an addition (not in the original); it comes last so stored values keep their meaning.
enum Charset { CS_ASCII = 0, CS_SJIS, CS_EUC, CS_UNICODE, CS_EBCDIC, CS_EBCDIK, CS_UTF8, CS_COUNT };
enum ByteOrder { BO_LITTLE = 0, BO_BIG = 1 };
enum ColorKind {
    CK_HEADER = 0, CK_ADDRESS, CK_DATA, CK_MARK1, CK_MARK2, CK_MARK3,
    CK_COMPARE, CK_STRUCT, CK_HILITE, CK_COUNT
};

struct ColorPair { COLORREF text; COLORREF back; };

// Per-extension settings (拡張子別設定)
struct ExtSetting {
    std::wstring comment;
    int lineSize = 16;
    bool disableOpen = false;
    bool insertOpen = false;
    bool charOpen = false;
    int charset = CS_SJIS;
    int byteOrder = BO_LITTLE;
};

// ---------------------------------------------------------------------------
// Settings (環境設定) - value names follow the original registry layout
struct Settings {
    ColorPair colors[CK_COUNT];           // 現在の配色（ダークモードのときはダーク用の配色）
    ColorPair altColors[CK_COUNT];        // もう一方の配色（ダークモードでないときはダーク用）
    bool darkMode = false;                // ダークモード（追加機能）
    int toolbarIconWidth = 24;            // ツールバーのアイコン幅 (96 DPI での論理ドット。小 16・通常 24・大 32)（追加機能）
    bool hwRender = true;                 // ドキュメントをハードウェア描画 (Direct2D) で表示する（追加機能）
    LOGFONTW font{};
    // 表示状態
    int lineSize = 16;
    bool scrollAddress = false;
    bool disableOpen = false;
    bool insertOpen = false;
    bool charOpen = false;
    int charset = CS_SJIS;
    int addressBase = 16;
    int byteOrder = BO_LITTLE;
    // 編集１
    int scrollLines = 3;
    bool overwritePaste = true;
    bool searchFailMessage = true;
    bool enableEscMenu = false;
    bool escCancelSelect = true;
    bool clearSelect = false;
    bool clearUndo = false;
    bool showSubCaret = true;
    bool selectBoth = true;
    bool realTimeImage = true;
    int twoStrokeTimeout = 2;          // ２ストロークキーのタイムアウト (0.5 sec units, 0..10)
    // キーアサイン / ユーザーメニュー (see KeyMap.h)
    uint16_t keyTable[256]{};
    std::vector<uint32_t> userMenus[15];
    std::vector<uint32_t> toolBar;     // registry "ToolBar": command IDs, 0 = separator
    std::vector<uint32_t> statusBar;   // registry "StatusBar": indicator IDs, first entry 0
    // 編集２
    int mruNum = 8;
    bool restoreCaret = false;
    bool autoSetSEAddress = false;
    bool alwaysEditNew = true;
    bool autoInsert = true;
    bool dynamicMark = true;
    // ファイル
    bool backup = false;
    int backupGen = 1;
    bool useBackupFolder = false;
    std::wstring backupFolder;
    int exclusive = 0; // 0:none 1:deny write 2:deny read/write
    bool openLinkFile = false;
    bool openInRunning = true;            // ファイル指定で起動したときは起動中の StirForge で開く（追加機能）
    bool useHomeFolder = false;
    std::wstring homeFolder;
    // ウィンドウ
    int placementMode = 1; // 0:none 1:last 2:maximize 3:specified
    RECT windowRect{ CW_USEDEFAULT, CW_USEDEFAULT, 0, 0 };
    bool windowMaximized = false;
    bool maximizeDoc = false;
    bool fullPath = true;
    bool showToolBar = true;
    bool showStatusBar = true;
    bool structBarTop = false;
    bool showOutput = false;
    bool showBitImage = false;
    int bitImageDepth = 1;
    bool reflectBitImage = false;
    // ビットイメージ: ドッキング可能 (DockingBitImage) のときはフレームの左右にドッキングでき、
    // そうでないときは常にフローティングウィンドウで表示する
    bool dockBitImage = true;
    bool bitImageDocked = true;           // ドッキング可能なときの現在の状態
    int bitImageSide = 1;                 // 0: 左 1: 右
    RECT bitImageFloat{ 0, 0, 0, 0 };     // フローティング時の位置・サイズ（スクリーン座標、未設定は 0）
    // 構造体編集バー
    int structStatus = 1;                 // ステータス表示 (StructEditStatusPlacement) 0: 上 1: 下 2: 非表示
    bool keepItemRatio = false;           // アイテム幅の比率を保持 (SaveItemRatio)
    std::vector<int> structColWidths;     // 各アイテム（シンボル名・値・オフセット・型）の幅（96 dpi 換算）
    std::vector<uint8_t> hiliteCodes;
    // histories
    std::vector<std::wstring> searchHist, replaceHist, execHist, bgrepTypeHist;
    bool searchHexMode = true, replaceHexMode = true;
    int bgrepCharset = CS_SJIS;
    std::wstring bgrepFolder;
    bool bgrepSub = true, bgrepExceptSys = true;
    std::map<std::wstring, ExtSetting> ext;
    std::vector<std::wstring> mru;
};

extern Settings g_set;
void LoadSettings();
void SaveSettings();
// Setting.ini（既定は EXE と同じフォルダ）。テスト用に保存先と「オリジナル」のレジストリキーを変更できる
void SetSettingsLocation(const std::wstring& iniPath, const std::wstring& originalRegKey);
std::wstring SettingsFilePath();
void ResetColorsAndFont(Settings& s);           // 現在の配色（ライト/ダーク）とフォントを初期値に戻す
void DefaultColors(ColorPair* c, bool dark);    // 初期配色
void AddHistory(std::vector<std::wstring>& h, const std::wstring& s, size_t max = 16);
bool LoadCaretMemory(const std::wstring& path, uint64_t& addr);
void SaveCaretMemory(const std::wstring& path, uint64_t addr);

// ---------------------------------------------------------------------------
// Charset helpers (Charset.cpp)
extern const unsigned char kEbcdicToAscii[256];
extern const unsigned char kEbcdikToJis8[256];
extern const unsigned char kAsciiToEbcdic[256];
extern const unsigned char kJis8ToEbcdik[256];
const wchar_t* CharsetName(int cs);       // "SHIFT_JIS" etc. (status bar)
bool IsWideChar(wchar_t c);                // drawn in two cells
bool IsWideCodePoint(uint32_t cp);         // same for any code point (non-BMP: always)
bool IsInvisibleCodePoint(uint32_t cp);    // ZWJ / variation selectors / tags: no glyph of their own
std::wstring CodePointToString(uint32_t cp);
// Decodes one character; cp = 0 when it is not displayable (shown as '.'). Returns its byte length.
int DecodeCodePoint(const uint8_t* p, size_t avail, int cs, int bo, uint32_t& cp, bool& wide);
inline bool IsSjisLead(uint8_t b) { return (b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC); }
inline bool IsSjisTrail(uint8_t b) { return b >= 0x40 && b <= 0xFC && b != 0x7F; }
inline bool IsEucByte(uint8_t b) { return b >= 0xA1 && b <= 0xFE; }
// Decodes one display unit at data[0..avail). Returns number of bytes consumed (1 or 2),
// sets ch (0 => not printable, shown as '.') and wide (true => occupies 2 cells).
int DecodeChar(const uint8_t* p, size_t avail, int cs, int bo, bool unicodeAligned, wchar_t& ch, bool& wide);
std::vector<uint8_t> EncodeString(const std::wstring& s, int cs, int bo);
std::wstring DecodeBytes(const uint8_t* p, size_t n, int cs, int bo);
bool ParseHexBytes(const std::wstring& s, std::vector<uint8_t>& out);
std::wstring ToHexString(const uint8_t* p, size_t n, bool spaces);
bool ParseNumber(const std::wstring& s, int base, uint64_t& out);

// ---------------------------------------------------------------------------
// Utility
extern HINSTANCE g_hInst;
extern HWND g_hFrame;
extern HWND g_hMDIClient;
std::wstring LoadStr(UINT id);
std::wstring Fmt(const wchar_t* fmt, ...);
extern thread_local bool g_creatingMessageBox;
int MsgBox(HWND owner, const std::wstring& text, UINT flags = MB_OK | MB_ICONINFORMATION);
std::wstring GetDlgText(HWND dlg, int id);
std::wstring ExeDir();
std::wstring FileNameOf(const std::wstring& path);
std::wstring ToLower(std::wstring s);
void CenterWindow(HWND hwnd, HWND parent);
void FillCombo(HWND combo, const std::vector<std::wstring>& items);
bool BrowseFolder(HWND owner, const wchar_t* title, std::wstring& folder);

// Output pane
void OutputAdd(const std::wstring& line);
void OutputClear();
void OutputShow(bool show);
