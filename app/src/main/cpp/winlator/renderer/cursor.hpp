#pragma once

#include <atomic>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "drawable.hpp"
#include "renderer_jni.hpp"

struct Cursor {
    inline static std::atomic<uint64_t> nextGeneration{1};
    uint64_t generation{nextGeneration.fetch_add(1, std::memory_order_relaxed)};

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
    std::atomic<uint64_t> packedPosition{0};

    void setPosition(int x, int y) {
        const uint64_t packed = (uint64_t(uint32_t(x)) << 32) | uint32_t(y);
        packedPosition.store(packed, std::memory_order_relaxed);
    }

    std::pair<int, int> getPosition() const {
        const uint64_t packed = packedPosition.load(std::memory_order_relaxed);
        return {int32_t(packed >> 32), int32_t(uint32_t(packed))};
    }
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
        Pointer pointer{};
        std::atomic<ASurfaceControl*> control{nullptr};
        CursorLock cursorLock;
        
        void setRootCursor(std::unique_ptr<struct Cursor> cursor);
        Cursor *getRootCursor();
        void addCursor(int id, std::unique_ptr<struct Cursor> cursor);
        void removeCursor(JNIEnv *env, Cursor *cursor);
        void clear();
        bool markCursorForRemoval(int id);
        uint64_t setCursorVisible(int id, bool visible);
        Cursor *getCursor(int id);
};
