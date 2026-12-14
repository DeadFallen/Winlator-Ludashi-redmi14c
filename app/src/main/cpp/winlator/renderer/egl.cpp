#include "egl.hpp"

#define LOG_TAG "EGLRenderer"
#define printf(...) __android_log_print(ANDROID_LOG_DEBUG, LOG_TAG, __VA_ARGS__)

void EGLRenderer::start() {
    stopped = false;
    renderingThread = std::thread(&EGLRenderer::renderingThreadLoop, this);
}

void EGLRenderer::queueEvent(std::function<void()> func) {
    auto lock = renderLock.lock();
    if (stopped) return;
    eventQueue.push(std::move(func));
    renderLock.notify();
}

void EGLRenderer::requestRenderer() {
    auto lock = renderLock.lock();
    if (stopped) return;
    requestUpdate = true;
    renderLock.notify();
}

void EGLRenderer::createSurface(ANativeWindow *window) {
    if (!window) return;
    bool hasOldWindow = false;
    {
        auto lock = renderLock.lock();
        hasOldWindow = this->window != nullptr;
    }
    if (hasOldWindow) destroySurface();

    auto lock = renderLock.lock();
    if (stopped) {
        lock.unlock();
        ANativeWindow_release(window);
        return;
    }
    this->window = window;
    state = State::CREATE_SURFACE;
    renderLock.notify();
    renderLock.wait(lock, [&]{ return state == State::NONE; });
}

void EGLRenderer::destroySurface() {
    auto lock = renderLock.lock();
    ANativeWindow *oldWindow = this->window;
    this->window = nullptr;
    state = State::DESTROY_SURFACE;
    renderLock.notify();
    renderLock.wait(lock, [&]{ return state == State::NONE; });
    lock.unlock();

    if (oldWindow)
        ANativeWindow_release(oldWindow);
}

void EGLRenderer::changeSurface(int width, int height) {
    auto lock = renderLock.lock();
    this->surfaceWidth = width;
    this->surfaceHeight = height;
    state = State::CHANGE_SURFACE;
    renderLock.notify();
    renderLock.wait(lock, [&]{ return state == State::NONE; });
}

void EGLRenderer::stop() {
    {
        auto lock = renderLock.lock();
        stopped = true;
        renderLock.notify();
    }
    if (renderingThread.joinable() &&
        renderingThread.get_id() == std::this_thread::get_id())
        return;
    if (renderingThread.joinable())
        renderingThread.join();

    ANativeWindow *oldWindow = nullptr;
    {
        auto lock = renderLock.lock();
        oldWindow = window;
        window = nullptr;
        while (!eventQueue.empty()) eventQueue.pop();
        requestUpdate = false;
        state = State::NONE;
        renderLock.notify();
    }
    if (oldWindow)
        ANativeWindow_release(oldWindow);
}

void EGLRenderer::pause() {
    auto lock = renderLock.lock();
    state = State::PAUSE;
    renderLock.notify();
    renderLock.wait(lock, [&]{ return state == State::NONE; });
}

void EGLRenderer::resume() {
    auto lock = renderLock.lock();
    state = State::RESUME;
    renderLock.notify();
    renderLock.wait(lock, [&]{ return state == State::NONE; });
}

