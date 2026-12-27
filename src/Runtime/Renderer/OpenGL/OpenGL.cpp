#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <thread>
#include <spdlog/spdlog.h>

#ifndef TILKY_STANDALONE
#include "imgui.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_sdl3.h"
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#endif

#include "Headers/Engine/Profiler/Profiler.hpp"
#include "tracy/Tracy.hpp"

void OpenGL::BeginFrame() {
    glEnable(GL_DEPTH_TEST);

    glDepthFunc(GL_GREATER);
    glDepthMask(GL_TRUE);

    glDisable(GL_CULL_FACE);

    glClearColor(1.0f, 1.0f, 1.0f, 1.0f);

    glClearDepth(0.0);
    glClearStencil(0);
    glStencilMask(0xFF);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
}

void OpenGL::EndFrame() {
    // NVIDIA's driver stalls for about 200 ms, once, when the program starts a
    // thread after drawing has begun. Have that while the program is still
    // starting, not when a model or a song first loads.
    if (framesUntilThreadStall > 0 && --framesUntilThreadStall == 0) std::thread([] {}).join();

    if (window == nullptr) {
        spdlog::error("OpenGL::EndFrame called with null window");
        return;
    }

    // With vsync, or a GPU still busy, the CPU waits here.
    ZoneScopedN("Swap Buffers");
    ProfileZone("waiting");
    SDL_GL_SwapWindow(window);
}

bool OpenGL::UpdateScreenSize() {
    if (activePanelTarget != nullptr) {
        screenWidth = activePanelTarget->width;
        screenHeight = activePanelTarget->height;
        return true;
    }

    if (!SDL_GetWindowSizeInPixels(window, &screenWidth, &screenHeight)) {
        spdlog::error("SDL_GetWindowSizeInPixels failed: {}", SDL_GetError());
        return false;
    }

    return true;
}

void OpenGL::BeginPanelTarget(const PanelTarget panel, int width, int height) {
    const int index = static_cast<int>(panel);
    if (index < 0 || index >= static_cast<int>(PanelTarget::Count)) return;

    if (width <= 0 || height <= 0) {
        if (!SDL_GetWindowSizeInPixels(window, &width, &height) || width <= 0 || height <= 0) return;
    }

    PanelTargetBuffers& target = panelTargets[index];

    if (target.framebuffer == 0 || width != target.width || height != target.height) {
        DestroyPanelTarget(target);

        glGenTextures(1, &target.colorTexture);
        glBindTexture(GL_TEXTURE_2D, target.colorTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        // Shown at its own size, pixel for pixel.
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        // Depth 24 + stencil 8, like the window: gateways need the stencil.
        glGenRenderbuffers(1, &target.depthStencil);
        glBindRenderbuffer(GL_RENDERBUFFER, target.depthStencil);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);

        glGenFramebuffers(1, &target.framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.colorTexture, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, target.depthStencil);

        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            spdlog::error("An editor panel's framebuffer is incomplete; drawing to the window instead");
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            DestroyPanelTarget(target);
            activePanelTarget = nullptr;
            return;
        }

        target.width = width;
        target.height = height;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
    activePanelTarget = &target;
    screenWidth = target.width;
    screenHeight = target.height;
    glViewport(0, 0, screenWidth, screenHeight);
}

void OpenGL::EndPanelTarget() {
    activePanelTarget = nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Scissor and stencil may still be on from gateways or the 2D canvas.
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);

    if (!UpdateScreenSize()) return;
    glViewport(0, 0, screenWidth, screenHeight);
}

IRenderer::PanelImage OpenGL::GetPanelImage(const PanelTarget panel) const {
    const int index = static_cast<int>(panel);
    if (index < 0 || index >= static_cast<int>(PanelTarget::Count)) return {};

    // GL keeps the bottom row first, so the image is flipped.
    return {static_cast<ImTextureID>(panelTargets[index].colorTexture), ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f)};
}

