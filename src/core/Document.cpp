// StirForge re-implementation - document implementation
#include "Document.h"

static int s_untitledCounter = 0;

Document::Document() {
    charset = g_set.charset;
    byteOrder = g_set.byteOrder;
    lineSize = g_set.lineSize;
    untitledName = Fmt(L"無題%d", ++s_untitledCounter);
}

Document::~Document() { Unlock(); }

std::wstring Document::DisplayName(bool full) const {
    if (path.empty()) return untitledName;
    return full ? path : FileNameOf(path);
}

void Document::Unlock() {
    if (lockHandle != INVALID_HANDLE_VALUE) { CloseHandle(lockHandle); lockHandle = INVALID_HANDLE_VALUE; }
}

void Document::Lock() {
    Unlock();
    if (path.empty() || g_set.exclusive == 0 || readOnly) return;
    DWORD share = g_set.exclusive == 1 ? FILE_SHARE_READ : 0;
    lockHandle = CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool Document::Load(const std::wstring& file, HWND owner) {
    DWORD attr = GetFileAttributesW(file.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) {
        MsgBox(owner, Fmt(L"\"%s\"の読み込みに失敗しました", file.c_str()), MB_OK | MB_ICONEXCLAMATION);
        return false;
    }
    bool ro = false;
    if (attr & FILE_ATTRIBUTE_READONLY) {
        int r = MsgBox(owner, L"指定されたファイルはリードオンリーです\n\n属性を変更しますか？\n\n"
            L"「はい」を選択すると属性を変更して開きます\n「いいえ」を選択すると閲覧モードで開きます",
            MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL) return false;
        if (r == IDYES) SetFileAttributesW(file.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
        else ro = true;
    }
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        MsgBox(owner, Fmt(L"\"%s\"の読み込みに失敗しました", file.c_str()), MB_OK | MB_ICONEXCLAMATION);
        return false;
    }
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    if (sz.QuadPart > (LONGLONG)0x7FFFFFFF * (sizeof(void*) == 8 ? 64 : 1)) {
        CloseHandle(h);
        MsgBox(owner, L"ファイルが大きすぎて開けません。", MB_OK | MB_ICONEXCLAMATION);
        return false;
    }
    try { data.resize((size_t)sz.QuadPart); }
    catch (...) {
        CloseHandle(h);
        MsgBox(owner, L"メモリ不足のため実行できません。", MB_OK | MB_ICONEXCLAMATION);
        return false;
    }
    size_t done = 0;
    while (done < data.size()) {
        DWORD chunk = (DWORD)std::min<size_t>(data.size() - done, 64u << 20), got = 0;
        if (!ReadFile(h, data.data() + done, chunk, &got, nullptr) || got == 0) break;
        done += got;
    }
    GetFileTime(h, nullptr, nullptr, &fileTime);
    CloseHandle(h);
    if (done != data.size()) {
        data.clear();
        MsgBox(owner, Fmt(L"\"%s\"の読み込みに失敗しました", file.c_str()), MB_OK | MB_ICONEXCLAMATION);
        return false;
    }
    path = file;
    // per-extension settings
    lineSize = g_set.lineSize; charset = g_set.charset; byteOrder = g_set.byteOrder;
    readOnly = g_set.disableOpen; openInsert = g_set.insertOpen; openChar = g_set.charOpen;
    std::wstring ext = PathFindExtensionW(file.c_str());
    if (!ext.empty()) {
        auto it = g_set.ext.find(ToLower(ext.substr(1)));
        if (it != g_set.ext.end()) {
            lineSize = it->second.lineSize; charset = it->second.charset; byteOrder = it->second.byteOrder;
            readOnly = it->second.disableOpen; openInsert = it->second.insertOpen; openChar = it->second.charOpen;
        }
    }
    if (ro) readOnly = true;
    // exclusive control
    if (g_set.exclusive != 0 && !readOnly) {
        DWORD share = g_set.exclusive == 1 ? FILE_SHARE_READ : 0;
        lockHandle = CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lockHandle == INVALID_HANDLE_VALUE) {
            if (MsgBox(owner, L"指定ファイルは他のアプリケーションで排他制御されています\n閲覧モードで開きますか？",
                MB_YESNO | MB_ICONQUESTION) != IDYES) return false;
            readOnly = true;
        }
    }
    ClearUndo();
    marks.clear();
    lastChange = -1;
    return true;
}

