// StirForge re-implementation - frame / module interfaces
#pragma once
#include "HexView.h"

extern HWND g_hStatus;
extern HWND g_hToolbar;

// Frame.cpp
HWND Frame_Create(int nShow);                  // メインウィンドウを作って表示する (失敗時 nullptr)
bool Frame_PreTranslateMessage(MSG& m);        // メッセージループ: 配る前の処理 (処理したら true)
void Frame_AfterDispatch(const MSG& m);        // メッセージループ: 配った後の処理
bool Frame_PassToRunning(const std::vector<std::wstring>& files);   // 起動中の StirForge にファイルを渡す (渡せたら true)
HexView* OpenFile(const std::wstring& path, bool allowDuplicate = false);
HexView* NewDocument();
bool SaveDocument(Document* doc, bool saveAs, HWND owner);
bool QueryCloseDocument(Document* doc, HWND owner);
void AddToMRU(const std::wstring& path);
void LayoutFrame();
void RegisterModeless(HWND h);
void UnregisterModeless(HWND h);
bool GetOpenFile(HWND owner, std::wstring& path, const wchar_t* title = nullptr);
bool GetSaveFile(HWND owner, std::wstring& path, const wchar_t* title = nullptr, const wchar_t* defExt = nullptr);
void ActivateView(HexView* v);
bool IsCommandEnabledNow(int id);
void RefreshMenuShortcuts();
SIZE ToolbarImageSize();
HIMAGELIST CreateToolbarImageList(SIZE size, bool disabled = false, bool dark = false);  // the 54 toolbar images
std::wstring CommandTitle(UINT cmd);           // function name without "(&X)"
void RebuildToolbar();                         // after g_set.toolBar changed
void EnableStatusBarTheme(HWND bar);
void RebuildStatusBar();                       // after g_set.statusBar changed
std::wstring HelpFilePath();                   // exe と同じフォルダの StirForge.chm
void ShowHelp(const wchar_t* page = nullptr);  // ヘルプを開く（page: "new.htm" など）
void CloseHelp();                              // 開いているヘルプウィンドウをすべて閉じる

// Dialogs.cpp
void DoFindDialog(int mode, bool upward = false, bool modal = false);   // 0: find, 1: replace, 2: mismatch
bool SearchAgain(bool forward);
void DoGotoDialog();
void DoFillDialog();
void DoCompareDialog();
void DoMarkList();
void DoWindowList();
void DoSyncScroll();
void DoDumpSave();
void DoSelectRange();
void DoSaveSelection();
void DoSettings();
void DoExtSettings();
void DoRunDialog();
void DoAbout();
void CheckFileChanged();

// Bgrep.cpp
void DoBgrep();

// Panes.cpp (output pane, bit image pane)
HWND Output_Create(HWND parent);
HWND Output_Hwnd();
void Output_Command(int id);
HWND BitImage_Create(HWND parent);
HWND BitImage_Hwnd();
void BitImage_Update(bool force);
int  BitImage_Width();
void BitImage_ApplyDockMode();         // after DockingBitImage changed
void BitImage_SetDock(bool docked, int side);   // side: 0 left, 1 right
void BitImage_ShowDeferred();          // shows a floating bit image once the frame is visible
bool BitImage_IsDocked();              // shown inside the frame (not floating)
void StructPane_ApplySettings();       // after the structure edit bar settings changed
void DarkMode_Apply();                 // ダークモードの切り替えを画面全体に反映する
void DarkMode_ApplyToWindow(HWND h);   // 個々のウィンドウ（スクロールバー・タイトルバー）に反映する
COLORREF WorkspaceColor();             // MDI 背景・ビットイメージの余白の色
void StructPane_SaveLayout();          // stores the item widths in g_set
void StructPane_UpdateStatus();        // 編集禁止 / キャラクターセット / バイトオーダー of the bar's status

// StructEdit.cpp
HWND StructPane_Create(HWND parent);
HWND StructPane_Hwnd();
void StructPane_Show(bool show);
bool StructPane_Visible();
void StructPane_SetAddress(Document* doc, size_t addr);
void StructPane_OnCaret(HexView* v);
void StructPane_OnEdited(Document* doc);
void StructPane_DocClosed(Document* doc);
void StructPane_Command(int id);
