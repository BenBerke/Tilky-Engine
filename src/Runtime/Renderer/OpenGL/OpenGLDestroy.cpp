#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <SDL3/SDL_init.h>

#ifndef TILKY_STANDALONE
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_opengl3.h"
#endif

void OpenGL::Shutdown() {
    // Textures must be deleted while the OpenGL context still exists, and is current.
    MakeCurrent();

    DestroyAllTextures();
    DestroyAllModelAssets();
    DestroyEditorCamera();

    DestroyFonts();
    DestroyEditor2D();
    DestroyPanelTargets();
    DestroyWallSeenPass();
    DestroyWallBuild();
    DestroyShadowAtlas();
    ForgetShadows();
    DestroyPostShaders();

    if (sectorSSBO != 0) {
        glDeleteBuffers(1, &sectorSSBO);
        sectorSSBO = 0;
    }

    if (spriteSSBO != 0) {
        glDeleteBuffers(1, &spriteSSBO);
        spriteSSBO = 0;
    }

    if (flatSSBO != 0) {
        glDeleteBuffers(1, &flatSSBO);
        flatSSBO = 0;
    }

    if (wallSSBO != 0) {
        glDeleteBuffers(1, &wallSSBO);
        wallSSBO = 0;
    }

    if (colliderSSBO != 0) {
        glDeleteBuffers(1, &colliderSSBO);
        colliderSSBO = 0;
    }

    if (entityMarkerSSBO != 0) {
        glDeleteBuffers(1, &entityMarkerSSBO);
        entityMarkerSSBO = 0;
    }

    if (editorGizmoSSBO != 0) {
        glDeleteBuffers(1, &editorGizmoSSBO);
        editorGizmoSSBO = 0;
    }

    for (GLuint* buffer : {&lightSSBO, &lightListSSBO}) {
        if (*buffer != 0) glDeleteBuffers(1, buffer);
        *buffer = 0;
    }
    uploadedLights.clear();
    uploadedLightLists.clear();

    if (sectorFloorSSBO != 0) {
        glDeleteBuffers(1, &sectorFloorSSBO);
        sectorFloorSSBO = 0;
    }

    if (uiEBO != 0) {
        glDeleteBuffers(1, &uiEBO);
        uiEBO = 0;
    }

    if (uiVBO != 0) {
        glDeleteBuffers(1, &uiVBO);
        uiVBO = 0;
    }

    if (uiVAO != 0) {
        glDeleteVertexArrays(1, &uiVAO);
        uiVAO = 0;
    }

    if (textVBO != 0) {
        glDeleteBuffers(1, &textVBO);
        textVBO = 0;
    }

    if (textVAO != 0) {
        glDeleteVertexArrays(1, &textVAO);
        textVAO = 0;
    }

    if (VAO != 0) {
        glDeleteVertexArrays(1, &VAO);
        VAO = 0;
    }

    projectionShader = nullptr;
    sceneUniformsProgram = 0;
    baseProjectionShader.reset();
    backgroundShader.reset();
    textShader.reset();
    uiShader.reset();

    gpuSectors.clear();
    flatTriangles.clear();
    gpuSprites.clear();

    flatTriangleCount = 0;
    flatLayoutSignature = 0;
    spriteCount = 0;

#ifndef TILKY_STANDALONE
    if (imguiContext != nullptr) {
        ImGui::SetCurrentContext(imguiContext);
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext(imguiContext);
        imguiContext = nullptr;
    }
#endif

    if (glContext != nullptr) {
        SDL_GL_DestroyContext(glContext);
        glContext = nullptr;
    }

    if (window != nullptr) {
        SDL_DestroyWindow(window);
        window = nullptr;
    }

    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}