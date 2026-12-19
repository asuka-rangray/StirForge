// StirForge re-implementation - key assignment runtime: key dispatch, 2-stroke keys, user menus
#include "Frame.h"
#include "KeyMap.h"

bool IsCommandEnabledNow(int id);   // Frame.cpp

namespace {
const UINT_PTR kTwoStrokeTimer = 0x5354;
int s_pending = -1;     // pending 2-stroke function (0..3) or -1
int s_ticks = 0;
}

// ---------------------------------------------------------------------------
// Names

std::wstring FuncName(uint16_t code) {
    if (!FuncValid(code)) return L"";
    return LoadStr(5100 + FuncCat(code) * 100 + FuncIdx(code));
}

std::wstring KeyName(int key) { return key >= 0 && key < KEY_COUNT ? LoadStr(5000 + key) : L""; }

std::wstring KeyComboName(int index, bool compact) {
    int mod = index / 64, key = index % 64;
    static const wchar_t* prefix[4] = { L"", L"Shift + ", L"Ctrl + ", L"Ctrl + Shift + " };
    static const wchar_t* prefixC[4] = { L"", L"Shift+", L"Ctrl+", L"Ctrl+Shift+" };
    return std::wstring((compact ? prefixC : prefix)[mod & 3]) + KeyName(key);
}

std::wstring UserMenuName(int menu) {
    if (menu < UM_TWOSTROKE) return Fmt(L"メニュー%d", menu + 1);
    if (menu < UM_ESC) return Fmt(L"２ストローク機能%d", menu - UM_TWOSTROKE + 1);
    return menu == UM_ESC ? L"Esc メニュー" : L"コンテキストメニュー";
}

std::wstring MenuItemText(uint32_t item) {
    std::wstring name = FuncName(MenuItemFunc(item));
    wchar_t a = MenuItemAccel(item);
    if (!a) return name;
    std::wstring acc = a == L'&' ? L"(&&)" : std::wstring(L"(&") + a + L")";
    size_t dots = name.size() >= 3 && name.compare(name.size() - 3, 3, L"...") == 0 ? name.size() - 3 : name.size();
    return name.substr(0, dots) + acc + name.substr(dots);
}

// ---------------------------------------------------------------------------
// Execution

static POINT PopupPoint() {
    POINT pt;
    HexView* v = ActiveView();
    if (v && GetFocus() == v->hwnd && GetCaretPos(&pt)) {
        pt.y += g_cellH;
        ClientToScreen(v->hwnd, &pt);
        return pt;
    }
    if (v) {
        RECT r; GetWindowRect(v->hwnd, &r);
        return POINT{ r.left + 20, r.top + 40 };
    }
    GetCursorPos(&pt);
    return pt;
}

void KeyMap_Execute(uint16_t code) {
    if (!code || !FuncValid(code)) return;
    if (FuncCat(code) == FUNC_CAT_MENU) {
        int i = FuncIdx(code);
        if (i < UM_TWOSTROKE) KeyMap_ShowUserMenu(i);
        else KeyMap_StartTwoStroke(i - UM_TWOSTROKE);
        return;
    }
    UINT cmd = FuncCommand(code);
    if (!cmd) return;
    if (!IsCommandEnabledNow((int)cmd)) { MessageBeep(MB_OK); return; }
    SendMessageW(g_hFrame, WM_COMMAND, MAKEWPARAM(cmd, 1), 0);
}

void KeyMap_ShowUserMenu(int menu, const POINT* screenPt) {
    if (menu < 0 || menu >= USERMENU_COUNT) return;
    const std::vector<uint32_t>& items = g_set.userMenus[menu];
    if (items.empty()) { MessageBeep(MB_OK); return; }
    HMENU pm = CreatePopupMenu();
    bool lastSep = true;
    for (size_t i = 0; i < items.size(); i++) {
        uint32_t it = items[i];
        if (MenuItemFunc(it) == 0) {
            if (!lastSep) AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
            lastSep = true;
            continue;
        }
        uint16_t f = MenuItemFunc(it);
        UINT cmd = FuncCommand(f);
        bool en = FuncCat(f) == FUNC_CAT_MENU || IsCommandEnabledNow((int)cmd);
        AppendMenuW(pm, MF_STRING | (en ? 0 : MF_GRAYED), (UINT_PTR)(i + 1), MenuItemText(it).c_str());
        lastSep = false;
    }
    POINT pt = screenPt ? *screenPt : PopupPoint();
    SetForegroundWindow(g_hFrame);
    int r = (int)TrackPopupMenu(pm, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD, pt.x, pt.y, 0, g_hFrame, nullptr);
    DestroyMenu(pm);
    if (r > 0 && (size_t)r <= items.size()) KeyMap_Execute(MenuItemFunc(items[r - 1]));
}

static void EndTwoStroke() {
    KillTimer(g_hFrame, kTwoStrokeTimer);
    s_pending = -1;
    s_ticks = 0;
    UpdateStatusBar();
}

static void CALLBACK TwoStrokeTimer(HWND, UINT, UINT_PTR, DWORD) {
    if (s_pending < 0) { KillTimer(g_hFrame, kTwoStrokeTimer); return; }
    if (++s_ticks < g_set.twoStrokeTimeout) return;
    int n = s_pending;
    EndTwoStroke();
    KeyMap_ShowUserMenu(UM_TWOSTROKE + n);   // timed out: show the menu
}