void EGLRenderer::renderingThreadLoop() {
    bool createEGLSurface = false;
    bool surfaceChanged = false;
    bool hasSurface = false;
    bool paused = false;
    bool badSurface = false;
    bool badContext = false;
    int w = 0;
    int h = 0;
    
    bool attachedEnv = false;
    this->env = cache->getEnv(&attachedEnv);
    if (!this->env) {
        printf("Failed to attach rendering thread to JVM");
        auto lock = renderLock.lock();
        state = State::NONE;
        stopped = true;
        renderLock.notify();
        return;
    }
    
    while (true) {
        std::function<void()> func = nullptr;
        bool requestRender = false;
        bool sizeChanged = false;
        
        auto lock = renderLock.lock();
        renderLock.wait(lock, [&]{ 
            if (paused) {
                return stopped || state != State::NONE || !eventQueue.empty();
            } else {
                return stopped || state != State::NONE || !eventQueue.empty() || requestUpdate;
            } 
        });
        
        State currState = state;
        state = State::NONE;
        
        if (stopped) {
            printf("Stopping renderingThread");
            if (surface != EGL_NO_SURFACE) {
                eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                destroyEGLSurface();
            }
            if (window) {
                ANativeWindow_release(window);
                window = nullptr;
            }
            if (attachedEnv) cache->vm->DetachCurrentThread();
            return;
        }
        
        if (!eventQueue.empty()) {
            func = eventQueue.front();
            eventQueue.pop();
            lock.unlock();
            func();
            continue;
        }    
        
        if (currState == State::PAUSE) {
            printf("Received state PAUSE");
            paused = true;
            renderLock.notify();
        }
            
        if (currState == State::RESUME) {
            printf("Received state RESUME");
            paused = false;
            renderLock.notify();
        }
        
        if (badSurface || badContext) {
            printf("Invalidating current context and surface");
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        
        if (badContext) {
            printf("Destroying invalid context");
            destroyEGLContext();
            badContext = false;
        }
        
        if (badSurface) {
            printf("Destroying invalid surface");
            destroyEGLSurface();
            badSurface = false;
        }
        
        if (currState == State::CREATE_SURFACE) {
            printf("Received state CREATE_SURFACE");
            hasSurface = true;
            renderLock.notify();
        }
            
        if (currState == State::CHANGE_SURFACE) {
            printf("Received state CHANGE_SURFACE");
            viewTransformation.update(surfaceWidth, surfaceHeight, windowManager->getRootWindow()->width, windowManager->getRootWindow()->height);    
            viewportNeedsUpdate = true;
            surfaceChanged = true;
            sizeChanged = true;
            requestUpdate = true;
            renderLock.notify();
        }
            
        if (currState == State::DESTROY_SURFACE) {
            printf("Received state DESTROY_SURFACE");
            hasSurface = false;
            surfaceChanged = false;
            if (surface != EGL_NO_SURFACE) {
                eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                destroyEGLSurface();
            }
            badSurface = false;
            renderLock.notify();
        }
            
        if (requestUpdate && hasSurface && surfaceChanged && !badSurface && !badContext && !paused) {
            const bool contextReady = context != EGL_NO_CONTEXT || init();
            if (contextReady) {
                if (surface == EGL_NO_SURFACE) createEGLSurface = true;
                requestRender = requestUpdate;
            }
            requestUpdate = false;
        }
        
        lock.unlock();
        
        if (createEGLSurface) {
            if (!this->createEGLSurface(this->window))
                requestRender = false;
            createEGLSurface = false;
        }
        
        if (sizeChanged && surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT) {
            printf("Redrawing screen after surface changed");
            EGLBoolean ret = drawFrame();
            if (ret == EGL_FALSE) {
                printf("Failed to redraw screen");
                requestRender = false;
                int error = eglGetError();
                if (error == EGL_BAD_SURFACE) badSurface = true;
                else if (error == EGL_CONTEXT_LOST) badContext = true;
            }
        }
        
        if (requestRender && surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT) {
            EGLBoolean ret = drawFrame();
            if (ret == EGL_FALSE) {
                printf("Failed to draw frame");
                int error = eglGetError();
                if (error == EGL_BAD_SURFACE) badSurface = true;
                else if (error == EGL_CONTEXT_LOST) badContext = true;
            }
        }
    }
}

EGLBoolean EGLRenderer::drawFrame() {
    if (display == EGL_NO_DISPLAY || surface == EGL_NO_SURFACE ||
        context == EGL_NO_CONTEXT || !drawableShader ||
        surfaceWidth <= 0 || surfaceHeight <= 0)
        return EGL_FALSE;

    auto rootWindow = windowManager->getRootWindow();
    if (!rootWindow || rootWindow->width <= 0 || rootWindow->height <= 0)
        return EGL_FALSE;

    if (toggleFullscreen.exchange(false, std::memory_order_relaxed)) {
        fullscreen = !fullscreen;
        viewportNeedsUpdate = true;
    }
        
    const bool offsetYRelativeToCursor = screenOffsetYRelativeToCursor.load(std::memory_order_relaxed);
    const bool useMagnifier = magnifierEnabled.load(std::memory_order_relaxed);
    const float configuredMagnifierZoom = magnifierZoom.load(std::memory_order_relaxed);

    if (viewportNeedsUpdate && useMagnifier) {
        if (fullscreen) {
            glViewport(0, 0, surfaceWidth, surfaceHeight);
        }
        else {
            glViewport(viewTransformation.viewOffsetX, viewTransformation.viewOffsetY, viewTransformation.viewWidth, viewTransformation.viewHeight);
        }
            
        viewportNeedsUpdate = false;
    }
    
    glClear(GL_COLOR_BUFFER_BIT);
        
    const auto pointerPosition = cursorManager->pointer.getPosition();
    if (useMagnifier) {
        float pointerX = 0;
        float pointerY = 0;
        float magnifierZoom = !offsetYRelativeToCursor ? configuredMagnifierZoom : 1.0f;

        if (magnifierZoom != 1.0f) {
            pointerX = std::clamp(pointerPosition.first * magnifierZoom - windowManager->getRootWindow()->width * 0.5f, 0.0f, windowManager->getRootWindow()->width * std::abs(1.0f - magnifierZoom));
        }

        if (offsetYRelativeToCursor || magnifierZoom != 1.0f) {
            float scaleY = magnifierZoom != 1.0f ? std::abs(1.0f - magnifierZoom) : 0.5f;
            float offsetY = windowManager->getRootWindow()->height * (offsetYRelativeToCursor ? 0.25f : 0.5f);
            pointerY = std::clamp(pointerPosition.second * magnifierZoom - offsetY, 0.0f, windowManager->getRootWindow()->height * scaleY);
        }
        
        XForm::makeTransform(tmpXForm2, -pointerX, -pointerY, magnifierZoom, magnifierZoom, 0.0f);
    } else {
        if (!fullscreen) {
            int pointerY = 0;
            if (offsetYRelativeToCursor) {
                uint16_t halfScreenHeight = (uint16_t)(windowManager->getRootWindow()->height / 2);
                pointerY = std::clamp<int>(pointerPosition.second - halfScreenHeight / 2, 0, halfScreenHeight);
            }
            
            XForm::makeTransform(tmpXForm2, viewTransformation.sceneOffsetX, viewTransformation.sceneOffsetY - pointerY, viewTransformation.sceneScaleX, viewTransformation.sceneScaleY, 0.0f);
            glEnable(GL_SCISSOR_TEST);
            glScissor(viewTransformation.viewOffsetX, viewTransformation.viewOffsetY, viewTransformation.viewWidth, viewTransformation.viewHeight);
            
        } else {
            XForm::identity(tmpXForm2);
        }
    }
    
    drawableShader->use();
    if (!textureSamplerInitialized) {
        glUniform1i(drawableShader->getTextureLocation(), 0);
        textureSamplerInitialized = true;
    }
    if (cachedViewWidth != rootWindow->width || cachedViewHeight != rootWindow->height) {
        glUniform2f(drawableShader->getViewSizeLocation(), rootWindow->width, rootWindow->height);
        cachedViewWidth = rootWindow->width;
        cachedViewHeight = rootWindow->height;
    }
        
    renderWindows();
    if (cursorVisible.load(std::memory_order_relaxed)) renderCursor();
    
    drawableShader->disable();
        
    if (!magnifierEnabled && !fullscreen) {
        glDisable(GL_SCISSOR_TEST);
    }
    
    return eglSwapBuffers(display, surface);
}
    
void EGLRenderer::renderWindows() {
    for (const auto& renderableWindow : renderableWindows) {
        
        auto window = renderableWindow.window;
        if (!window) continue;
        if (!window->hasContent && !window->hasExternalContents()) continue;
        if (window->isHidden()) continue;
        
            
        if (window->hasExternalContents())
            renderDrawable(window->externalContent, renderableWindow.rootX, renderableWindow.rootY, true);
        else
            renderDrawable(window->drawable.get(), renderableWindow.rootX, renderableWindow.rootY, true);
    }
}

void EGLRenderer::renderCursor() {
    if (!env || !xServer->inputDeviceManager) return;
    jobject pointWindowObj = env->CallObjectMethod(xServer->inputDeviceManager, cache->getPointWindow);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    if (pointWindowObj == nullptr) return;

    jint id = env->GetIntField(pointWindowObj, cache->windowID);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(pointWindowObj);
        return;
    }
    env->DeleteLocalRef(pointWindowObj);

    auto pointWindow = windowManager->getWindow(id);
    auto cursor = (pointWindow != nullptr) ? pointWindow->cursor : nullptr;
    auto rootCursor = cursorManager->getRootCursor();
    auto rootWindow = windowManager->getRootWindow();
    if (!rootWindow || rootWindow->width <= 0 || rootWindow->height <= 0) return;
    const auto cursorPosition = cursorManager->pointer.getPosition();
    int x = std::clamp(cursorPosition.first, 0, rootWindow->width - 1);
    int y = std::clamp(cursorPosition.second, 0, rootWindow->height - 1);

    if (cursor != nullptr) {
        if (cursor->visible.load(std::memory_order_relaxed) && cursor->image)
            renderDrawable(cursor->image.get(), x - cursor->hotspotX, y - cursor->hotspotY, false);
    }
    else if (rootCursor != nullptr && rootCursor->image != nullptr) {
        renderDrawable(rootCursor->image.get(), x, y, false);
    }
}
void EGLRenderer::renderDrawable(Drawable *drawable, int x, int y, bool isWindow) {
    if (drawable == nullptr) return;
    
    if (drawable->glTexture == nullptr) {
        if (drawable->ahb != nullptr) 
            drawable->glTexture = allocateTextureDirect(drawable->ahb);
        else if (drawable->data != nullptr)
            drawable->glTexture = allocateTexture(drawable->width, drawable->height);
    }    
    else if (drawable->glTexture->sizeChanged) {
        if (drawable->ahb != nullptr) {
            if (!reallocateTextureDirect(drawable->glTexture.get(), drawable->ahb))
                drawable->glTexture.reset();
        } else {
            reallocateTexture(drawable->glTexture.get(), drawable->width, drawable->height);
            drawable->glTexture->sizeChanged = false;
        }
    }
        
    if (!drawable->glTexture) return;

    bool textureBound = false;
    if (drawable->glTexture->isDirty) {
        updateTextureDrawable(drawable->glTexture.get(), drawable->width, drawable->height, drawable->data);
        drawable->glTexture->isDirty = false;
        textureBound = true;
    }    
    
    if (drawable->glTexture) {
        XForm::set(tmpXForm1, x, y, drawable->width, drawable->height);
        XForm::multiply(tmpXForm1, tmpXForm1, tmpXForm2);
        renderDrawable(drawable->glTexture.get(), 6, tmpXForm1, isWindow,
                !drawable->isDirectContent && drawable->format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM, textureBound);
    }
}

