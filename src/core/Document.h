// StirForge re-implementation - document (file buffer, undo/redo, marks)
#pragma once
#include "App.h"

class Document;
// Notification from Document to the UI (implemented in HexView.cpp)
void NotifyDocChanged(Document* doc, size_t pos, size_t removed, size_t inserted);

class Document {
public:
    struct Op {
        size_t pos = 0;
        std::vector<uint8_t> removed;
        std::vector<uint8_t> inserted;
        int group = 0;
    };

    std::wstring path;            // empty -> untitled
    std::wstring untitledName;    // "無題1" ...
    std::vector<uint8_t> data;
    bool readOnly = false;
    int charset = CS_SJIS;
    int byteOrder = BO_LITTLE;
    int lineSize = 16;
    bool openInsert = false;
    bool openChar = false;
    std::map<size_t, int> marks;  // address -> kind (1..3)
    int64_t lastChange = -1;
    FILETIME fileTime{};
    HANDLE lockHandle = INVALID_HANDLE_VALUE;
    // compare results
    std::vector<std::pair<size_t, size_t>> diffs; // [start, end)
    bool showDiff = false;

    Document();
    ~Document();

    std::wstring DisplayName(bool full) const;
    bool IsModified() const { return !savedValid || undoStack.size() != savedDepth; }
    size_t Size() const { return data.size(); }

    // Load / save
    bool Load(const std::wstring& file, HWND owner);
    bool Save(const std::wstring& file, HWND owner);
    bool Revert(HWND owner);
    void Unlock();
    void Lock();

    // Editing primitive: replace [pos, pos+removeLen) with ins
    void Modify(size_t pos, size_t removeLen, const uint8_t* ins, size_t insLen);
    void Overwrite(size_t pos, const uint8_t* p, size_t n);   // extends if needed
    void Insert(size_t pos, const uint8_t* p, size_t n) { Modify(pos, 0, p, n); }
    void Erase(size_t pos, size_t n) { Modify(pos, n, nullptr, 0); }
    void BeginGroup() { if (groupDepth++ == 0) curGroup = ++groupCounter; }
    void EndGroup() { if (groupDepth > 0 && --groupDepth == 0) curGroup = 0; }

    bool CanUndo() const { return !undoStack.empty(); }
    bool CanRedo() const { return !redoStack.empty(); }
    bool Undo(size_t& caret);
    bool Redo(size_t& caret);
    void ClearUndo() { undoStack.clear(); redoStack.clear(); savedDepth = 0; savedValid = true; }

    // Amends the byte written by the last single-byte operation (2nd nibble of hex typing)
    bool AmendLast(size_t pos, uint8_t b) {
        if (undoStack.empty() || !redoStack.empty() || pos >= data.size()) return false;
        if (savedValid && undoStack.size() == savedDepth) return false;
        Op& op = undoStack.back();
        if (op.pos != pos || op.inserted.size() != 1) return false;
        op.inserted[0] = b;
        data[pos] = b;
        lastChange = (int64_t)pos;
        NotifyDocChanged(this, pos, 1, 1);
        return true;
    }

    uint64_t ReadValue(size_t pos, int bytes, bool* ok = nullptr) const;
    void MarkSaved() { savedDepth = undoStack.size(); savedValid = true; }

private:
    std::vector<Op> undoStack, redoStack;
    size_t savedDepth = 0;
    bool savedValid = true;
    int groupCounter = 0, curGroup = 0, groupDepth = 0;
    void Apply(size_t pos, size_t removeLen, const uint8_t* ins, size_t insLen);
    bool MakeBackup(HWND owner);
};

// Notification from Document to the UI (implemented in HexView.cpp)
void NotifyDocChanged(Document* doc, size_t pos, size_t removed, size_t inserted);
