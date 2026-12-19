// StirForge re-implementation - BGREP (search binary data in many files)
#include "Frame.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <functional>

extern size_t g_bgrepPatternLen;

namespace {
const UINT WM_BG_FILE = WM_APP + 21;
const UINT WM_BG_DONE = WM_APP + 22;

struct Job {
    std::vector<uint8_t> pattern;
    std::vector<std::wstring> specs;
    std::wstring folder;
    bool sub = true, exceptSys = true;
    std::atomic<bool> cancel{ false };
    HWND status = nullptr;
    std::mutex mtx;
    std::vector<std::wstring> results;
    std::wstring currentFile;
    std::atomic<int> hits{ 0 };
    int filesMatched = 0;
};

bool MatchSpec(const std::wstring& name, const std::vector<std::wstring>& specs) {
    for (auto& s : specs) if (PathMatchSpecW(name.c_str(), s.c_str())) return true;
    return false;
}

void SearchFile(Job& job, const std::wstring& path) {
    {
        std::lock_guard<std::mutex> lk(job.mtx);
        job.currentFile = path;
    }
    PostMessageW(job.status, WM_BG_FILE, 0, 0);
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        std::lock_guard<std::mutex> lk(job.mtx);
        job.results.push_back(Fmt(L"%s : アクセスを拒否されました", path.c_str()));
        return;
    }
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    if (sz.QuadPart < (LONGLONG)job.pattern.size()) { CloseHandle(h); return; }
    const size_t m = job.pattern.size();
    const size_t chunk = 16u << 20;
    std::vector<uint8_t> buf(chunk + m);
    size_t carry = 0;
    uint64_t base = 0;   // file offset of buf[0]
    bool any = false;
    auto searcher = std::boyer_moore_horspool_searcher(job.pattern.begin(), job.pattern.end());
    for (;;) {
        if (job.cancel) break;
        DWORD got = 0;
        if (!ReadFile(h, buf.data() + carry, (DWORD)chunk, &got, nullptr) || got == 0) break;
        size_t n = carry + got;
        auto it = buf.begin();
        auto end = buf.begin() + n;
        for (;;) {
            it = std::search(it, end, searcher);
            if (it == end) break;
            uint64_t off = base + (uint64_t)(it - buf.begin());
            {
                std::lock_guard<std::mutex> lk(job.mtx);
                job.results.push_back(Fmt(L"%s : %08llX", path.c_str(), (unsigned long long)off));
            }
            job.hits++;
            any = true;
            ++it;
        }
        // keep the last m-1 bytes so that matches across chunk borders are found
        carry = std::min(n, m - 1);
        memmove(buf.data(), buf.data() + n - carry, carry);
        base += n - carry;
    }
    CloseHandle(h);
    if (any) job.filesMatched++;
}

void Walk(Job& job, const std::wstring& dir) {
    if (job.cancel) return;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    std::vector<std::wstring> subdirs;
    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (job.sub && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) subdirs.push_back(dir + L"\\" + name);
            continue;
        }
        if (job.exceptSys && (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM)) continue;
        if (!MatchSpec(name, job.specs)) continue;
        SearchFile(job, dir + L"\\" + name);
        if (job.cancel) break;
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    for (auto& s : subdirs) { if (job.cancel) break; Walk(job, s); }
}

INT_PTR CALLBACK StatusProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    Job* job = (Job*)GetWindowLongPtrW(h, DWLP_USER);
    switch (msg) {
    case WM_INITDIALOG: {
        job = (Job*)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        job->status = h;
        CenterWindow(h, g_hFrame);
        std::thread([job]() {
            std::wstring folder = job->folder;
            while (folder.size() > 3 && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
            if (folder.size() == 3 && folder.back() == L'\\') folder.pop_back();
            Walk(*job, folder);
            PostMessageW(job->status, WM_BG_DONE, 0, 0);
        }).detach();
        return TRUE;
    }
    case WM_BG_FILE: {
        std::wstring f;
        { std::lock_guard<std::mutex> lk(job->mtx); f = job->currentFile; }
        SetDlgItemTextW(h, IDC_STATIC1060, f.c_str());
        SetDlgItemTextW(h, IDC_STATIC1096, Fmt(L"%d", job->hits.load()).c_str());
        return TRUE;
    }
    case WM_BG_DONE:
        EndDialog(h, IDOK);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDCANCEL) { job->cancel = true; EnableWindow(GetDlgItem(h, IDCANCEL), FALSE); return TRUE; }
        break;
    }
    return FALSE;
}

struct BgrepParams { std::vector<uint8_t> pattern; std::wstring types, folder; };

