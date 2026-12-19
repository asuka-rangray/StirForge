#include "DialogTheme.h"
#include "Frame.h"
#include <uxtheme.h>
#include <vsstyle.h>

namespace {
constexpr COLORREF surface = RGB(32,32,32), field = RGB(43,43,43);
constexpr COLORREF ink = RGB(225,225,225), muted = RGB(150,150,150);
HHOOK hook;
HBRUSH brushes[2];
constexpr UINT_PTR themeId = 1;

bool IsClass(HWND h, const wchar_t* expected) {
    wchar_t name[96]{};
    return GetClassNameW(h,name,_countof(name)) && !_wcsicmp(name,expected);
}

void PaintTabs(HWND h,HDC dc) {
    RECT client{};
    GetClientRect(h,&client);
    FillRect(dc,&client,DialogSurfaceBrush(false));
    int saved=SaveDC(dc);
    SelectObject(dc,(HFONT)SendMessageW(h,WM_GETFONT,0,0));
    SetBkMode(dc,TRANSPARENT);
    int current=TabCtrl_GetCurSel(h);
    for(int i=0;i<TabCtrl_GetItemCount(h);++i) {
        RECT r{}; wchar_t label[256]{};
        TCITEMW item{}; item.mask=TCIF_TEXT; item.pszText=label; item.cchTextMax=_countof(label);
        if(!TabCtrl_GetItemRect(h,i,&r) || !TabCtrl_GetItem(h,i,&item)) continue;
        FillRect(dc,&r,DialogSurfaceBrush(i!=current));
        SetTextColor(dc,i==current?RGB(255,255,255):ink);
        DrawTextW(dc,label,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        if(GetFocus()==h && TabCtrl_GetCurFocus(h)==i && !(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)) {
            InflateRect(&r,-2,-2);DrawFocusRect(dc,&r);
        }
    }
    RestoreDC(dc,saved);
}

LRESULT CALLBACK TabProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(g_set.darkMode && m==WM_PAINT) {
        PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);PaintTabs(h,dc);EndPaint(h,&ps);return 0;
    }
    if(g_set.darkMode && m==WM_PRINTCLIENT) {PaintTabs(h,(HDC)w);return 0;}
    return DefSubclassProc(h,m,w,l);
}

bool StringChoice(HWND h) {
    LONG style=GetWindowLongW(h,GWL_STYLE);
    if(IsClass(h,L"ListBox")) return (style & LBS_HASSTRINGS) && (style & LBS_OWNERDRAWFIXED);
    return IsClass(h,L"ComboBox") && (style & CBS_HASSTRINGS) && (style & CBS_OWNERDRAWFIXED);
}