bool Document::MakeBackup(HWND owner) {
    if (!g_set.backup || path.empty() || GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return true;
    std::wstring dir;
    if (g_set.useBackupFolder && !g_set.backupFolder.empty()) dir = g_set.backupFolder;
    else { dir = path; size_t p = dir.find_last_of(L"\\/"); dir = p == std::wstring::npos ? L"." : dir.substr(0, p); }
    if (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    std::wstring name = FileNameOf(path);
    bool ok;
    int gen = std::max(1, g_set.backupGen);
    if (gen <= 1) {
        ok = CopyFileW(path.c_str(), Fmt(L"%s\\%s.bak", dir.c_str(), name.c_str()).c_str(), FALSE) != 0;
    } else {
        DeleteFileW(Fmt(L"%s\\%s.bk%d", dir.c_str(), name.c_str(), gen).c_str());
        for (int i = gen - 1; i >= 1; i--)
            MoveFileW(Fmt(L"%s\\%s.bk%d", dir.c_str(), name.c_str(), i).c_str(),
                      Fmt(L"%s\\%s.bk%d", dir.c_str(), name.c_str(), i + 1).c_str());
        ok = CopyFileW(path.c_str(), Fmt(L"%s\\%s.bk1", dir.c_str(), name.c_str()).c_str(), FALSE) != 0;
    }
    if (!ok) return MsgBox(owner, L"ファイルのバックアップに失敗しました\n保存を続行しますか？", MB_YESNO | MB_ICONEXCLAMATION) == IDYES;
    return true;
}

bool Document::Save(const std::wstring& file, HWND owner) {
    bool samePath = !path.empty() && lstrcmpiW(file.c_str(), path.c_str()) == 0;
    Unlock();
    if (samePath && !MakeBackup(owner)) { Lock(); return false; }
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        MsgBox(owner, Fmt(L"\"%s\"の保存に失敗しました\n他のプロセスで使用中の可能性があります", file.c_str()), MB_OK | MB_ICONEXCLAMATION);
        Lock();
        return false;
    }
    size_t done = 0; bool ok = true;
    while (done < data.size()) {
        DWORD chunk = (DWORD)std::min<size_t>(data.size() - done, 64u << 20), wr = 0;
        if (!WriteFile(h, data.data() + done, chunk, &wr, nullptr) || wr == 0) { ok = false; break; }
        done += wr;
    }
    GetFileTime(h, nullptr, nullptr, &fileTime);
    CloseHandle(h);
    if (!ok) {
        MsgBox(owner, L"ファイルの書き込みに失敗しました", MB_OK | MB_ICONEXCLAMATION);
        Lock();
        return false;
    }
    path = file;
    MarkSaved();
    if (g_set.clearUndo) ClearUndo();
    Lock();
    return true;
}

bool Document::Revert(HWND owner) {
    if (path.empty()) return false;
    std::wstring p = path;
    bool ro = readOnly;
    int cs = charset, bo = byteOrder, ls = lineSize;
    Unlock();
    std::vector<uint8_t> backup;
    backup.swap(data);
    if (!Load(p, owner)) { data.swap(backup); Lock(); return false; }
    readOnly = ro; charset = cs; byteOrder = bo; lineSize = ls;
    NotifyDocChanged(this, 0, backup.size(), data.size());
    return true;
}

void Document::Apply(size_t pos, size_t removeLen, const uint8_t* ins, size_t insLen) {
    if (pos > data.size()) pos = data.size();
    if (pos + removeLen > data.size()) removeLen = data.size() - pos;
    if (removeLen == insLen) {
        if (insLen) memcpy(data.data() + pos, ins, insLen);
    } else {
        data.erase(data.begin() + pos, data.begin() + pos + removeLen);
        if (insLen) data.insert(data.begin() + pos, ins, ins + insLen);
        // dynamic marks follow insert/delete
        if (g_set.dynamicMark && !marks.empty()) {
            std::map<size_t, int> nm;
            for (auto& m : marks) {
                size_t a = m.first;
                if (a >= pos + removeLen) a = a - removeLen + insLen;
                else if (a >= pos) a = pos;   // inside deleted region: collapse to pos
                nm[a] = m.second;
            }
            marks.swap(nm);
        }
    }
    lastChange = (int64_t)pos;
    NotifyDocChanged(this, pos, removeLen, insLen);
}

void Document::Modify(size_t pos, size_t removeLen, const uint8_t* ins, size_t insLen) {
    if (pos > data.size()) pos = data.size();
    if (pos + removeLen > data.size()) removeLen = data.size() - pos;
    if (removeLen == 0 && insLen == 0) return;
    Op op;
    op.pos = pos;
    op.removed.assign(data.begin() + pos, data.begin() + pos + removeLen);
    if (insLen) op.inserted.assign(ins, ins + insLen);
    op.group = curGroup;
    if (savedValid && undoStack.size() < savedDepth) savedValid = false;
    undoStack.push_back(std::move(op));
    redoStack.clear();
    Apply(pos, removeLen, ins, insLen);
}

void Document::Overwrite(size_t pos, const uint8_t* p, size_t n) {
    if (pos > data.size()) pos = data.size();
    size_t over = std::min(n, data.size() - pos);
    Modify(pos, over, p, n);
}

bool Document::Undo(size_t& caret) {
    if (undoStack.empty()) return false;
    int g = undoStack.back().group;
    do {
        Op op = std::move(undoStack.back());
        undoStack.pop_back();
        Apply(op.pos, op.inserted.size(), op.removed.data(), op.removed.size());
        caret = op.pos;
        redoStack.push_back(std::move(op));
    } while (g != 0 && !undoStack.empty() && undoStack.back().group == g);
    if (undoStack.size() < savedDepth) { /* still valid: redo can return */ }
    return true;
}

bool Document::Redo(size_t& caret) {
    if (redoStack.empty()) return false;
    int g = redoStack.back().group;
    do {
        Op op = std::move(redoStack.back());
        redoStack.pop_back();
        Apply(op.pos, op.removed.size(), op.inserted.data(), op.inserted.size());
        caret = op.pos + op.inserted.size();
        undoStack.push_back(std::move(op));
    } while (g != 0 && !redoStack.empty() && redoStack.back().group == g);
    return true;
}

uint64_t Document::ReadValue(size_t pos, int bytes, bool* ok) const {
    if (pos + bytes > data.size()) { if (ok) *ok = false; return 0; }
    if (ok) *ok = true;
    uint64_t v = 0;
    for (int i = 0; i < bytes; i++) {
        uint8_t b = data[pos + (byteOrder == BO_LITTLE ? bytes - 1 - i : i)];
        v = (v << 8) | b;
    }
    return v;
}