void OpenGL::ClearWindow(const Vector4 color, const int width, const int height) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glClearColor(color.x, color.y, color.z, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

#ifndef TILKY_STANDALONE
bool OpenGL::InitImGuiBackend() {
    if (!ImGui_ImplSDL3_InitForOpenGL(window, glContext)) return false;
    return ImGui_ImplOpenGL3_Init("#version 430");
}

void OpenGL::ShutdownImGuiBackend() {
    // The backend frees its GL objects, so this context must be current.
    if (window != nullptr && glContext != nullptr && SDL_GL_GetCurrentContext() != glContext)
        SDL_GL_MakeCurrent(window, glContext);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
}

void OpenGL::ImGuiBackendNewFrame() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
}

void OpenGL::RenderImGuiDrawData(ImDrawData* drawData, const int width, const int height) {
    glViewport(0, 0, width, height);
    ImGui_ImplOpenGL3_RenderDrawData(drawData);
}

void OpenGL::RenderImGuiPlatformWindows() {
    // Each pulled-out panel has a GL context of its own (sharing textures
    // with this one); then this window's context is current again.
    SDL_Window* currentWindow = SDL_GL_GetCurrentWindow();
    SDL_GLContext currentContext = SDL_GL_GetCurrentContext();
    ImGui::UpdatePlatformWindows();
    ImGui::RenderPlatformWindowsDefault();
    SDL_GL_MakeCurrent(currentWindow, currentContext);
}
#else
// The game draws no ImGui; these only fill IRenderer's vtable.
bool OpenGL::InitImGuiBackend() { return false; }
void OpenGL::ShutdownImGuiBackend() {}
void OpenGL::ImGuiBackendNewFrame() {}
void OpenGL::RenderImGuiDrawData(ImDrawData*, int, int) {}
void OpenGL::RenderImGuiPlatformWindows() {}
#endif

void OpenGL::DestroyPanelTarget(PanelTargetBuffers& target) {
    if (target.framebuffer != 0) glDeleteFramebuffers(1, &target.framebuffer);
    if (target.colorTexture != 0) glDeleteTextures(1, &target.colorTexture);
    if (target.depthStencil != 0) glDeleteRenderbuffers(1, &target.depthStencil);

    target = {};
}

void OpenGL::DestroyPanelTargets() {
    for (PanelTargetBuffers& target : panelTargets) DestroyPanelTarget(target);
    activePanelTarget = nullptr;
}

void OpenGL::MakeCurrent() {
    if (window != nullptr && glContext != nullptr && SDL_GL_GetCurrentContext() != glContext)
        SDL_GL_MakeCurrent(window, glContext);

#ifndef TILKY_STANDALONE
    if (imguiContext != nullptr) ImGui::SetCurrentContext(imguiContext);
#endif
}

void OpenGL::SetVSync(const int mode) {
    if (SDL_GL_SetSwapInterval(mode)) return;

    spdlog::warn("SDL_GL_SetSwapInterval({}) failed: {}", mode, SDL_GetError());

    // Not every driver has adaptive VSync; plain VSync is the closest.
    if (mode == -1 && !SDL_GL_SetSwapInterval(1))
        spdlog::warn("SDL_GL_SetSwapInterval(1) failed too: {}", SDL_GetError());
}

void OpenGL::SetWindowVisible(const bool visible) {
    if (window == nullptr) return;

    if (!visible) {
        SDL_SetWindowRelativeMouseMode(window, false);
        SDL_HideWindow(window);
        return;
    }

    MakeCurrent();

#ifndef TILKY_STANDALONE
    // The editor's design may have changed since the last session.
    if (imguiContext != nullptr) EditorStyle::Apply(EditorStyle::ActiveDesign());
#endif

    SDL_ShowWindow(window);

    if (!windowShownOnce) {
        // Later sessions reopen at whatever size and position it was left.
        SDL_MaximizeWindow(window);
        windowShownOnce = true;
    }

    SDL_RaiseWindow(window);
}

void OpenGL::OnResize(const int width, const int height) {
    if (width <= 0 || height <= 0) return;

    screenWidth = width;
    screenHeight = height;

    glViewport(0, 0, screenWidth, screenHeight);
}

void OpenGL::SetDrawMode(DrawMode mode) {
    wireframe = mode == DrawMode::WIREFRAME;
    if (mode == DrawMode::WIREFRAME) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    else if (mode == DrawMode::SOLID) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
}