void DrawChoice(const DRAWITEMSTRUCT& d) {
    bool combo=d.CtlType==ODT_COMBOBOX, selected=(d.itemState & ODS_SELECTED)!=0;
    bool disabled=(d.itemState & ODS_DISABLED)!=0;
    bool dark=g_set.darkMode;
    COLORREF bg=dark?(selected?RGB(36,85,126):field):GetSysColor(selected?COLOR_HIGHLIGHT:COLOR_WINDOW);
    COLORREF fg=disabled?muted:dark?(selected?RGB(255,255,255):ink):GetSysColor(selected?COLOR_HIGHLIGHTTEXT:COLOR_WINDOWTEXT);
    HDC dc=d.hDC;
    int saved=SaveDC(dc);
    SetDCBrushColor(dc,bg);
    FillRect(dc,&d.rcItem,(HBRUSH)GetStockObject(DC_BRUSH));
    if(d.itemID!=(UINT)-1) {
        int len=(int)SendMessageW(d.hwndItem,combo?CB_GETLBTEXTLEN:LB_GETTEXTLEN,d.itemID,0);
        if(len>=0) {
            std::wstring text(len+1,0);
            SendMessageW(d.hwndItem,combo?CB_GETLBTEXT:LB_GETTEXT,d.itemID,(LPARAM)text.data());
            RECT r=d.rcItem;r.left+=3;
            SetTextColor(dc,fg);SetBkMode(dc,TRANSPARENT);
            DrawTextW(dc,text.c_str(),len,&r,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_EXPANDTABS);
        }
    }
    if((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
        RECT r=d.rcItem;InflateRect(&r,-1,-1);DrawFocusRect(dc,&r);
    }
    RestoreDC(dc,saved);
}

LRESULT CALLBACK LabelProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(!g_set.darkMode || (m!=WM_PAINT && m!=WM_PRINTCLIENT)) return DefSubclassProc(h,m,w,l);
    PAINTSTRUCT ps{};
    HDC dc=m==WM_PAINT?BeginPaint(h,&ps):(HDC)w;
    // Let the control draw the native radio glyph, group border and focus state.
    DefSubclassProc(h,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    int saved=SaveDC(dc);
    RECT r{};GetClientRect(h,&r);
    HFONT font=(HFONT)SendMessageW(h,WM_GETFONT,0,0);
    if(font) SelectObject(dc,font);
    std::wstring label(GetWindowTextLengthW(h)+1,0);
    GetWindowTextW(h,label.data(),(int)label.size());
    bool group=(GetWindowLongW(h,GWL_STYLE)&BS_TYPEMASK)==BS_GROUPBOX;
    int dpi=GetDeviceCaps(dc,LOGPIXELSX);
    if(group) r.left+=MulDiv(8,dpi,96);
    else r.left+=MulDiv(16,dpi,96);
    UINT flags=DT_SINGLELINE|(group?DT_TOP:DT_VCENTER);
    if(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEACCEL) flags|=DT_HIDEPREFIX;
    RECT measured=r;DrawTextW(dc,label.c_str(),-1,&measured,flags|DT_CALCRECT);
    if(group) {r.right=std::min(r.right,measured.right+2);r.bottom=measured.bottom;}
    FillRect(dc,&r,DialogSurfaceBrush(false));
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,IsWindowEnabled(h)?ink:muted);
    DrawTextW(dc,label.c_str(),-1,&r,flags);
    if(!group && GetFocus()==h && !(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)) {
        r.right=std::min(r.right,measured.right+2);DrawFocusRect(dc,&r);
    }
    RestoreDC(dc,saved);
    if(m==WM_PAINT) EndPaint(h,&ps);
    return 0;
}

void PaintCombo(HWND h,HDC dc) {
    RECT client{};GetClientRect(h,&client);
    COMBOBOXINFO info{sizeof(info)};
    if(!GetComboBoxInfo(h,&info)) return;
    int saved=SaveDC(dc);
    const bool editable=(GetWindowLongW(h,GWL_STYLE) & 3)==CBS_DROPDOWN;
    if(editable) ExcludeClipRect(dc,info.rcItem.left,info.rcItem.top,info.rcItem.right,info.rcItem.bottom);
    FillRect(dc,&client,DialogSurfaceBrush(true));
    SelectObject(dc,GetStockObject(DC_PEN));SetDCPenColor(dc,GetFocus()==h?RGB(102,177,229):muted);
    SelectObject(dc,GetStockObject(NULL_BRUSH));Rectangle(dc,0,0,client.right,client.bottom);
    SelectObject(dc,(HFONT)SendMessageW(h,WM_GETFONT,0,0));
    DRAWITEMSTRUCT item{};item.CtlType=ODT_COMBOBOX;item.hwndItem=h;item.hDC=dc;
    item.rcItem=info.rcItem;item.itemID=(UINT)SendMessageW(h,CB_GETCURSEL,0,0);
    if(!IsWindowEnabled(h)) item.itemState|=ODS_DISABLED;
    if(GetFocus()==h && !(SendMessageW(h,WM_QUERYUISTATE,0,0)&UISF_HIDEFOCUS)) item.itemState|=ODS_FOCUS;
    if(!editable) DrawChoice(item);
    int x=(info.rcButton.left+info.rcButton.right)/2,y=(client.top+client.bottom)/2;
    int radius=std::max<int>(3,(info.rcButton.right-info.rcButton.left)/5);
    SetDCPenColor(dc,IsWindowEnabled(h)?ink:muted);
    MoveToEx(dc,x-radius,y-radius/2,nullptr);LineTo(dc,x,y+radius/2);LineTo(dc,x+radius+1,y-radius/2-1);
    RestoreDC(dc,saved);
}