void EGLRenderer::updateScene() {
    renderableWindows.clear();
    collectRenderableWindows(windowManager->getRootWindow(), windowManager->getRootWindow()->x, windowManager->getRootWindow()->y);
}

void EGLRenderer::collectRenderableWindows(Window *window, int x, int y) {
    if (!window->mapped || !window->inputOutput) return;
    
    if (window != windowManager->getRootWindow()) {
        bool viewable = env->CallBooleanMethod(window->attributes, cache->windowAttributesIsEnabled);
        bool renderable = window->width > 1 && window->height > 1;

        if (viewable && renderable) {
            renderableWindows.push_back({x, y, window});
        }    
    }

    for (const auto& child : window->children) {
        collectRenderableWindows(child, child->x + x, child->y + y);
    }
}

void EGLRenderer::updateWindowPosition(Window* window) {
    for (auto& renderableWindow : renderableWindows) {
        if (renderableWindow.window == window) {
            renderableWindow.rootX = window->getRootX();
            renderableWindow.rootY = window->getRootY();
            break;
        }
    }
}

bool EGLRenderer::init() {
    if (display == EGL_NO_DISPLAY) {
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY) {
            printf("Failed to get default display");
            return false;
        }

        EGLint major = 0, minor = 0;
        if (eglInitialize(display, &major, &minor) != EGL_TRUE) {
            printf("Failed to initialize egl");
            display = EGL_NO_DISPLAY;
            return false;
        }
        printf("Initialized egl major %d minor %d", major, minor);
    }

    const EGLint attribList[] = {
        EGL_RED_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 0,
        EGL_STENCIL_SIZE, 0,
        EGL_NONE
    };

    EGLint numConfigs = 0;
    if (eglChooseConfig(display, attribList, &config, 1, &numConfigs) != EGL_TRUE ||
        numConfigs <= 0 || config == nullptr) {
        printf("Failed to find suitable egl config");
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
        config = nullptr;
        return false;
    }

    const EGLint contextAttributes[] = {
        EGL_CONTEXT_CLIENT_VERSION, 2,
        EGL_NONE
    };

    if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE) {
        printf("Failed to bind OpenGL ES API");
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
        config = nullptr;
        return false;
    }

    context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
    if (context == EGL_NO_CONTEXT) {
        printf("Failed to create egl context");
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
        config = nullptr;
        return false;
    }

    if (eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context) != EGL_TRUE) {
        printf("Failed to make EGL context current");
        eglDestroyContext(display, context);
        context = EGL_NO_CONTEXT;
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
        config = nullptr;
        return false;
    }

    auto *newShader = new DrawableShader();
    if (!newShader->isValid()) {
        printf("Failed to initialize drawable shader");
        delete newShader;
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display, context);
        context = EGL_NO_CONTEXT;
        eglTerminate(display);
        display = EGL_NO_DISPLAY;
        config = nullptr;
        return false;
    }
    drawableShader = newShader;
    textureSamplerInitialized = false;
    cachedViewWidth = cachedViewHeight = -1;
    cachedCursorMode = cachedSwapColors = -1;
    return true;
}

