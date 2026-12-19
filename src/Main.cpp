// StirForge re-implementation - エントリーポイント
// 初期化・メインウィンドウの作成・コマンドライン引数のファイルを開く・メッセージループ・後始末。
// 各機能は src\core (データ・文字コード)、src\settings (設定・キー割り当て)、src\window (メインウィンドウ)、
// src\view (16 進表示)、src\dialogs (ダイアログ)、src\resources (リソース) にある。
#include "Frame.h"
#include "DialogTheme.h"

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nShow) {
    g_hInst = hInst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_UPDOWN_CLASS };
    InitCommonControlsEx(&icc);
    StartDialogThemes();
    LoadSettings();     // Setting.ini (無ければオリジナルのレジストリから引き継ぐ)

    // コマンドラインで指定されたファイル (「送る」・関連付け・EXE へのドロップ)
    std::vector<std::wstring> files;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; i < argc; i++) files.emplace_back(argv[i]);
        LocalFree(argv);
    }
    // 起動中の StirForge があればそちらの子ウィンドウで開き、この StirForge は起動しない。
    // ファイルを指定しない起動は、従来どおり新しく起動する (複数起動できる)
    if (g_set.openInRunning && Frame_PassToRunning(files)) {
        StopDialogThemes();
        CoUninitialize();
        return 0;
    }
    RecreateFont();

    if (!Frame_Create(nShow)) {
        MsgBox(nullptr, L"メインウィンドウの作成に失敗しました", MB_ICONSTOP);
        StopDialogThemes();
        CoUninitialize();
        return 1;
    }

    for (auto& f : files) OpenFile(f);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (Frame_PreTranslateMessage(m)) continue;   // モードレスダイアログ・キーアサイン・MDI のショートカット
        TranslateMessage(&m);
        DispatchMessageW(&m);
        Frame_AfterDispatch(m);
    }
    if (g_hFont) DeleteObject(g_hFont);
    StopDialogThemes();
    CoUninitialize();
    return (int)m.wParam;
}