LRESULT CALLBACK DialogProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(m==WM_DRAWITEM && l) {
        auto& d=*(DRAWITEMSTRUCT*)l;
        if((d.CtlType==ODT_LISTBOX || d.CtlType==ODT_COMBOBOX) && StringChoice(d.hwndItem)) {
            DrawChoice(d);return TRUE;
        }
    }
    if(g_set.darkMode) {
        if((m==WM_PAINT || m==WM_PRINTCLIENT) && IsClass(h,L"ComboBox") && StringChoice(h)) {
            PAINTSTRUCT ps{};
            HDC dc=m==WM_PAINT?BeginPaint(h,&ps):(HDC)w;
            PaintCombo(h,dc);
            if(m==WM_PAINT) EndPaint(h,&ps);
            return 0;
        }
        switch(m) {
        case WM_ERASEBKGND: {
            RECT r{};GetClientRect(h,&r);FillRect((HDC)w,&r,DialogSurfaceBrush(false));return TRUE;
        }
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORBTN: {
            bool input=m==WM_CTLCOLOREDIT || m==WM_CTLCOLORLISTBOX ||
                       (m==WM_CTLCOLORSTATIC && IsClass((HWND)l,L"Edit"));
            SetBkColor((HDC)w,input?field:surface);
            SetTextColor((HDC)w,IsWindowEnabled((HWND)l)?ink:muted);
            return (LRESULT)DialogSurfaceBrush(input);
        }
        case WM_NOTIFY: {
            auto hdr=(NMHDR*)l;
            if(hdr && hdr->code==NM_CUSTOMDRAW && IsClass(hdr->hwndFrom,WC_BUTTONW)) {
                auto draw=(NMCUSTOMDRAW*)hdr;
                if(draw->dwDrawStage==CDDS_PREPAINT) {
                    SetTextColor(draw->hdc,IsWindowEnabled(hdr->hwndFrom)?ink:muted);
                }
            }
            break;
        }
        }
    }
    return DefSubclassProc(h,m,w,l);
}

void ApplyControl(HWND h) {
    if(StringChoice(h)) {
        HDC dc=GetDC(h);
        auto font=(HFONT)SendMessageW(h,WM_GETFONT,0,0);
        auto old=font?SelectObject(dc,font):nullptr;
        TEXTMETRICW tm{};GetTextMetricsW(dc,&tm);
        int height=tm.tmHeight+std::max(2,MulDiv(2,GetDeviceCaps(dc,LOGPIXELSY),96));
        if(old) SelectObject(dc,old);
        ReleaseDC(h,dc);
        if(IsClass(h,L"ComboBox")) {
            SendMessageW(h,CB_SETITEMHEIGHT,0,height);
            SendMessageW(h,CB_SETITEMHEIGHT,(WPARAM)-1,height);
        } else SendMessageW(h,LB_SETITEMHEIGHT,0,height);
    }
    // Leave color/font previews and owner-drawn swatches to their dialog procedures.
    if(IsClass(h,L"#32770")) {
        SetWindowSubclass(h,DialogProc,themeId,0);
        DarkMode_ApplyToWindow(h);
    } else if(IsClass(h,WC_TABCONTROLW)) {
        SetWindowSubclass(h,TabProc,themeId,0);
    } else if(IsClass(h,WC_LISTVIEWW) || IsClass(h,WC_TREEVIEWW)) {
        DarkMode_ApplyToWindow(h);
        COLORREF bg=g_set.darkMode?field:GetSysColor(COLOR_WINDOW);
        COLORREF fg=g_set.darkMode?ink:GetSysColor(COLOR_WINDOWTEXT);
        if(IsClass(h,WC_LISTVIEWW)) {
            ListView_SetBkColor(h,bg);ListView_SetTextBkColor(h,bg);ListView_SetTextColor(h,fg);
        } else {TreeView_SetBkColor(h,bg);TreeView_SetTextColor(h,fg);}
    } else if(IsClass(h,L"ComboBox")) {
        DarkMode_ApplyToWindow(h);
        SetWindowSubclass(h,DialogProc,themeId,0);
        COMBOBOXINFO info{sizeof(info)};
        if(GetComboBoxInfo(h,&info) && info.hwndList) DarkMode_ApplyToWindow(info.hwndList);
    } else if(IsClass(h,L"Button") || IsClass(h,L"Edit") || IsClass(h,L"ListBox") ||
              IsClass(h,WC_HEADERW) || IsClass(h,TRACKBAR_CLASSW) || IsClass(h,UPDOWN_CLASSW)) {
        if(IsClass(h,L"Button")) {
            LONG kind=GetWindowLongW(h,GWL_STYLE)&BS_TYPEMASK;
            if(kind==BS_GROUPBOX || kind==BS_RADIOBUTTON || kind==BS_AUTORADIOBUTTON)
                SetWindowSubclass(h,LabelProc,themeId,0);
        }
        DarkMode_ApplyToWindow(h);
    }
}

