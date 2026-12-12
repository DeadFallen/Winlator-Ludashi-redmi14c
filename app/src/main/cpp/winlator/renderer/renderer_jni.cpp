#include "egl.hpp"
#include "effect_composer.hpp"
#include "displayx.hpp"
#include <cstdint>
#include <memory>
#include <limits>
#include <mutex>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define LOG_TAG "Renderer"
#define printf(...) __android_log_print(ANDROID_LOG_DEBUG, LOG_TAG, __VA_ARGS__)

JNICache cache;
JNIXServer xserver;
WindowManager windowManager;
CursorManager cursorManager;
EGLRenderer renderer;
EffectComposer effectComposer;
DisplayX displayX;

namespace {
std::mutex nativeLifecycleMutex;
bool nativeStarted = false;

struct LocalRefScope {
    JNIEnv *env;
    jobject refs[3]{};
    size_t count{0};

    explicit LocalRefScope(JNIEnv *env) : env(env) {}
    jobject add(jobject ref) {
        if (ref && count < 3) refs[count++] = ref;
        return ref;
    }
    ~LocalRefScope() {
        for (size_t i = 0; i < count; ++i)
            env->DeleteLocalRef(refs[i]);
    }
};
}

extern "C" jint JNI_OnLoad(JavaVM* vm, void*) {
    if (!vm) return JNI_ERR;

    JNIEnv* env = nullptr;
    const jint result = vm->GetEnv((void**)&env, JNI_VERSION_1_6);
    if (result != JNI_OK || !env)
        return JNI_ERR;

    if (!cache.init(vm, env))
        return JNI_ERR;

    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeInit(JNIEnv *env, jobject thiz, jobject context, jobject xServer) {
    std::lock_guard<std::mutex> lifecycleLock(nativeLifecycleMutex);
    if (nativeStarted || !context || !xServer) return;

    LocalRefScope localRefs(env);
    jobject windowManagerObj = localRefs.add(env->GetObjectField(xServer, cache.windowManager));
    if (env->ExceptionCheck() || !windowManagerObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jobject inputDeviceManagerObj = localRefs.add(env->GetObjectField(xServer, cache.inputDeviceManager));
    jobject rootWindowObj = localRefs.add(env->GetObjectField(windowManagerObj, cache.rootWindow));
    if (env->ExceptionCheck() || !inputDeviceManagerObj || !rootWindowObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    jstring displayDriver = (jstring)env->CallObjectMethod(xServer, cache.getDisplayDriver);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (!displayDriver) return;

    const char *p = env->GetStringUTFChars(displayDriver, nullptr);
    if (!p) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(displayDriver);
        return;
    }
    std::string dispDriver(p);
    env->ReleaseStringUTFChars(displayDriver, p);
    env->DeleteLocalRef(displayDriver);
    
    auto rootWindow = std::make_unique<struct Window>();

    jobject drawableObj = env->CallObjectMethod(rootWindowObj, cache.windowGetContent);
    if (env->ExceptionCheck() || !drawableObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (drawableObj) env->DeleteLocalRef(drawableObj);
        return;
    }

    rootWindow->id = env->GetIntField(rootWindowObj, cache.windowID);
    rootWindow->width = env->CallShortMethod(rootWindowObj, cache.windowGetWidth);
    rootWindow->height = env->CallShortMethod(rootWindowObj, cache.windowGetHeight);
    rootWindow->x = env->CallShortMethod(rootWindowObj, cache.windowGetX);
    rootWindow->y = env->CallShortMethod(rootWindowObj, cache.windowGetY);
    rootWindow->z_order = INT32_MIN;
    rootWindow->className = "";
    
    auto drawable = std::make_unique<struct Drawable>();
    drawable->id = env->GetIntField(drawableObj, cache.drawableID);
    drawable->glTexture = nullptr;
    drawable->width = env->GetShortField(drawableObj, cache.drawableWidth);
    drawable->height = env->GetShortField(drawableObj, cache.drawableHeight);
    drawable->ahb = (AHardwareBuffer *)env->GetLongField(drawableObj, cache.drawableAHB);
    drawable->stride = env->GetShortField(drawableObj, cache.drawableStride);
    drawable->format = env->GetIntField(drawableObj, cache.drawableFormat);
    drawable->data = nullptr;
    drawable->isDirectContent = false;
    drawable->isDisplayX = false;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(drawableObj);
        return;
    }
    drawable->drawableObj = env->NewGlobalRef(drawableObj);
    env->DeleteLocalRef(drawableObj);
    if (env->ExceptionCheck() || !drawable->drawableObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    rootWindow->drawable = std::move(drawable);
    
    rootWindow->cursor = nullptr;
    rootWindow->parent = nullptr;
    rootWindow->mapped = true;
    rootWindow->control = nullptr;
    rootWindow->enabled = true;
    rootWindow->inputOutput = true;
    rootWindow->externalContent = nullptr;
    rootWindow->surface = nullptr;
    
    jobject attributes = env->GetObjectField(rootWindowObj, cache.windowAttributes);
    if (env->ExceptionCheck() || !attributes) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (attributes) env->DeleteLocalRef(attributes);
        return;
    }
    rootWindow->attributes = env->NewGlobalRef(attributes);
    rootWindow->windowObj = env->NewGlobalRef(rootWindowObj);
    env->DeleteLocalRef(attributes);
    if (env->ExceptionCheck() || !rootWindow->attributes || !rootWindow->windowObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    
    jclass contextClass = env->GetObjectClass(context);
    if (env->ExceptionCheck() || !contextClass) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    jmethodID getAssets = env->GetMethodID(contextClass, "getAssets", "()Landroid/content/res/AssetManager;");
    if (env->ExceptionCheck() || !getAssets) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(contextClass);
        return;
    }
    jobject assetManagerObject = env->CallObjectMethod(context, getAssets);
    if (env->ExceptionCheck() || !assetManagerObject) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(contextClass);
        return;
    }
    AAssetManager *assetManager = AAssetManager_fromJava(env, assetManagerObject);
    env->DeleteLocalRef(assetManagerObject);
    env->DeleteLocalRef(contextClass);
    if (!assetManager) return;

    AAsset *cursorAsset = AAssetManager_open(assetManager, "cursor.png", AASSET_MODE_BUFFER);
    if (!cursorAsset) return;
    off_t len = AAsset_getLength(cursorAsset);
    const unsigned char *data = static_cast<const unsigned char *>(AAsset_getBuffer(cursorAsset));
    if (!data || len <= 0 || len > std::numeric_limits<int>::max()) {
        AAsset_close(cursorAsset);
        return;
    }

    int w = 0, h = 0, c = 0, ret = 0;
    std::unique_ptr<unsigned char, decltype(&stbi_image_free)> cursorData(
        stbi_load_from_memory(data, static_cast<int>(len), &w, &h, &c, 4),
        stbi_image_free);
    AAsset_close(cursorAsset);
    if (!cursorData || w <= 0 || h <= 0) return;
    
    auto cursorDrawable = std::make_unique<struct Drawable>();
    cursorDrawable->id = -1;
    cursorDrawable->glTexture = nullptr;
    cursorDrawable->isDirectContent = false;
    cursorDrawable->format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
    cursorDrawable->width = w;
    cursorDrawable->height = h;
    cursorDrawable->data = nullptr;
    cursorDrawable->isDirectContent = false;
    cursorDrawable->isDisplayX = false;
    cursorDrawable->drawableObj = nullptr;
    
    AHardwareBuffer_Desc desc{};
    desc.width = w;
    desc.height = h;
    desc.format = cursorDrawable->format;
    desc.layers = 1;
    desc.usage = AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN |
                 AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN |
                 AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
                 
    ret = AHardwareBuffer_allocate(&desc, &cursorDrawable->ahb);
    if (ret != 0 || !cursorDrawable->ahb) {
        if (cursorDrawable->ahb) {
            AHardwareBuffer_release(cursorDrawable->ahb);
            cursorDrawable->ahb = nullptr;
        }
        return;
    } 
        
    AHardwareBuffer_Desc outDesc{};
    AHardwareBuffer_describe(cursorDrawable->ahb, &outDesc);
    cursorDrawable->stride = outDesc.stride;
        
    uint8_t *dst = nullptr, *src = nullptr;
        
    ret = AHardwareBuffer_lock(cursorDrawable->ahb, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, nullptr, reinterpret_cast<void **>(&dst));
    if (ret != 0 || !dst) {
        AHardwareBuffer_release(cursorDrawable->ahb);
        cursorDrawable->ahb = nullptr;
        return;
    }

    src = reinterpret_cast<uint8_t *>(cursorData.get());
    
    for (int y = 0; y < h; ++y) {
        memcpy(dst + y * cursorDrawable->stride * 4, src + y * cursorDrawable->width * 4, cursorDrawable->width * 4);
    }
    
    ret = AHardwareBuffer_unlock(cursorDrawable->ahb, nullptr);
    if (ret != 0) {
        AHardwareBuffer_release(cursorDrawable->ahb);
        cursorDrawable->ahb = nullptr;
        return;
    }
    cursorData.reset();

    auto rootCursor = std::make_unique<struct Cursor>();
    rootCursor->id = cursorDrawable->id;
    rootCursor->image = std::move(cursorDrawable);
    rootCursor->hotspotX = 0;
    rootCursor->hotspotY = 0;
    rootCursor->visible = true;
    rootCursor->cursorObj = nullptr;
    
    cursorManager.setRootCursor(std::move(rootCursor));

    Window *rootWindowPtr = rootWindow.get();
    if (!windowManager.addWindow(rootWindow->id, std::move(rootWindow))) {
        cursorManager.clear();
        return;
    }
    windowManager.setRootWindow(rootWindowPtr);

    const jfloat refreshRate = env->CallFloatMethod(context, cache.getRefreshRate);
    const jboolean showFPS = env->CallBooleanMethod(context, cache.isShowFPS);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        windowManager.clear();
        cursorManager.clear();
        return;
    }

    jobject windowManagerGlobal = env->NewGlobalRef(windowManagerObj);
    jobject inputDeviceManagerGlobal = env->NewGlobalRef(inputDeviceManagerObj);
    jobject xserverGlobal = env->NewGlobalRef(xServer);
    jobject activityGlobal = env->NewGlobalRef(context);
    if (env->ExceptionCheck() || !windowManagerGlobal || !inputDeviceManagerGlobal ||
        !xserverGlobal || !activityGlobal) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (windowManagerGlobal) env->DeleteGlobalRef(windowManagerGlobal);
        if (inputDeviceManagerGlobal) env->DeleteGlobalRef(inputDeviceManagerGlobal);
        if (xserverGlobal) env->DeleteGlobalRef(xserverGlobal);
        if (activityGlobal) env->DeleteGlobalRef(activityGlobal);
        windowManager.clear();
        cursorManager.clear();
        return;
    }

    xserver.windowManager = windowManagerGlobal;
    xserver.inputDeviceManager = inputDeviceManagerGlobal;
    xserver.displayDriver = dispDriver;
    xserver.refreshRate = refreshRate;
    xserver.xserver = xserverGlobal;
    xserver.xserverDisplayActivity = activityGlobal;
    xserver.isShowFPS.store(showFPS, std::memory_order_relaxed);

    effectComposer.init();

    if (xserver.isDisplayX() && windowManager.getRootWindow()->drawable->format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM)
        effectComposer.setColorSwapEnabled(true);
    
    renderer.windowManager = &windowManager;
    renderer.cursorManager = &cursorManager;
    renderer.cache = &cache;
    renderer.xServer = &xserver;
    
    displayX.windowManager = &windowManager;
    displayX.cursorManager = &cursorManager;
    displayX.cache = &cache;
    displayX.xServer = &xserver;
    displayX.effectComposer = &effectComposer;
    
    if (xserver.isDisplayX()) {
        const jboolean performanceMode = env->GetBooleanField(context, cache.performanceMode);
        const jboolean presentRR = env->GetBooleanField(context, cache.presentRR);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            windowManager.clear();
            cursorManager.clear();
            cache.deleteGlobalRef(xserver.windowManager);
            cache.deleteGlobalRef(xserver.inputDeviceManager);
            cache.deleteGlobalRef(xserver.xserver);
            cache.deleteGlobalRef(xserver.xserverDisplayActivity);
            xserver.windowManager = nullptr;
            xserver.inputDeviceManager = nullptr;
            xserver.xserver = nullptr;
            xserver.xserverDisplayActivity = nullptr;
            xserver.displayDriver.clear();
            return;
        }
        displayX.setPerformanceMode(performanceMode);
        displayX.setPresentRR(presentRR);
    }
    else {
        const jint textureFilter = env->GetIntField(context, cache.textureFilter);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            windowManager.clear();
            cursorManager.clear();
            cache.deleteGlobalRef(xserver.windowManager);
            cache.deleteGlobalRef(xserver.inputDeviceManager);
            cache.deleteGlobalRef(xserver.xserver);
            cache.deleteGlobalRef(xserver.xserverDisplayActivity);
            xserver.windowManager = nullptr;
            xserver.inputDeviceManager = nullptr;
            xserver.xserver = nullptr;
            xserver.xserverDisplayActivity = nullptr;
            xserver.displayDriver.clear();
            return;
        }
        renderer.setTextureFilter(textureFilter);
    }

    if (xserver.isDisplayX()) {
        if (!displayX.start()) {
            windowManager.clear();
            cursorManager.clear();
            cache.deleteGlobalRef(xserver.windowManager);
            cache.deleteGlobalRef(xserver.inputDeviceManager);
            cache.deleteGlobalRef(xserver.xserver);
            cache.deleteGlobalRef(xserver.xserverDisplayActivity);
            xserver.windowManager = nullptr;
            xserver.inputDeviceManager = nullptr;
            xserver.xserver = nullptr;
            xserver.xserverDisplayActivity = nullptr;
            xserver.displayDriver.clear();
            return;
        }
    }
    else {
        renderer.start();
    }
    nativeStarted = true;
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeCreateWindow(JNIEnv *env, jobject thiz, jobject windowObj, jint parentId) {
    if (!windowObj) return;

    auto window = std::make_unique<Window>();
    window->id = env->GetIntField(windowObj, cache.windowID);
    window->width = env->CallShortMethod(windowObj, cache.windowGetWidth);
    window->height = env->CallShortMethod(windowObj, cache.windowGetHeight);
    window->x = env->CallShortMethod(windowObj, cache.windowGetX);
    window->y = env->CallShortMethod(windowObj, cache.windowGetY);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    window->z_order = 100;
    window->className = "";

    const bool isInputOutput = env->CallBooleanMethod(windowObj, cache.windowIsInputOutput);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    window->inputOutput = isInputOutput;
    window->drawable = nullptr;

    if (isInputOutput) {
        jobject drawableObj = env->CallObjectMethod(windowObj, cache.windowGetContent);
        if (env->ExceptionCheck() || !drawableObj) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            if (drawableObj) env->DeleteLocalRef(drawableObj);
            return;
        }

        auto drawable = std::make_unique<Drawable>();
        drawable->id = env->GetIntField(drawableObj, cache.drawableID);
        drawable->glTexture = nullptr;
        drawable->width = env->GetShortField(drawableObj, cache.drawableWidth);
        drawable->height = env->GetShortField(drawableObj, cache.drawableHeight);
        drawable->data = nullptr;
        drawable->ahb = (AHardwareBuffer *)env->GetLongField(drawableObj, cache.drawableAHB);
        drawable->stride = env->GetShortField(drawableObj, cache.drawableStride);
        drawable->format = env->GetIntField(drawableObj, cache.drawableFormat);
        drawable->isDirectContent = false;
        drawable->isDisplayX = false;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            env->DeleteLocalRef(drawableObj);
            return;
        }

        drawable->drawableObj = env->NewGlobalRef(drawableObj);
        env->DeleteLocalRef(drawableObj);
        if (env->ExceptionCheck() || !drawable->drawableObj) {
            if (env->ExceptionCheck()) env->ExceptionClear();
            return;
        }
        window->drawable = std::move(drawable);
    }

    window->cursor = nullptr;
    window->mapped = false;
    window->parent = nullptr;
    window->compositeRedirected = false;
    window->control = nullptr;
    window->externalContent = nullptr;
    window->surface = nullptr;
    window->enabled = true;

    jobject attributes = env->GetObjectField(windowObj, cache.windowAttributes);
    if (env->ExceptionCheck() || !attributes) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (attributes) env->DeleteLocalRef(attributes);
        return;
    }
    window->attributes = env->NewGlobalRef(attributes);
    window->windowObj = env->NewGlobalRef(windowObj);
    env->DeleteLocalRef(attributes);
    if (env->ExceptionCheck() || !window->attributes || !window->windowObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    auto pendingWindow = std::make_shared<std::unique_ptr<Window>>(std::move(window));
    auto addWindow = [pendingWindow, parentId](bool useDisplayX) {
        auto parent = parentId > -1 ? windowManager.getWindow(parentId) : nullptr;
        if (parentId > -1 && !parent) return;

        Window* current = pendingWindow->get();
        if (!current) return;
        const int id = current->id;
        if (!windowManager.addWindow(id, std::move(*pendingWindow))) return;
        current->parent = parent;
        if (parent) parent->children.push_back(current);

        if (useDisplayX)
            displayX.createWindowControlOnWorker(current);
        else
            renderer.updateScene();
    };

    if (xserver.isDisplayX())
        displayX.queueWindowEvent([addWindow] { addWindow(true); });
    else {
        renderer.queueEvent([addWindow] { addWindow(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeMapWindow(JNIEnv *env, jobject thiz, jint id) {
    uint64_t windowGeneration = 0;
    jobject attributes = windowManager.getWindowAttributesLocal(env, id, &windowGeneration);
    if (!attributes || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (attributes) env->DeleteLocalRef(attributes);
        return;
    }
    jboolean enabled = env->CallBooleanMethod(attributes, cache.windowAttributesIsEnabled);
    env->DeleteLocalRef(attributes);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }

    if (xserver.isDisplayX()) {
        displayX.queueWindowEvent([id, windowGeneration, enabled] {
            auto current = windowManager.getWindow(id);
            if (current && current->generation == windowGeneration) {
                current->mapped = true;
                current->enabled = enabled;
                displayX.mapWindow(current);
            }
        });
    } else {
        renderer.queueEvent([id, windowGeneration, enabled] {
            auto current = windowManager.getWindow(id);
            if (current && current->generation == windowGeneration) {
                current->mapped = true;
                current->enabled = enabled;
                renderer.updateScene();
            }
        });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeUnmapWindow(JNIEnv *env, jobject thiz, jint id) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(id);
    if (!windowGeneration) return;

    if (xserver.isDisplayX()) {
        displayX.queueWindowEvent([id, windowGeneration] {
            auto current = windowManager.getWindow(id);
            if (current && current->generation == windowGeneration) {
                current->mapped = false;
                displayX.unmapWindow(current);
            }
        });
    } else {
        renderer.queueEvent([id, windowGeneration] {
            auto current = windowManager.getWindow(id);
            if (current && current->generation == windowGeneration) {
                current->mapped = false;
                renderer.updateScene();
            }
        });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeDestroyWindow(JNIEnv *env, jobject thiz, jint id) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(id);
    if (!windowGeneration) return;

    if (xserver.isDisplayX()) {
        displayX.queueWindowEvent([id, windowGeneration] {
            auto current = windowManager.getWindow(id);
            if (current && current->generation == windowGeneration)
                displayX.destroyWindow(id);
        });
    } else {
        renderer.queueEvent([id, windowGeneration] {
            auto current = windowManager.getWindow(id);
            if (!current || current->generation != windowGeneration) return;
            std::function<void(Window*)> destroyWindowTextures = [&](Window* target) {
                if (target->drawable && target->drawable->glTexture)
                    renderer.destroyTexture(target->drawable->glTexture.get());
                for (auto& entry : target->directContents) {
                    if (entry.second && entry.second->glTexture)
                        renderer.destroyTexture(entry.second->glTexture.get());
                }
                for (auto* child : target->children)
                    destroyWindowTextures(child);
            };
            destroyWindowTextures(current);
            windowManager.deleteWindow(current);
            renderer.updateScene();
        });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeCreateCursor(JNIEnv *env, jobject thiz, jobject cursorObj) {
    if (!cursorObj) return;

    jobject drawableObj = env->GetObjectField(cursorObj, cache.cursorImage);
    if (env->ExceptionCheck() || !drawableObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (drawableObj) env->DeleteLocalRef(drawableObj);
        return;
    }

    auto drawable = std::make_unique<Drawable>();
    drawable->id = env->GetIntField(drawableObj, cache.drawableID);
    drawable->width = env->GetShortField(drawableObj, cache.drawableWidth);
    drawable->height = env->GetShortField(drawableObj, cache.drawableHeight);
    drawable->data = nullptr;
    drawable->ahb = (AHardwareBuffer *)env->GetLongField(drawableObj, cache.drawableAHB);
    drawable->stride = env->GetShortField(drawableObj, cache.drawableStride);
    drawable->format = env->GetIntField(drawableObj, cache.drawableFormat);
    drawable->isDirectContent = false;
    drawable->isDisplayX = false;
    drawable->glTexture = nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(drawableObj);
        return;
    }

    drawable->drawableObj = env->NewGlobalRef(drawableObj);
    env->DeleteLocalRef(drawableObj);
    if (env->ExceptionCheck() || !drawable->drawableObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    auto cursor = std::make_unique<Cursor>();
    cursor->id = env->GetIntField(cursorObj, cache.cursorID);
    cursor->image = std::move(drawable);
    cursor->hotspotX = env->GetIntField(cursorObj, cache.cursorHotspotX);
    cursor->hotspotY = env->GetIntField(cursorObj, cache.cursorHotspotY);
    cursor->visible.store(env->CallBooleanMethod(cursorObj, cache.cursorIsVisible), std::memory_order_relaxed);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }

    cursor->cursorObj = env->NewGlobalRef(cursorObj);
    if (env->ExceptionCheck() || !cursor->cursorObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    cursorManager.addCursor(cursor->id, std::move(cursor));
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeFreeCursor(JNIEnv *env, jobject thiz, jint id) {
    const uint64_t cursorGeneration = cursorManager.markCursorForRemoval(id);
    if (!cursorGeneration) return;

    if (!xserver.isDisplayX()) {
        renderer.queueEvent([id, cursorGeneration] {
            auto cursor = cursorManager.getCursor(id);
            if (!cursor || cursor->generation != cursorGeneration) return;
            bool attached = false;
            JNIEnv *threadEnv = cache.getEnv(&attached);
            if (cursor->image && cursor->image->glTexture)
                renderer.destroyTexture(cursor->image->glTexture.get());
            windowManager.clearCursorReferences(cursor);
            cursorManager.removeCursor(threadEnv, cursor);
            if (attached) cache.vm->DetachCurrentThread();
        });
    } else {
        displayX.queueCursorEvent([id, cursorGeneration] {
            auto cursor = cursorManager.getCursor(id);
            if (!cursor || cursor->generation != cursorGeneration) return;
            bool attached = false;
            JNIEnv *threadEnv = cache.getEnv(&attached);
            windowManager.clearCursorReferences(cursor);
            displayX.updateCursor(nullptr);
            cursorManager.removeCursor(threadEnv, cursor);
            if (attached) cache.vm->DetachCurrentThread();
        });
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeBindCursor(JNIEnv *env, jobject thiz, jint windowId, jint cursorId, jboolean visible) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(windowId);
    const uint64_t cursorGeneration = cursorManager.setCursorVisible(cursorId, visible);
    if (!windowGeneration || !cursorGeneration) return;

    if (xserver.isDisplayX()) {
        displayX.queueWindowEvent([windowId, windowGeneration, cursorId, cursorGeneration] {
            auto currentWindow = windowManager.getWindow(windowId);
            auto currentCursor = cursorManager.getCursor(cursorId);
            if (!currentWindow || currentWindow->generation != windowGeneration ||
                !currentCursor || currentCursor->generation != cursorGeneration)
                return;
            currentWindow->cursor = currentCursor;
            for (auto* child : currentWindow->children) child->cursor = currentCursor;
            displayX.queueCursorEvent([windowId, windowGeneration, cursorId, cursorGeneration] {
                auto targetWindow = windowManager.getWindow(windowId);
                auto targetCursor = cursorManager.getCursor(cursorId);
                if (targetWindow && targetWindow->generation == windowGeneration &&
                    targetCursor && targetCursor->generation == cursorGeneration)
                    displayX.updateCursor(targetCursor);
            });
        });
    } else {
        renderer.queueEvent([windowId, windowGeneration, cursorId, cursorGeneration] {
            auto currentWindow = windowManager.getWindow(windowId);
            auto currentCursor = cursorManager.getCursor(cursorId);
            if (!currentWindow || currentWindow->generation != windowGeneration ||
                !currentCursor || currentCursor->generation != cursorGeneration)
                return;
            currentWindow->cursor = currentCursor;
            for (auto* child : currentWindow->children) child->cursor = currentCursor;
        });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativePointerMove(jint posX, jint posY) {
    cursorManager.pointer.setPosition(posX, posY);
    
    if (!xserver.isDisplayX())
        renderer.requestRenderer();
    else 
        displayX.requestCursorUpdate();
}    


extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeChangeWindowZOrder(JNIEnv *env, jobject thiz, jint stackMode, jint id, jint siblingId) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(id);
    const uint64_t siblingGeneration = windowManager.getWindowGeneration(siblingId);
    if (!windowGeneration) return;

    auto updateZOrder = [stackMode, id, siblingId, windowGeneration, siblingGeneration](bool useDisplayX) {
        auto current = windowManager.getWindow(id);
        auto currentSibling = windowManager.getWindow(siblingId);
        const bool siblingMatches = siblingGeneration
            ? (currentSibling && currentSibling->generation == siblingGeneration)
            : !currentSibling;
        if (!current || current->generation != windowGeneration || !siblingMatches) return;
        windowManager.changeZOrder(stackMode, current, currentSibling);
        if (useDisplayX) displayX.changeZOrder(current);
        else renderer.updateScene();
    };

    if (xserver.isDisplayX()) {
        displayX.queueWindowEvent([updateZOrder] { updateZOrder(true); });
    } else {
        renderer.queueEvent([updateZOrder] { updateZOrder(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeUpdateWindowGeometry(JNIEnv *env, jobject thiz, jint id, jint width, jint height, jint x, jint y, jboolean resized) {
    uint64_t windowGeneration = 0;
    bool inputOutput = false;
    jobject windowObj = windowManager.getWindowObjectLocal(env, id, &windowGeneration, &inputOutput);
    if (!windowObj || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (windowObj) env->DeleteLocalRef(windowObj);
        return;
    }

    jobject newDrawableRef = nullptr;
    AHardwareBuffer* newAhb = nullptr;
    jshort newStride = 0;
    if (resized && inputOutput) {
        jobject drawableObj = env->CallObjectMethod(windowObj, cache.windowGetContent);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else if (drawableObj) {
            newDrawableRef = env->NewGlobalRef(drawableObj);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                newDrawableRef = nullptr;
            }
            if (newDrawableRef) {
                newAhb = (AHardwareBuffer *)env->GetLongField(drawableObj, cache.drawableAHB);
                newStride = env->GetShortField(drawableObj, cache.drawableStride);
                if (env->ExceptionCheck()) {
                    env->ExceptionClear();
                    cache.deleteGlobalRef(newDrawableRef);
                    newDrawableRef = nullptr;
                    newAhb = nullptr;
                }
            }
            env->DeleteLocalRef(drawableObj);
        }
    }
    env->DeleteLocalRef(windowObj);

    auto drawableRefHolder = std::shared_ptr<jobject>(new jobject(newDrawableRef), [](jobject* ref) {
        if (ref && *ref) cache.deleteGlobalRef(*ref);
        delete ref;
    });

    auto applyGeometry = [id, windowGeneration, width, height, x, y, resized,
                          drawableRefHolder, newAhb, newStride](bool useDisplayX) {
        jobject pendingDrawableRef = drawableRefHolder ? *drawableRefHolder : nullptr;
        if (drawableRefHolder) *drawableRefHolder = nullptr;
        auto current = windowManager.getWindow(id);
        if (!current || current->generation != windowGeneration) {
            cache.deleteGlobalRef(pendingDrawableRef);
            return;
        }

        current->width = width;
        current->height = height;
        current->x = x;
        current->y = y;

        bool drawableRefConsumed = false;
        if (resized && current->inputOutput && current->drawable) {
            if (pendingDrawableRef) {
                jobject oldDrawableRef = current->drawable->drawableObj;
                current->drawable->drawableObj = pendingDrawableRef;
                current->drawable->data = nullptr;
                current->drawable->width = width;
                current->drawable->height = height;
                current->drawable->ahb = newAhb;
                current->drawable->stride = newStride;
                drawableRefConsumed = true;
                cache.deleteGlobalRef(oldDrawableRef);
            }
            if (current->drawable->glTexture) current->drawable->glTexture->sizeChanged = true;
            if (current->drawable->composerTexture) current->drawable->composerTexture->sizeChanged = true;
        }
        if (pendingDrawableRef && !drawableRefConsumed)
            cache.deleteGlobalRef(pendingDrawableRef);

        if (useDisplayX) displayX.changeGeometry(current, resized);
        else {
            if (!resized) renderer.updateWindowPosition(current);
            renderer.updateScene();
        }
    };

    if (xserver.isDisplayX())
        displayX.queueWindowEvent([applyGeometry] { applyGeometry(true); });
    else {
        renderer.queueEvent([applyGeometry] { applyGeometry(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeUpdateWindowContent(jint id) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(id);
    if (!windowGeneration) return;
    if (xserver.isDisplayX()) {
        displayX.queueWindowEvent([id, windowGeneration] {
            auto current = windowManager.getWindow(id);
            if (!current || current->generation != windowGeneration) return;
            current->hasContent = true;
            displayX.requestWindowUpdateOnWorker(current);
        });
    } else {
        renderer.queueEvent([id, windowGeneration] {
            auto current = windowManager.getWindow(id);
            if (current && current->generation == windowGeneration) current->hasContent = true;
        });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeReparentWindow(JNIEnv *env, jobject thiz, jint id, jint parentId, jshort x, jshort y) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(id);
    const uint64_t parentGeneration = windowManager.getWindowGeneration(parentId);
    if (!windowGeneration || !parentGeneration) return;

    auto reparent = [id, parentId, x, y, windowGeneration, parentGeneration](bool useDisplayX) {
        auto current = windowManager.getWindow(id);
        auto currentParent = windowManager.getWindow(parentId);
        if (!current || !currentParent || current->generation != windowGeneration || currentParent->generation != parentGeneration)
            return;
        current->x = x;
        current->y = y;
        windowManager.reparentWindow(current, currentParent);
        if (useDisplayX) displayX.reparentWindow(current, currentParent);
        else {
            renderer.updateWindowPosition(current);
            renderer.updateScene();
        }
    };

    if (xserver.isDisplayX())
        displayX.queueWindowEvent([reparent] { reparent(true); });
    else {
        renderer.queueEvent([reparent] { reparent(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeToggleFullscreen(JNIEnv *env, jobject thiz) {
    if (xserver.isDisplayX()) {
        // Queued window events execute while windowLock is already held.
        displayX.queueWindowEvent([] { displayX.toggleFullscreenOnWorker(); });
    } else {
        renderer.toggleFullscreen.store(true, std::memory_order_relaxed);
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeSetCursorVisible(JNIEnv *env, jobject thiz, jboolean visible) {
    renderer.cursorVisible.store(visible, std::memory_order_relaxed);
    displayX.cursorVisible.store(visible, std::memory_order_relaxed);
    
    if (xserver.isDisplayX())
        displayX.queueCursorEvent([] { displayX.showCursor(); });
    else
        renderer.requestRenderer();
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeSetShowFPS(JNIEnv *env, jobject thiz, jboolean showFPS) {
    xserver.isShowFPS.store(showFPS, std::memory_order_relaxed);
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeSetScreenOffsetYRelativeToCursor(JNIEnv *env, jobject thiz, jboolean cond) {
    renderer.screenOffsetYRelativeToCursor = cond;
    if (!xserver.isDisplayX())
        renderer.requestRenderer();
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeSetMagnifierZoom(JNIEnv *env, jobject thiz, float magnifierZoom) {
    renderer.magnifierZoom = magnifierZoom;
    if (!xserver.isDisplayX())
        renderer.requestRenderer();
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeSetUnviewableWMClass(JNIEnv *env, jobject thiz, jstring unviewableWMName) {
    if (!unviewableWMName) return;
    const char *chars = env->GetStringUTFChars(unviewableWMName, nullptr);
    if (!chars) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }
    std::string str(chars);
    env->ReleaseStringUTFChars(unviewableWMName, chars);
    windowManager.setUnviewableWMClass(std::move(str));
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeSetWindowClassName(JNIEnv *env, jobject thiz, jint id, jstring className) {
    if (!className) return;
    uint64_t windowGeneration = 0;
    jobject attributes = windowManager.getWindowAttributesLocal(env, id, &windowGeneration);
    if (!attributes || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        if (attributes) env->DeleteLocalRef(attributes);
        return;
    }

    const char *chars = env->GetStringUTFChars(className, nullptr);
    if (!chars || env->ExceptionCheck()) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(attributes);
        return;
    }
    std::string value(chars);
    env->ReleaseStringUTFChars(className, chars);
    const jboolean enabled = env->CallBooleanMethod(attributes, cache.windowAttributesIsEnabled);
    env->DeleteLocalRef(attributes);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }

    auto updateClass = [id, windowGeneration, value, enabled](bool useDisplayX) {
        auto current = windowManager.getWindow(id);
        if (!current || current->generation != windowGeneration) return;
        current->className = value;
        current->enabled = enabled;
        if (useDisplayX) {
            if (current->mapped && current->drawable)
                displayX.requestWindowUpdateOnWorker(current);
        } else renderer.updateScene();
    };
    if (xserver.isDisplayX())
        displayX.queueWindowEvent([updateClass] { updateClass(true); });
    else {
        renderer.queueEvent([updateClass] { updateClass(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeCreateSurface(JNIEnv *env, jobject thiz, jobject surface) {
    std::lock_guard<std::mutex> lifecycleLock(nativeLifecycleMutex);
    if (!nativeStarted || !surface) return;

    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window) return;

    if (xserver.isDisplayX())
        displayX.createSurface(window);
    else
        renderer.createSurface(window);
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeDestroySurface(JNIEnv *env, jobject thiz) {
    std::lock_guard<std::mutex> lifecycleLock(nativeLifecycleMutex);
    if (!nativeStarted) return;

    if (xserver.isDisplayX())
        displayX.destroySurface();
    else     
        renderer.destroySurface();
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeChangeSurface(JNIEnv *env, jobject thiz, jint width, jint height) {
    std::lock_guard<std::mutex> lifecycleLock(nativeLifecycleMutex);
    if (!nativeStarted) return;

    if (xserver.isDisplayX())
        displayX.changeSurface(width, height);
    else    
        renderer.changeSurface(width, height);
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativePause(JNIEnv *env, jobject thiz) {
    std::lock_guard<std::mutex> lifecycleLock(nativeLifecycleMutex);
    if (!nativeStarted) return;

    if (xserver.isDisplayX())
        displayX.pause();
    else
        renderer.pause();
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeResume(JNIEnv *env, jobject thiz) {
    std::lock_guard<std::mutex> lifecycleLock(nativeLifecycleMutex);
    if (!nativeStarted) return;

    if (xserver.isDisplayX())
        displayX.resume();
    else
        renderer.resume();
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeStop(JNIEnv *env, jobject thiz) {
    std::lock_guard<std::mutex> lifecycleLock(nativeLifecycleMutex);
    if (!nativeStarted) return;

    if (xserver.isDisplayX())
        displayX.stop();
    else
        renderer.stop();

    // Renderer threads are now stopped, so no queued callback can use these
    // objects or their JNI references.
    windowManager.clear();
    cursorManager.clear();

    cache.deleteGlobalRef(xserver.windowManager);
    cache.deleteGlobalRef(xserver.inputDeviceManager);
    cache.deleteGlobalRef(xserver.xserver);
    cache.deleteGlobalRef(xserver.xserverDisplayActivity);
    xserver.windowManager = nullptr;
    xserver.inputDeviceManager = nullptr;
    xserver.xserver = nullptr;
    xserver.xserverDisplayActivity = nullptr;
    xserver.displayDriver.clear();
    xserver.refreshRate = 0.0f;
    xserver.isShowFPS.store(false, std::memory_order_relaxed);
    nativeStarted = false;
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeAddDirectContent(JNIEnv *env, jobject thiz, jint windowId, jobject drawableObj) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(windowId);
    if (!windowGeneration || !drawableObj) return;

    auto drawable = std::make_unique<Drawable>();
    drawable->id = env->GetIntField(drawableObj, cache.drawableID);
    drawable->glTexture = nullptr;
    drawable->width = env->GetShortField(drawableObj, cache.drawableWidth);
    drawable->height = env->GetShortField(drawableObj, cache.drawableHeight);
    drawable->data = nullptr;
    drawable->format = env->GetIntField(drawableObj, cache.drawableFormat);
    drawable->ahb = (AHardwareBuffer *)env->GetLongField(drawableObj, cache.drawableAHB);
    drawable->stride = env->GetShortField(drawableObj, cache.drawableStride);
    drawable->isDirectContent = true;
    drawable->isDisplayX = false;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    drawable->drawableObj = env->NewGlobalRef(drawableObj);
    if (env->ExceptionCheck() || !drawable->drawableObj) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return;
    }

    auto pendingDrawable = std::make_shared<std::unique_ptr<Drawable>>(std::move(drawable));
    auto addContent = [windowId, windowGeneration, pendingDrawable] {
        auto current = windowManager.getWindow(windowId);
        if (!current || current->generation != windowGeneration || !*pendingDrawable) return;
        auto content = std::move(*pendingDrawable);
        if (current->parent) current->parent->surface = current;
        current->externalContent = nullptr;
        current->directContents[content->id] = std::move(content);
    };
    if (xserver.isDisplayX())
        displayX.queueWindowEvent([addContent] { addContent(); });
    else {
        renderer.queueEvent([addContent] { addContent(); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeUpdateDirectContent(jint windowId, jint drawableId) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(windowId);
    if (!windowGeneration) return;
    auto updateContent = [windowId, windowGeneration, drawableId](bool useDisplayX) {
        auto current = windowManager.getWindow(windowId);
        if (!current || current->generation != windowGeneration) return;
        auto it = current->directContents.find(drawableId);
        if (it == current->directContents.end() || !it->second) return;
        current->externalContent = it->second.get();
        if (useDisplayX) displayX.requestWindowUpdateOnWorker(current);
    };
    if (xserver.isDisplayX())
        displayX.queueWindowEvent([updateContent] { updateContent(true); });
    else {
        renderer.queueEvent([updateContent] { updateContent(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeRemoveDirectContent(JNIEnv *env, jclass obj, jint windowId, jint drawableId) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(windowId);
    if (!windowGeneration) return;
    auto removeContent = [windowId, windowGeneration, drawableId](bool useDisplayX) {
        auto current = windowManager.getWindow(windowId);
        if (!current || current->generation != windowGeneration) return;
        auto it = current->directContents.find(drawableId);
        if (it == current->directContents.end()) return;
        if (current->externalContent == it->second.get()) current->externalContent = nullptr;
        if (useDisplayX) displayX.removeDrawableRequestsOnWorker(it->second.get());
        if (!useDisplayX && it->second->glTexture)
            renderer.destroyTexture(it->second->glTexture.get());
        current->directContents.erase(it);
    };
    if (xserver.isDisplayX())
        displayX.queueWindowEvent([removeContent] { removeContent(true); });
    else {
        renderer.queueEvent([removeContent] { removeContent(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_nativeSetCompositeRedirected(JNIEnv *env, jclass obj, jint windowId, jboolean redirected) {
    const uint64_t windowGeneration = windowManager.getWindowGeneration(windowId);
    if (!windowGeneration) return;
    auto update = [windowId, windowGeneration, redirected] {
        auto current = windowManager.getWindow(windowId);
        if (current && current->generation == windowGeneration)
            current->compositeRedirected = redirected;
    };
    if (xserver.isDisplayX())
        displayX.queueWindowEvent(update);
    else {
        renderer.queueEvent(update);
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_criticalCompositeRedirect(jint srcDrawableId, jint dstDrawableId, jshort dstX, jshort dstY) {
    const uint64_t srcGeneration = windowManager.getWindowGeneration(srcDrawableId);
    const uint64_t dstGeneration = windowManager.getWindowGeneration(dstDrawableId);
    if (!srcGeneration || !dstGeneration) return;

    auto updateComposite = [srcDrawableId, dstDrawableId, srcGeneration, dstGeneration, dstX, dstY](bool useDisplayX) {
        auto src = windowManager.getWindow(srcDrawableId);
        auto dst = windowManager.getWindow(dstDrawableId);
        if (!src || !dst || src->generation != srcGeneration || dst->generation != dstGeneration || src->isAncestorOf(dst))
            return;
        auto sibling = src->getWindowSibling(dst);
        if (!sibling) return;

        bool positionChanged = false;
        bool zOrderChanged = false;
        const int posX = dst->x + dstX;
        const int posY = dst->y + dstY;
        if (sibling->x != posX || sibling->y != posY) {
            sibling->x = posX;
            sibling->y = posY;
            positionChanged = true;
        }
        if (sibling->z_order <= dst->z_order) {
            windowManager.changeZOrder(1, sibling, dst);
            zOrderChanged = true;
        }
        if (useDisplayX) {
            if (positionChanged) displayX.changeGeometry(sibling, false);
            if (zOrderChanged) displayX.changeZOrder(sibling);
        } else if (positionChanged || zOrderChanged) {
            renderer.updateWindowPosition(sibling);
            renderer.updateScene();
        }
    };

    if (xserver.isDisplayX())
        displayX.queueWindowEvent([updateComposite] { updateComposite(true); });
    else {
        renderer.queueEvent([updateComposite] { updateComposite(false); });
        renderer.requestRenderer();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_winlator_cmod_widget_XServerView_registerNatives(JNIEnv* env, jclass type) {
    const JNINativeMethod methods[] = {
        {"nativePointerMove", "(II)V", reinterpret_cast<void*>(Java_com_winlator_cmod_widget_XServerView_nativePointerMove)},
        {"nativeUpdateWindowContent", "(I)V", reinterpret_cast<void*>(Java_com_winlator_cmod_widget_XServerView_nativeUpdateWindowContent)},
        {"nativeUpdateDirectContent", "(II)V", reinterpret_cast<void*>(Java_com_winlator_cmod_widget_XServerView_nativeUpdateDirectContent)},
        {"criticalCompositeRedirect", "(IISS)V", reinterpret_cast<void*>(Java_com_winlator_cmod_widget_XServerView_criticalCompositeRedirect)},
    };
    env->RegisterNatives(type, methods, sizeof(methods) / sizeof(methods[0]));
}
