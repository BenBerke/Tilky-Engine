// The shadow atlas of Lights with castShadows (see RendererCoreShadows.cpp).

#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <spdlog/spdlog.h>

bool OpenGL::CreateShadowAtlas(const int width, const int height) {
    DestroyShadowAtlas();

    glGenTextures(1, &shadowAtlas);
    glActiveTexture(GL_TEXTURE0 + SHADOW_ATLAS_UNIT);
    glBindTexture(GL_TEXTURE_2D, shadowAtlas);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT32F, width, height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glActiveTexture(GL_TEXTURE0);

    glGenFramebuffers(1, &shadowFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowAtlas, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);

    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (complete) {
        const GLfloat nothing = 0.0f;
        glDepthMask(GL_TRUE);
        glClearBufferfv(GL_DEPTH, 0, &nothing);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, SceneFramebuffer());

    if (!complete) {
        spdlog::error("The shadow atlas's framebuffer ({}x{}) is incomplete; Lights cast no shadows", width, height);
        DestroyShadowAtlas();
    }
    return complete;
}

void OpenGL::DestroyShadowAtlas() {
    if (shadowFramebuffer != 0) glDeleteFramebuffers(1, &shadowFramebuffer);
    if (shadowAtlas != 0) glDeleteTextures(1, &shadowAtlas);
    shadowFramebuffer = 0;
    shadowAtlas = 0;
}

GLuint OpenGL::SceneFramebuffer() const {
    if (!postFramePrograms.empty()) return postSceneFramebuffer;
    return activePanelTarget != nullptr ? activePanelTarget->framebuffer : 0;
}

void OpenGL::BeginShadows() {
    using namespace OpenGLRendererInternal;

    // Not readable while it's drawn into.
    glActiveTexture(GL_TEXTURE0 + SHADOW_ATLAS_UNIT);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer);
    if (wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    glUniform1i(projectionShader->Uniform("uShadowPass"), 1);
    glUniform1i(projectionShader->Uniform("uNoBackfaceCulling"), 0);

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, flatSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, sectorSSBO);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, sectorFloorSSBO);

    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GREATER);
}

void OpenGL::EndShadows() {
    EndAtlasSampling();
    glUniform1i(projectionShader->Uniform("uShadowPass"), 0);
    if (wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

    glBindFramebuffer(GL_FRAMEBUFFER, SceneFramebuffer());
    glViewport(0, 0, screenWidth, screenHeight);
}

void OpenGL::DrawShadowViews(const std::vector<ShadowView>& views, const Vector3& eye) {
    using namespace OpenGLRendererInternal;

    const GLint atlasMip = projectionShader->Uniform("uAtlasMip");

    BuildGpuModels();
    glBindVertexArray(VAO); // loading a model leaves none
    if (spriteCount > 0) UploadSSBO(spriteSSBO, 2, gpuSprites.data(), gpuSprites.size() * sizeof(GpuSprite));
    SetWallCulling(cullWallsUniform);

    glUniform3f(cameraWorldPosUniform, eye.x, eye.y, eye.z);

    for (const ShadowView& view : views) {
        glViewport(view.x, view.y, view.size, view.size);
        glEnable(GL_SCISSOR_TEST);
        glScissor(view.x, view.y, view.size, view.size);
        const GLfloat nothing = 0.0f;
        glClearBufferfv(GL_DEPTH, 0, &nothing);
        glDisable(GL_SCISSOR_TEST);

        glUniformMatrix4fv(viewUniform, 1, GL_TRUE, view.view.Data());
        glUniformMatrix4fv(projectionUniform, 1, GL_TRUE, view.projection.Data());

        glUniform1i(renderModeUniform, RENDER_FLAT);
        UseAtlasSampling(TextureUse::Flats, atlasMip);
        DrawFlats();

        glUniform1i(renderModeUniform, RENDER_WALL);
        UseAtlasSampling(TextureUse::Walls, atlasMip);
        DrawWallPieces();

        DrawGpuModels();

        if (spriteCount > 0) {
            glUniform1i(renderModeUniform, RENDER_SPRITE);
            UseAtlasSampling(TextureUse::Sprites, atlasMip);
            glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, spriteCount);
        }
    }
}