LRESULT CALLBACK MessageBoxSurfaceProc(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    if(g_set.darkMode && (m==WM_PAINT || m==WM_PRINTCLIENT)) {
        PAINTSTRUCT ps{};
        HDC dc=m==WM_PAINT?BeginPaint(h,&ps):(HDC)w;
        RECT client{};
        GetClientRect(h,&client);
        int saved=SaveDC(dc);
        // The icon, message and buttons are separate native child windows.
        for(HWND child=GetWindow(h,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT)) {
            if(!(GetWindowLongW(child,GWL_STYLE)&WS_VISIBLE)) continue;
            RECT r{};
            GetWindowRect(child,&r);
            MapWindowPoints(nullptr,h,(POINT*)&r,2);
            ExcludeClipRect(dc,r.left,r.top,r.right,r.bottom);
        }
        FillRect(dc,&client,DialogSurfaceBrush(false));
        RestoreDC(dc,saved);
        if(m==WM_PAINT) EndPaint(h,&ps);
        return 0;
    }
    return DefSubclassProc(h,m,w,l);
}

BOOL CALLBACK ApplyChild(HWND h,LPARAM) {ApplyControl(h);return TRUE;}
void ApplyDialog(HWND h) {
    ApplyControl(h);
    EnumChildWindows(h,ApplyChild,0);
    RedrawWindow(h,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_FRAME);
}

LRESULT CALLBACK AfterDialogInit(int code,WPARAM w,LPARAM l) {
    if(code==HC_ACTION) {
        auto message=(CWPRETSTRUCT*)l;
        if(message->message==WM_INITDIALOG && IsClass(message->hwnd,L"#32770")) {
            if(g_creatingMessageBox)
                SetWindowSubclass(message->hwnd,MessageBoxSurfaceProc,themeId,0);
            ApplyDialog(message->hwnd);
        }
    }
    return CallNextHookEx(hook,code,w,l);
}
BOOL CALLBACK RefreshOne(HWND h,LPARAM) {
    if(IsClass(h,L"#32770")) ApplyDialog(h);
    return TRUE;
}
}

HBRUSH DialogSurfaceBrush(bool input) {
    HBRUSH& b=brushes[input?1:0];
    if(!b) b=CreateSolidBrush(input?field:surface);
    return b;
}

void StartDialogThemes() {
    hook=SetWindowsHookExW(WH_CALLWNDPROCRET,AfterDialogInit,nullptr,GetCurrentThreadId());
}
void StopDialogThemes() {
    if(hook) UnhookWindowsHookEx(hook);
    for(auto b:brushes) if(b) DeleteObject(b);
}
void RefreshDialogThemes() {
    EnumThreadWindows(GetCurrentThreadId(),RefreshOne,0);
    if(g_hFrame) EnumChildWindows(g_hFrame,RefreshOne,0);
}