bool EGLRenderer::createEGLSurface(ANativeWindow *window) {
    if (!window || display == EGL_NO_DISPLAY || context == EGL_NO_CONTEXT || config == nullptr)
        return false;

    surface = eglCreateWindowSurface(display, config, window, nullptr);
    if (surface == EGL_NO_SURFACE) {
        printf("Failed to create window surface");
        return false;
    }

    if (eglMakeCurrent(display, surface, surface, context) != EGL_TRUE) {
        printf("Failed to make context current");
        eglDestroySurface(display, surface);
        surface = EGL_NO_SURFACE;
        return false;
    }

    glFrontFace(GL_CCW);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(false);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    return true;
}



void EGLRenderer::renderDrawable(GLTexture *texture, int length, float xform[], bool isFromWindow, bool swapColors, bool textureAlreadyBound) {
    // The renderer owns this EGL context and keeps texture unit 0 active.
    // Uploads leave their texture bound for the immediately following draw.
    if (!textureAlreadyBound) glBindTexture(GL_TEXTURE_2D, texture->id);
    glUniform1fv(drawableShader->getXformLocation(), length, xform);
    const int cursorMode = isFromWindow ? 0 : 1;
    if (cachedCursorMode != cursorMode) {
        glUniform1i(drawableShader->getCursorLocation(), cursorMode);
        cachedCursorMode = cursorMode;
    }
    const int swapMode = swapColors ? 1 : 0;
    if (cachedSwapColors != swapMode) {
        glUniform1i(drawableShader->getSwapColorsLocation(), swapMode);
        cachedSwapColors = swapMode;
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

std::unique_ptr<GLTexture> EGLRenderer::allocateTextureDirect(AHardwareBuffer* hardwareBuffer) {
    if (!hardwareBuffer || display == EGL_NO_DISPLAY) return nullptr;

    auto texture = std::make_unique<GLTexture>();
    const EGLint attribList[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    EGLClientBuffer clientBuffer = eglGetNativeClientBufferANDROID(hardwareBuffer);
    if (!clientBuffer) return nullptr;

    texture->eglImage = eglCreateImageKHR(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, clientBuffer, attribList);
    if (texture->eglImage == EGL_NO_IMAGE_KHR) return nullptr;

    glGenTextures(1, reinterpret_cast<GLuint *>(&texture->id));
    if (!texture->id) {
        eglDestroyImageKHR(display, texture->eglImage);
        texture->eglImage = EGL_NO_IMAGE_KHR;
        return nullptr;
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture->id);
    if (glGetError() != GL_NO_ERROR) {
        glDeleteTextures(1, reinterpret_cast<GLuint *>(&texture->id));
        texture->id = 0;
        eglDestroyImageKHR(display, texture->eglImage);
        texture->eglImage = EGL_NO_IMAGE_KHR;
        return nullptr;
    }

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, textureFilter == TextureFilter::Nearest ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, textureFilter == TextureFilter::Nearest ? GL_NEAREST : GL_LINEAR);

    glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, texture->eglImage);
    if (glGetError() != GL_NO_ERROR) {
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, reinterpret_cast<GLuint *>(&texture->id));
        texture->id = 0;
        eglDestroyImageKHR(display, texture->eglImage);
        texture->eglImage = EGL_NO_IMAGE_KHR;
        return nullptr;
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

std::unique_ptr<GLTexture> EGLRenderer::allocateTexture(int width, int height) {
    std::unique_ptr<GLTexture> texture = std::make_unique<GLTexture>();
    
    glGenTextures(1, (GLuint *)&texture->id);
    
    glActiveTexture(GL_TEXTURE0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, texture->id);

    glTexImage2D(GL_TEXTURE_2D, 0, GL_BGRA_EXT, width, height, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, textureFilter == TextureFilter::Nearest ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, textureFilter == TextureFilter::Nearest ? GL_NEAREST : GL_LINEAR);

    glBindTexture(GL_TEXTURE_2D, 0);
    
    return texture;
}

void EGLRenderer::reallocateTexture(GLTexture *texture, int width, int height) {
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture->id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_BGRA_EXT, width, height, 0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
}

bool EGLRenderer::reallocateTextureDirect(GLTexture *texture, AHardwareBuffer* hardwareBuffer) {
    if (!texture || !hardwareBuffer || display == EGL_NO_DISPLAY) {
        destroyTexture(texture);
        return false;
    }

    const EGLint attribList[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
    EGLClientBuffer clientBuffer = eglGetNativeClientBufferANDROID(hardwareBuffer);
    if (!clientBuffer) {
        destroyTexture(texture);
        return false;
    }

    if (texture->eglImage != EGL_NO_IMAGE_KHR) {
        eglDestroyImageKHR(display, texture->eglImage);
        texture->eglImage = EGL_NO_IMAGE_KHR;
    }

    texture->eglImage = eglCreateImageKHR(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, clientBuffer, attribList);
    if (texture->eglImage == EGL_NO_IMAGE_KHR) {
        destroyTexture(texture);
        return false;
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture->id);
    glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, texture->eglImage);
    if (glGetError() != GL_NO_ERROR) {
        glBindTexture(GL_TEXTURE_2D, 0);
        destroyTexture(texture);
        return false;
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    texture->sizeChanged = false;
    return true;
}

void EGLRenderer::destroyTexture(GLTexture* texture) {
    if (!texture) return;

    if (texture->id) {
        glDeleteTextures(1, reinterpret_cast<GLuint *>(&texture->id));
        texture->id = 0;
    }
    if (display != EGL_NO_DISPLAY && texture->eglImage != EGL_NO_IMAGE_KHR) {
        eglDestroyImageKHR(display, texture->eglImage);
        texture->eglImage = EGL_NO_IMAGE_KHR;
    }
}

void EGLRenderer::updateTextureDrawable(GLTexture *texture, int width, int height, void *data) {
    glBindTexture(GL_TEXTURE_2D, texture->id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_BGRA_EXT, GL_UNSIGNED_BYTE, data);
}

void EGLRenderer::destroyEGLSurface() {
    eglDestroySurface(display, surface);
    surface = EGL_NO_SURFACE;
}

void EGLRenderer::destroyEGLContext() {
    eglDestroyContext(display, context);
    context = EGL_NO_CONTEXT;
}

void EGLRenderer::setTextureFilter(int textureFilter) {
    this->textureFilter = static_cast<TextureFilter>(textureFilter);
}
