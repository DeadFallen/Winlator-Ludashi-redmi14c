#pragma once

#include <atomic>
#include <jni.h>
#include <android/native_window_jni.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <android/surface_control.h>

#define EGL_EGLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <vulkan/vulkan.h>
#include <vulkan/vulkan_android.h>

#define HAL_PIXEL_FORMAT_BGRA_8888 5

#define LOAD_METHOD_ID(method, env, cls, name, sig) do { \
    if (!(cls) || (env)->ExceptionCheck()) return fail(); \
    (method) = (env)->GetMethodID((cls), (name), (sig)); \
    if (!(method) || (env)->ExceptionCheck()) { \
        if ((env)->ExceptionCheck()) (env)->ExceptionClear(); \
        return fail(); \
    } \
} while (0)

#define LOAD_FIELD_ID(field, env, cls, name, sig) do { \
    if (!(cls) || (env)->ExceptionCheck()) return fail(); \
    (field) = (env)->GetFieldID((cls), (name), (sig)); \
    if (!(field) || (env)->ExceptionCheck()) { \
        if ((env)->ExceptionCheck()) (env)->ExceptionClear(); \
        return fail(); \
    } \
} while (0)
    
class JNIXServer {
    public:
        jobject windowManager{nullptr};
        jobject inputDeviceManager{nullptr};
        jobject xserver{nullptr};
        jobject xserverDisplayActivity{nullptr};
        std::string displayDriver;
        float refreshRate{0.0f};
        std::atomic_bool isShowFPS{false};
        
        JNIXServer() {}
        
        bool isDisplayX() {
            return displayDriver == "displayx";
        }
};

class JNICache {
    public: 
        JavaVM *vm{nullptr};
        
        jclass xserverClass{};
        jmethodID getDisplayDriver{};
        jmethodID getRefreshRate{};
        jfieldID windowManager{};
        jfieldID inputDeviceManager{};
        
        jclass inputDeviceManagerClass{};
        jmethodID getPointWindow{};
        
        jclass windowManagerClass{};
        jfieldID rootWindow{};
        
        jclass cursorClass{};
        jmethodID cursorIsVisible{};
        jfieldID cursorID{};
        jfieldID cursorHotspotX{};
        jfieldID cursorHotspotY{};
        jfieldID cursorImage{};
        
        jclass windowClass{};
        jmethodID windowGetWidth{};
        jmethodID windowGetHeight{};
        jmethodID windowGetX{};
        jmethodID windowGetY{};
        jmethodID windowGetClassName{};
        jmethodID windowGetContent{};
        jmethodID windowIsInputOutput{};
        jfieldID windowID{};
        jfieldID windowAttributes{};
        
        jclass windowAttributesClass{};
        jmethodID windowAttributesIsEnabled{};
        
        jclass drawableClass{};
        jfieldID drawableID{};
        jfieldID drawableAHB{};
        jfieldID drawableStride{};
        jfieldID drawableWidth{};
        jfieldID drawableHeight{};
        jfieldID drawableFormat{};
        
        jclass gpuImageClass{};
        jmethodID gpuImageGetStride{};
        jfieldID gpuImageHardwareBufferPtr{};
        jfieldID gpuImageFormat{};
        
        jclass xserverDisplayActivityClass{};
        jmethodID updateFrameRating{};
        jmethodID isShowFPS{};
        jfieldID performanceMode{};
        jfieldID presentRR{};
        jfieldID precisePresentation{};
        jfieldID textureFilter{};
        
        JNICache() {}
        
        JNIEnv *getEnv() {
            return getEnv(nullptr);
        }

