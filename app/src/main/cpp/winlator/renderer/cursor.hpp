#pragma once

#include <atomic>
#include <unordered_map>
#include <unordered_set>

#include "drawable.hpp"
#include "renderer_jni.hpp"

struct Cursor {
    ~Cursor() {
        cache.deleteGlobalRef(cursorObj);
        cursorObj = nullptr;
    }

    int id;
    std::unique_ptr<struct Drawable> image;
    int hotspotX;
    int hotspotY;
    std::atomic_bool visible{false};
    jobject cursorObj{nullptr};
};

// Pointer coordinates are written by JNI and sampled by renderer threads.
struct Pointer {
    std::atomic<int> posX{0};
    std::atomic<int> posY{0};
};

struct CursorLock {
    std::mutex mutex;
   
    std::unique_lock<std::mutex> lock() {
        return std::unique_lock<std::mutex>(mutex);
    }
};

class CursorManager {
    private:
        std::unordered_map<int, std::unique_ptr<struct Cursor>> cursors;
        std::unordered_set<int> pendingRemoval;
        std::unique_ptr<struct Cursor> rootCursor;
        void releaseRootCursorImage();
        
    public: 
        ~CursorManager();
        Pointer pointer{0, 0};
        ASurfaceControl *control;
        CursorLock cursorLock;
        
        void setRootCursor(std::unique_ptr<struct Cursor> cursor);
        Cursor *getRootCursor();
        void addCursor(int id, std::unique_ptr<struct Cursor> cursor);
        void removeCursor(JNIEnv *env, Cursor *cursor);
        void clear();
        bool markCursorForRemoval(int id);
        Cursor *getCursor(int id);
};
