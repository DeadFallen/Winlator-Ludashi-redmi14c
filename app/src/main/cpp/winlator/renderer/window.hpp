#pragma once

#include <atomic>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "drawable.hpp"
#include "renderer_jni.hpp"
#include "cursor.hpp"

struct Window {
    ~Window() {
        cache.deleteGlobalRef(attributes);
        cache.deleteGlobalRef(windowObj);
        attributes = nullptr;
        windowObj = nullptr;
    }

    inline static std::atomic<uint64_t> nextGeneration{1};
    uint64_t generation{nextGeneration.fetch_add(1, std::memory_order_relaxed)};
    int id;
    int width;
    int height;
    int x;
    int y;
    int z_order;
    std::string className;
    bool mapped;
    bool inputOutput;
    bool compositeRedirected;
    bool hasContent;
    std::unique_ptr<struct Drawable> drawable;
    Window *parent;
    Cursor *cursor;
    bool enabled;
    std::vector<Window *> children;
    jobject attributes{nullptr};
    jobject windowObj{nullptr};
    std::unordered_map<int, std::unique_ptr<struct Drawable>> directContents;
    Drawable *externalContent;
    ASurfaceControl *control;
    bool backPressureEnabled{};
    uint32_t displayXColorSpace{UINT32_MAX};
    std::array<float, 12> displayXHdr{};
    bool displayXHasHdr{};
    Window *surface;
        
    bool hasExternalContents() {
        return externalContent != nullptr;
    }

    bool isSurface() {
        return hasExternalContents() && width > 1 && height > 1;
    }

    bool hasSurface() {
        return surface != nullptr;
    }

    bool isHidden() {
        return hasSurface() && width == surface->width && height == surface->height;
    }
    
    int getRootX() {
        int rootX = x;
        auto window = parent;
        while (window != nullptr) {
            rootX += window->x;
            window = window->parent;
        }
        return rootX;
    }
    
    int getRootY() {
        int rootY = y;
        auto window = parent;
        while (window != nullptr) {
            rootY += window->y;
            window = window->parent;
        }
        return rootY;
    }
    
    bool isAncestorOf(Window *w) {
        auto window = this;
        
        while (window != nullptr) {
            if (window == w)
                return true;
            
            window = window->parent;    
        }
        
        return false;
    }
    
    bool isSibling(Window *w) {
        return this->parent == w->parent;
    }
    
    Window *getWindowSibling(Window *w) {
        auto window = this;
        
        while (window != nullptr) {
            if (window->isSibling(w))
                return window;
                
            window = window->parent;     
        }
        
        return window;
    }
};

struct WindowLock {
    std::mutex mutex;
   
   std::unique_lock<std::mutex> lock() {
       return std::unique_lock<std::mutex>(mutex);
   }
};

class WindowManager {
    private:
        std::unordered_map<int, std::unique_ptr<struct Window>> windows;
        Window *rootWindow = nullptr;
        std::string unviewableWMClass;
    
    public:
        WindowLock windowLock;
        
        WindowManager() {}
        void changeZOrder(int stackMode, Window *window, Window *sibling);
        void disableAllDescendants(Window *window);
        // Returns a borrowed pointer. Callers must remain inside the renderer's
        // serialization domain: the EGL worker, or DisplayX's windowLock-protected
        // worker/network/cursor paths. Never retain the pointer across queued work;
        // JNI callers outside those paths must use the locked snapshot helpers.
        Window *getWindow(int id);
        uint64_t getWindowGeneration(int id);
        jobject getWindowObjectLocal(JNIEnv *env, int id, uint64_t *generation, bool *inputOutput);
        jobject getWindowAttributesLocal(JNIEnv *env, int id, uint64_t *generation);
        bool addWindow(int id, std::unique_ptr<struct Window> window);
        void deleteWindow(Window *window);
        void clear();
        void clearCursorReferences(Cursor *cursor);
        // Root-window lifetime is bounded by nativeInit/nativeStop; all renderer workers
        // must be joined before WindowManager::clear() invalidates this pointer.
        Window* getRootWindow();
        void setRootWindow(Window *window); 
        void reparentWindow(Window *window, Window *parent);
        void setUnviewableWMClass(std::string className);
        std::string getUnviewableWMClass();

};