void KeyMap_StartTwoStroke(int n) {
    if (n < 0 || n > 3) return;
    if (g_set.twoStrokeTimeout <= 0) { KeyMap_ShowUserMenu(UM_TWOSTROKE + n); return; }
    s_pending = n;
    s_ticks = 0;
    SetTimer(g_hFrame, kTwoStrokeTimer, 500, TwoStrokeTimer);
    if (g_hStatus) SendMessageW(g_hStatus, SB_SETTEXTW, 0, (LPARAM)(UserMenuName(UM_TWOSTROKE + n) + L" ...").c_str());
}

bool KeyMap_TwoStrokePending() { return s_pending >= 0; }

static bool OnSecondStroke(UINT vk) {
    if (vk == VK_ESCAPE) { EndTwoStroke(); return true; }
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN ||
        vk == VK_PROCESSKEY || vk == VK_CAPITAL || vk == VK_KANJI || vk == VK_CONVERT || vk == VK_NONCONVERT)
        return true;
    wchar_t ch = (wchar_t)MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0x7FFF;
    const std::vector<uint32_t>& items = g_set.userMenus[UM_TWOSTROKE + s_pending];
    for (uint32_t it : items) {
        wchar_t a = MenuItemAccel(it);
        if (!a || !MenuItemFunc(it)) continue;
        if ((UINT)towupper(a) == vk || (ch && towupper(ch) == towupper(a))) {
            EndTwoStroke();
            KeyMap_Execute(MenuItemFunc(it));
            return true;
        }
    }
    return true;   // unmatched keys are swallowed until the timeout (as the original)
}

static bool IsMainWindowFocus(HWND focus, bool& inPane) {
    inPane = false;
    if (!focus) return false;
    if (focus == g_hFrame || focus == g_hMDIClient) return true;
    HWND top = GetAncestor(focus, GA_ROOT);
    if (top != g_hFrame) return false;
    wchar_t cls[32] = {};
    GetClassNameW(focus, cls, 32);
    if (lstrcmpiW(cls, L"Edit") == 0 || lstrcmpiW(cls, L"ComboBox") == 0) return false;
    if (lstrcmpiW(cls, L"StirForgeView") == 0) return true;
    inPane = true;   // output / struct panes
    return true;
}

bool KeyMap_PreTranslate(MSG& m) {
    if (m.message != WM_KEYDOWN && m.message != WM_SYSKEYDOWN) return false;
    UINT vk = (UINT)m.wParam;
    bool inPane;
    if (!IsMainWindowFocus(GetFocus(), inPane)) return false;
    if (s_pending >= 0) return OnSecondStroke(vk);
    if (m.message == WM_SYSKEYDOWN || GetKeyState(VK_MENU) < 0) return false;   // Alt combinations are not assignable
    int key = VkToKey(vk);
    if (key < 0) return false;
    if (inPane && !(vk >= VK_F1 && vk <= VK_F12)) return false;
    int mod = (GetKeyState(VK_SHIFT) < 0 ? 1 : 0) | (GetKeyState(VK_CONTROL) < 0 ? 2 : 0);
    uint16_t code = g_set.keyTable[mod * 64 + key];
    if (!code) return false;      // not assigned: default handling of the view
    KeyMap_Execute(code);
    return true;
}

// ---------------------------------------------------------------------------
// Menu item texts: "name\tCtrl+S"

static std::wstring ShortcutFor(UINT cmd) {
    uint16_t f = CommandFunc(cmd);
    if (f) {
        // prefer plain / Ctrl keys, then Shift, then Ctrl+Shift
        static const int order[4] = { 0, 2, 1, 3 };
        for (int o : order)
            for (int k = 0; k < KEY_COUNT; k++)
                if (g_set.keyTable[o * 64 + k] == f) return KeyComboName(o * 64 + k, true);
    }
    if (cmd == ID_EDIT_CHARMODE) return L"Tab";   // handled by the view itself
    return L"";
}

void KeyMap_UpdateMenuText(HMENU menu) {
    if (!menu) return;
    for (int i = 0, n = GetMenuItemCount(menu); i < n; i++) {
        HMENU sub = GetSubMenu(menu, i);
        if (sub) { KeyMap_UpdateMenuText(sub); continue; }
        UINT id = GetMenuItemID(menu, i);
        if (id == 0 || id == (UINT)-1 || id >= 0xFF00) continue;
        if (id >= ID_FILE_MRU_FIRST && id <= ID_FILE_MRU_LAST) continue;
        wchar_t buf[256] = {};
        MENUITEMINFOW mi{ sizeof(mi) };
        mi.fMask = MIIM_STRING;
        mi.dwTypeData = buf;
        mi.cch = _countof(buf);
        if (!GetMenuItemInfoW(menu, i, TRUE, &mi)) continue;
        std::wstring text = buf;
        size_t tab = text.find(L'\t');
        if (tab != std::wstring::npos) text.resize(tab);
        std::wstring sc = ShortcutFor(id);
        if (!sc.empty()) text += L"\t" + sc;
        MENUITEMINFOW set{ sizeof(set) };
        set.fMask = MIIM_STRING;
        set.dwTypeData = &text[0];
        SetMenuItemInfoW(menu, i, TRUE, &set);
    }
}
