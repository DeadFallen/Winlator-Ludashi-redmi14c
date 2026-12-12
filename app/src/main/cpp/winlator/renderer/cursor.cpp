#include "cursor.hpp"

void CursorManager::releaseRootCursorImage() {
    if (rootCursor && rootCursor->image && rootCursor->image->ahb) {
        AHardwareBuffer_release(rootCursor->image->ahb);
        rootCursor->image->ahb = nullptr;
    }
}

CursorManager::~CursorManager() {
    releaseRootCursorImage();
}

void CursorManager::clear() {
    releaseRootCursorImage();
    std::unordered_map<int, std::unique_ptr<struct Cursor>> removed;
    {
        auto lock = cursorLock.lock();
        removed.swap(cursors);
        pendingRemoval.clear();
    }
    rootCursor.reset();
    control = nullptr;
}

bool CursorManager::addCursor(int id, std::unique_ptr<struct Cursor> cursor) {
    if (!cursor) return false;
    auto lock = cursorLock.lock();
    if (cursors.find(id) != cursors.end()) return false;
    pendingRemoval.erase(id);
    cursors.emplace(id, std::move(cursor));
    return true;
}

void CursorManager::removeCursor(JNIEnv *env, Cursor *cursor) {
    (void)env;
    if (!cursor) return;

    std::unique_ptr<struct Cursor> removed;
    {
        auto lock = cursorLock.lock();
        auto it = cursors.find(cursor->id);
        if (it != cursors.end()) {
            removed = std::move(it->second);
            cursors.erase(it);
        }
        pendingRemoval.erase(cursor->id);
    }
}

uint64_t CursorManager::markCursorForRemoval(int id) {
    auto lock = cursorLock.lock();
    auto it = cursors.find(id);
    if (it == cursors.end() || !it->second)
        return 0;
    if (!pendingRemoval.insert(id).second)
        return 0;
    return it->second->generation;
}

uint64_t CursorManager::setCursorVisible(int id, bool visible) {
    auto lock = cursorLock.lock();
    auto it = cursors.find(id);
    if (it == cursors.end() || !it->second) return 0;
    it->second->visible.store(visible, std::memory_order_relaxed);
    return it->second->generation;
}

Cursor* CursorManager::getCursor(int id) {
    auto lock = cursorLock.lock();
    auto it = cursors.find(id);
    return it == cursors.end() ? nullptr : it->second.get();
}

void CursorManager::setRootCursor(std::unique_ptr<struct Cursor> cursor) {
    releaseRootCursorImage();
    this->rootCursor = std::move(cursor);
}

Cursor* CursorManager::getRootCursor() {
    return this->rootCursor.get();
}