INT_PTR CALLBACK BgrepProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    BgrepParams* p = (BgrepParams*)GetWindowLongPtrW(h, DWLP_USER);
    switch (msg) {
    case WM_INITDIALOG: {
        p = (BgrepParams*)lp;
        SetWindowLongPtrW(h, DWLP_USER, lp);
        FillCombo(GetDlgItem(h, IDC_COMBO1026), g_set.searchHist);
        std::wstring init = g_set.searchHist.empty() ? L"" : g_set.searchHist[0];
        HexView* v = ActiveView();
        bool hex = g_set.searchHexMode;
        if (v && v->HasSel() && v->SelEnd() - v->SelStart() <= 64) {
            const uint8_t* d = v->doc->data.data() + v->SelStart();
            size_t n = v->SelEnd() - v->SelStart();
            if (v->charPane) { init = DecodeBytes(d, n, v->doc->charset, v->doc->byteOrder); hex = false; }
            else { init = ToHexString(d, n, true); hex = true; }
        }
        SetDlgItemTextW(h, IDC_COMBO1026, init.c_str());
        CheckRadioButton(h, IDC_RAD1016, IDC_RAD1017, hex ? IDC_RAD1016 : IDC_RAD1017);
        for (int i = 0; i < CS_COUNT; i++) SendDlgItemMessageW(h, IDC_COMBO1097, CB_ADDSTRING, 0, (LPARAM)CharsetName(i));
        SendDlgItemMessageW(h, IDC_COMBO1097, CB_SETCURSEL, v ? v->doc->charset : g_set.bgrepCharset, 0);
        EnableWindow(GetDlgItem(h, IDC_COMBO1097), !hex);
        std::vector<std::wstring> types = g_set.bgrepTypeHist;
        if (types.empty()) types.push_back(L"*.*");
        FillCombo(GetDlgItem(h, IDC_COMBO1027), types);
        SetDlgItemTextW(h, IDC_COMBO1027, types[0].c_str());
        std::wstring folder = g_set.bgrepFolder;
        if (folder.empty()) { wchar_t cd[MAX_PATH]; GetCurrentDirectoryW(MAX_PATH, cd); folder = cd; }
        SetDlgItemTextW(h, IDC_EDIT1007, folder.c_str());
        CheckDlgButton(h, IDC_CHK1011, g_set.bgrepSub ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(h, IDC_CHK1015, g_set.bgrepExceptSys ? BST_CHECKED : BST_UNCHECKED);
        CenterWindow(h, g_hFrame);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_RAD1016: case IDC_RAD1017:
            EnableWindow(GetDlgItem(h, IDC_COMBO1097), IsDlgButtonChecked(h, IDC_RAD1017) == BST_CHECKED);
            return TRUE;
        case IDC_BTN1000: {
            std::wstring f = GetDlgText(h, IDC_EDIT1007);
            if (BrowseFolder(h, L"フォルダの選択", f)) SetDlgItemTextW(h, IDC_EDIT1007, f.c_str());
            return TRUE;
        }
        case IDOK: {
            std::wstring text = GetDlgText(h, IDC_COMBO1026);
            bool hex = IsDlgButtonChecked(h, IDC_RAD1016) == BST_CHECKED;
            int cs = (int)SendDlgItemMessageW(h, IDC_COMBO1097, CB_GETCURSEL, 0, 0);
            if (text.empty()) { MsgBox(h, L"検索データが入力されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            if (hex) { if (!ParseHexBytes(text, p->pattern)) { MsgBox(h, L"１６進数で入力してください", MB_OK | MB_ICONEXCLAMATION); return TRUE; } }
            else p->pattern = EncodeString(text, cs, ActiveView() ? ActiveView()->doc->byteOrder : g_set.byteOrder);
            if (p->pattern.empty()) { MsgBox(h, L"データの指定が不正です", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            p->types = GetDlgText(h, IDC_COMBO1027);
            if (p->types.empty()) { MsgBox(h, L"ファイル種別が入力されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            p->folder = GetDlgText(h, IDC_EDIT1007);
            if (p->folder.empty()) { MsgBox(h, L"フォルダが指定されていません", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            if (!PathIsDirectoryW(p->folder.c_str())) { MsgBox(h, Fmt(L"\"%s\"というフォルダは存在しません", p->folder.c_str()), MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            AddHistory(g_set.searchHist, text);
            g_set.searchHexMode = hex;
            g_set.bgrepCharset = cs < 0 ? g_set.bgrepCharset : cs;
            AddHistory(g_set.bgrepTypeHist, p->types);
            g_set.bgrepFolder = p->folder;
            g_set.bgrepSub = IsDlgButtonChecked(h, IDC_CHK1011) == BST_CHECKED;
            g_set.bgrepExceptSys = IsDlgButtonChecked(h, IDC_CHK1015) == BST_CHECKED;
            EndDialog(h, IDOK);
            return TRUE;
        }
        case IDCANCEL: EndDialog(h, IDCANCEL); return TRUE;
        }
        break;
    }
    return FALSE;
}
} // namespace

void DoBgrep() {
    BgrepParams p;
    if (DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_BGREP), g_hFrame, BgrepProc, (LPARAM)&p) != IDOK) return;
    auto job = std::make_unique<Job>();
    job->pattern = p.pattern;
    job->folder = p.folder;
    job->sub = g_set.bgrepSub;
    job->exceptSys = g_set.bgrepExceptSys;
    std::wstring t;
    for (wchar_t c : p.types + L";") {
        if (c == L';' || c == L' ' || c == L',') { if (!t.empty()) job->specs.push_back(t); t.clear(); }
        else t += c;
    }
    if (job->specs.empty()) job->specs.push_back(L"*.*");
    g_bgrepPatternLen = job->pattern.size();
    DWORD t0 = GetTickCount();
    DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_BGREP_STATUS), g_hFrame, StatusProc, (LPARAM)job.get());
    // StatusProc ends only after the worker has posted WM_BG_DONE, so the job can be released safely.
    OutputClear();
    OutputAdd(Fmt(L"BGREP \"%s\" %s %s", ToHexString(job->pattern.data(), job->pattern.size(), true).c_str(), p.types.c_str(), p.folder.c_str()));
    for (auto& r : job->results) OutputAdd(r);
    if (job->hits == 0) OutputAdd(job->filesMatched == 0 && job->results.empty() ? L"該当ファイルがありません" : L"見つかりませんでした");
    else OutputAdd(Fmt(L"%d件見つかりました", job->hits.load()));
    DWORD el = GetTickCount() - t0;
    OutputAdd(Fmt(L"%d.%d秒", (int)(el / 1000), (int)(el % 1000 / 100)) + (job->cancel ? L" (中断)" : L""));
    OutputShow(true);
}