        JNIEnv *getEnv(bool *attached) {
            if (attached) *attached = false;
            if (!vm) return nullptr;

            JNIEnv *env = nullptr;
            jint result = vm->GetEnv((void**)&env, JNI_VERSION_1_6);
            if (result == JNI_OK) return env;
            if (result != JNI_EDETACHED) return nullptr;

            if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK)
                return nullptr;
            if (attached) *attached = true;
            return env;
        }

        void deleteGlobalRef(jobject ref) {
            if (!ref) return;
            bool attached = false;
            JNIEnv *env = getEnv(&attached);
            if (env) env->DeleteGlobalRef(ref);
            if (attached) vm->DetachCurrentThread();
        }

        void detachEnv(JNIEnv *env) {
            (void)env;
            if (vm) vm->DetachCurrentThread();
        }
        
        bool init(JavaVM *vm, JNIEnv *env) {
            if (!vm || !env) return false;
            this->vm = vm;

            jclass localClasses[9] = {};
            auto fail = [&]() -> bool {
                if (env->ExceptionCheck()) env->ExceptionClear();
                for (jclass cls : localClasses)
                    if (cls) env->DeleteLocalRef(cls);

                jclass *globalClasses[] = {
                    &xserverClass, &windowClass, &windowAttributesClass,
                    &windowManagerClass, &inputDeviceManagerClass,
                    &drawableClass, &cursorClass, &gpuImageClass,
                    &xserverDisplayActivityClass
                };
                for (jclass *cls : globalClasses) {
                    if (*cls) env->DeleteGlobalRef(*cls);
                    *cls = nullptr;
                }
                this->vm = nullptr;
                return false;
            };

            const char *classNames[] = {
                "com/winlator/cmod/xserver/XServer",
                "com/winlator/cmod/xserver/Window",
                "com/winlator/cmod/xserver/WindowAttributes",
                "com/winlator/cmod/xserver/WindowManager",
                "com/winlator/cmod/xserver/InputDeviceManager",
                "com/winlator/cmod/xserver/Drawable",
                "com/winlator/cmod/xserver/Cursor",
                "com/winlator/cmod/renderer/GPUImage",
                "com/winlator/cmod/XServerDisplayActivity"
            };
            for (size_t i = 0; i < 9; ++i) {
                localClasses[i] = env->FindClass(classNames[i]);
                if (!localClasses[i] || env->ExceptionCheck()) return fail();
            }

            jclass localXServer = localClasses[0];
            jclass localWindow = localClasses[1];
            jclass localWindowAttributes = localClasses[2];
            jclass localWindowManager = localClasses[3];
            jclass localInputDeviceManager = localClasses[4];
            jclass localDrawable = localClasses[5];
            jclass localCursor = localClasses[6];
            jclass localGPUImage = localClasses[7];
            jclass localDisplayActivity = localClasses[8];

            LOAD_METHOD_ID(getDisplayDriver, env, localXServer, "getDisplayDriver", "()Ljava/lang/String;");
            LOAD_METHOD_ID(getRefreshRate, env, localDisplayActivity, "getRefreshRate", "()F");
            LOAD_FIELD_ID(windowManager, env, localXServer, "windowManager", "Lcom/winlator/cmod/xserver/WindowManager;");
            LOAD_FIELD_ID(inputDeviceManager, env, localXServer, "inputDeviceManager", "Lcom/winlator/cmod/xserver/InputDeviceManager;");
            LOAD_METHOD_ID(getPointWindow, env, localInputDeviceManager, "getPointWindow", "()Lcom/winlator/cmod/xserver/Window;");
            LOAD_FIELD_ID(rootWindow, env, localWindowManager, "rootWindow", "Lcom/winlator/cmod/xserver/Window;");

            LOAD_METHOD_ID(windowGetHeight, env, localWindow, "getHeight", "()S");
            LOAD_METHOD_ID(windowGetWidth, env, localWindow, "getWidth", "()S");
            LOAD_METHOD_ID(windowGetX, env, localWindow, "getX", "()S");
            LOAD_METHOD_ID(windowGetY, env, localWindow, "getY", "()S");
            LOAD_METHOD_ID(windowGetClassName, env, localWindow, "getClassName", "()Ljava/lang/String;");
            LOAD_METHOD_ID(windowGetContent, env, localWindow, "getContent", "()Lcom/winlator/cmod/xserver/Drawable;");
            LOAD_METHOD_ID(windowIsInputOutput, env, localWindow, "isInputOutput", "()Z");
            LOAD_FIELD_ID(windowID, env, localWindow, "id", "I");
            LOAD_FIELD_ID(windowAttributes, env, localWindow, "attributes", "Lcom/winlator/cmod/xserver/WindowAttributes;");
            LOAD_METHOD_ID(windowAttributesIsEnabled, env, localWindowAttributes, "isEnabled", "()Z");

            LOAD_FIELD_ID(drawableID, env, localDrawable, "id", "I");
            LOAD_FIELD_ID(drawableWidth, env, localDrawable, "width", "S");
            LOAD_FIELD_ID(drawableHeight, env, localDrawable, "height", "S");
            LOAD_FIELD_ID(drawableAHB, env, localDrawable, "backingAHB", "J");
            LOAD_FIELD_ID(drawableStride, env, localDrawable, "stride", "S");
            LOAD_FIELD_ID(drawableFormat, env, localDrawable, "format", "I");

            LOAD_METHOD_ID(cursorIsVisible, env, localCursor, "isVisible", "()Z");
            LOAD_FIELD_ID(cursorID, env, localCursor, "id", "I");
            LOAD_FIELD_ID(cursorHotspotX, env, localCursor, "hotSpotX", "I");
            LOAD_FIELD_ID(cursorHotspotY, env, localCursor, "hotSpotY", "I");
            LOAD_FIELD_ID(cursorImage, env, localCursor, "cursorImage", "Lcom/winlator/cmod/xserver/Drawable;");

            LOAD_METHOD_ID(gpuImageGetStride, env, localGPUImage, "getStride", "()S");
            LOAD_FIELD_ID(gpuImageHardwareBufferPtr, env, localGPUImage, "hardwareBufferPtr", "J");
            LOAD_FIELD_ID(gpuImageFormat, env, localGPUImage, "format", "I");

            LOAD_METHOD_ID(updateFrameRating, env, localDisplayActivity, "updateFrameRating", "(Lcom/winlator/cmod/xserver/Window;)V");
            LOAD_METHOD_ID(isShowFPS, env, localDisplayActivity, "isShowFPS", "()Z");
            LOAD_FIELD_ID(performanceMode, env, localDisplayActivity, "performanceMode", "Z");
            LOAD_FIELD_ID(presentRR, env, localDisplayActivity, "presentRR", "Z");
            LOAD_FIELD_ID(precisePresentation, env, localDisplayActivity, "precisePresentation", "Z");
            LOAD_FIELD_ID(textureFilter, env, localDisplayActivity, "textureFilter", "I");

            jclass *globalClasses[] = {
                &xserverClass, &windowClass, &windowAttributesClass,
                &windowManagerClass, &inputDeviceManagerClass,
                &drawableClass, &cursorClass, &gpuImageClass,
                &xserverDisplayActivityClass
            };
            for (size_t i = 0; i < 9; ++i) {
                *globalClasses[i] = (jclass)env->NewGlobalRef(localClasses[i]);
                if (!*globalClasses[i] || env->ExceptionCheck()) return fail();
            }

            for (jclass cls : localClasses)
                if (cls) env->DeleteLocalRef(cls);
            return true;
        }
};

extern JNICache cache;
