#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"
#include <spdlog/spdlog.h>

void OpenGL::DrawScreenRectangle(const Vector2 position, const Vector2 size, const Vector4 color, const std::string& texture) {
    if (size.x <= 0.0f || size.y <= 0.0f || color.w <= 0.0f || uiShader == nullptr || uiVAO == 0) return;

    const GLboolean depthWasEnabled = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean cullWasEnabled = glIsEnabled(GL_CULL_FACE);
    const GLboolean blendWasEnabled = glIsEnabled(GL_BLEND);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    uiShader->use();
    DrawUIRectangle(UISystem::ImageDraw{position, size}, {color.x * 255.0f, color.y * 255.0f, color.z * 255.0f, color.w * 255.0f}, 0.0f, texture);

    if (!blendWasEnabled) glDisable(GL_BLEND);
    if (cullWasEnabled) glEnable(GL_CULL_FACE);
    if (depthWasEnabled) glEnable(GL_DEPTH_TEST);
}

void OpenGL::DrawUIRectangle(
    const UISystem::ImageDraw& image,
    const Vector4& color,
    const float rotation,
    const std::string& texture
) const {
    using namespace OpenGLRendererInternal;

    const Vector2& position = image.position;
    const Vector2& size = image.size;

    if (size.x <= 0.0f || size.y <= 0.0f) {
        spdlog::critical(
            "DrawUIRectangle failed: invalid size ({}, {}) for texture '{}'",
            size.x,
            size.y,
            texture
        );
        return;
    }

    // An empty texture is a solid rectangle of `color`.

    const auto SetUniform2f = [&](const char *name, const float x, const float y) {
        const GLint location = uiShader->Uniform(name);

        if (location == -1) {
            spdlog::critical("DrawUIRectangle failed: uniform '{}' was not found", name);
            return;
        }

        glUniform2f(location, x, y);
    };

    const auto SetUniform1i = [&](const char *name, const int value) {
        const GLint location = uiShader->Uniform(name);

        if (location == -1) {
            spdlog::critical("DrawUIRectangle failed: uniform '{}' was not found", name);
            return;
        }

        glUniform1i(location, value);
    };

    SetUniform2f("uScreenSize", static_cast<float>(screenWidth), static_cast<float>(screenHeight));

    SetUniform2f("uPosition", position.x, position.y);
    SetUniform2f("uSize", size.x, size.y);

    SetUniform2f("uUVScale", image.uvScale.x, image.uvScale.y);
    SetUniform2f("uUVOffset", image.uvOffset.x, image.uvOffset.y);
    SetUniform1i("uRepeat", image.repeat ? 1 : 0);
    SetUniform1i("uFillMode", static_cast<int>(image.fillMode));
    SetUniform1i("uFillOrigin", static_cast<int>(image.fillOrigin));
    SetUniform1i("uFillClockwise", image.fillClockwise ? 1 : 0);
    glUniform1f(uiShader->Uniform("uFillAmount"), image.fillAmount);

    const GLint colorLocation = uiShader->Uniform("uColor");

    if (colorLocation == -1) spdlog::critical("DrawUIRectangle failed: uniform 'uColor' was not found");
    else glUniform4f(colorLocation, color.x / 255.0f, color.y / 255.0f, color.z / 255.0f, color.w / 255.0f);

    const GLint rotationLocation = uiShader->Uniform("rotation");

    if (rotationLocation == -1) spdlog::critical("DrawUIRectangle failed: uniform 'rotation' was not found");
    else glUniform1f(rotationLocation, static_cast<GLfloat>(rotation * Constants::DegToRad));

    int textureIndex = -1;

    if (!texture.empty()) textureIndex = GetTextureRegionIndex(texture);

    const bool useTexture =textureIndex >= 0 && textureIndex < static_cast<int>(textureRegions.size());

    if (!texture.empty() && textureRegions.empty())
        spdlog::critical("DrawUIRectangle failed: textureRegions is empty while drawing '{}'", texture);


    if (!texture.empty() && textureIndex < 0)
        spdlog::critical("DrawUIRectangle failed: texture '{}' was not found in the atlas", texture);


    if (textureIndex >= static_cast<int>(textureRegions.size()) && textureIndex >= 0) {
        spdlog::critical(
            "DrawUIRectangle failed: texture '{}' resolved to invalid index {} "
            "with only {} atlas regions",
            texture,
            textureIndex,
            textureRegions.size()
        );
    }

    SetUniform1i("uUseTexture", useTexture ? 1 : 0);

    if (useTexture) {
        if (atlasTexture == 0) {
            spdlog::critical("DrawUIRectangle failed: invalid atlas texture {}", atlasTexture);
            return;
        }

        if (textureRegionSSBO == 0) {
            spdlog::critical("DrawUIRectangle failed: invalid texture-region SSBO {}",textureRegionSSBO);
            return;
        }

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, atlasTexture);

        SetUniform1i("uAtlas", 0);
        SetUniform1i("uTextureIndex", textureIndex);
        SetUniform1i("uTextureCount", static_cast<int>(textureRegions.size()));
        const Vector4 atlasMip = AtlasMipSettings(atlasSampling);
        glUniform4f(uiShader->Uniform("uAtlasMip"), atlasMip.x, atlasMip.y, atlasMip.z, atlasMip.w);

        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, textureRegionSSBO);
    }

    glBindVertexArray(uiVAO);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);

    // Blending is left as the caller set it: the UI pass enables it once for
    // every image, so each one keeps its texture's partial transparency.
}