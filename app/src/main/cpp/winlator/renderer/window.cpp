#include "window.hpp"

void WindowManager::changeZOrder(int stackMode, Window *window, Window *sibling) {
    auto parent = window->parent;
    
    if (!parent)
        return;
        
    parent->children.erase(std::remove(parent->children.begin(), parent->children.end(), window), parent->children.end());
    
    if (sibling) {
        auto it = std::find(parent->children.begin(), parent->children.end(), sibling);
        
        if (it != parent->children.end()) {
            if (stackMode == 1) {
                parent->children.insert(it + 1, window);
                window->z_order = sibling->z_order + 1;
            }
            else {
                parent->children.insert(it, window);
                window->z_order = sibling->z_order - 1;
            }
            return;
        }
    }
    
    if (stackMode == 1) {
        parent->children.push_back(window);
        int max = 0;
        for (auto& child : window->parent->children) {
            if (child->z_order > max)
                max = child->z_order;
        }
        window->z_order = max + 1;
    }    
    else {
        parent->children.insert(parent->children.begin(), window);
        int min = 0;
        for (auto& child : window->parent->children) {
            if (child->z_order < min)
                min = child->z_order;
        }
        window->z_order = min - 1;
    }    
}

void WindowManager::addWindow(int id, std::unique_ptr<struct Window> window) {
    auto lock = windowLock.lock();
    this->windows[id] = std::move(window);
}

Window* WindowManager::getWindow(int id) {
    auto lock = windowLock.lock();
    auto it = windows.find(id);
    if (it == windows.end()) return nullptr;
    
    return it->second.get();
}

uint64_t WindowManager::getWindowGeneration(int id) {
    auto lock = windowLock.lock();
    auto it = windows.find(id);
    return it == windows.end() ? 0 : it->second->generation;
}

jobject WindowManager::getWindowObjectLocal(JNIEnv *env, int id, uint64_t *generation, bool *inputOutput) {
    auto lock = windowLock.lock();
    auto it = windows.find(id);
    if (it == windows.end()) return nullptr;
    if (generation) *generation = it->second->generation;
    if (inputOutput) *inputOutput = it->second->inputOutput;
    return env->NewLocalRef(it->second->windowObj);
}

jobject WindowManager::getWindowAttributesLocal(JNIEnv *env, int id, uint64_t *generation) {
    auto lock = windowLock.lock();
    auto it = windows.find(id);
    if (it == windows.end()) return nullptr;
    if (generation) *generation = it->second->generation;
    return env->NewLocalRef(it->second->attributes);
}

void WindowManager::deleteWindow(Window *window) {
    for (auto childCopy = window->children; auto& child : childCopy)
        deleteWindow(child);
        
    auto parent = window->parent;
    
    if (parent) {
        parent->children.erase(std::remove(parent->children.begin(), 
            parent->children.end(), window), parent->children.end());
        if (window->isSurface() && parent->surface == window)
            parent->surface = nullptr;
    }
    
    std::unique_ptr<struct Window> removed;
    {
        auto lock = windowLock.lock();
        auto it = windows.find(window->id);
        if (it != windows.end()) {
            removed = std::move(it->second);
            windows.erase(it);
        }
    }
    // Destroy JNI global references after releasing the window-map lock.
}

void WindowManager::clearCursorReferences(Cursor *cursor) {
    if (!cursor) return;
    auto lock = windowLock.lock();
    for (auto& entry : windows) {
        if (entry.second && entry.second->cursor == cursor)
            entry.second->cursor = nullptr;
    }
}

void WindowManager::clear() {
    std::unordered_map<int, std::unique_ptr<struct Window>> removed;
    {
        auto lock = windowLock.lock();
        rootWindow = nullptr;
        removed.swap(windows);
    }
    // Window destructors release JNI global references outside the map lock.
}

void WindowManager::reparentWindow(Window *window, Window *parent) {
    auto oldParent = window->parent;
    
    if (oldParent != nullptr) {
        oldParent->children.erase(std::remove(oldParent->children.begin(),
            oldParent->children.end(), window), oldParent->children.end());
    }
    
    window->parent = parent;
    parent->children.push_back(window);
}

void WindowManager::setRootWindow(Window *window) {
    this->rootWindow = window;
}

Window *WindowManager::getRootWindow() {
    return this->rootWindow;
}

std::unordered_map<int, std::unique_ptr<struct Window>>& WindowManager::getWindowTree() {
    return this->windows;
}

void WindowManager::setUnviewableWMClass(std::string className) {
    auto lock = windowLock.lock();
    this->unviewableWMClass = std::move(className);
}

std::string WindowManager::getUnviewableWMClass() {
    auto lock = windowLock.lock();
    return this->unviewableWMClass;
}