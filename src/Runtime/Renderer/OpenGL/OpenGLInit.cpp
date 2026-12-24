#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <filesystem>

#include <SDL3/SDL_init.h>
#include <SDL3_image/SDL_image.h>

#include <spdlog/spdlog.h>

#ifndef TILKY_STANDALONE
#include "Headers/Editor/Widgets/EditorStyle.hpp"
#endif
#include "Headers/Engine/FolderWatcher.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Renderer/WindowIcon.hpp"
#include "Headers/Math/Matrix/Matrix4.hpp"
#include "Headers/Objects/Wall.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Components.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <set>
#include <unordered_map>
#include <unordered_set>

#ifndef TILKY_STANDALONE
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_opengl3.h"
#endif
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Map/TextureTiling.hpp"

namespace fs = std::filesystem;

namespace OpenGLRendererInternal {
    namespace {
        GLint WrapToGl(const CustomRendererSettings::WrapMode wrap) {
            using Wrap = CustomRendererSettings::WrapMode;
            switch (wrap) {
                case Wrap::MIRROR_REPEAT: return GL_MIRRORED_REPEAT;
                case Wrap::CLAMP_TO_EDGE: return GL_CLAMP_TO_EDGE;
                case Wrap::CLAMP_TO_BORDER: return GL_CLAMP_TO_BORDER;
                case Wrap::MIRROR_CLAMP_TO_EDGE: return GL_MIRROR_CLAMP_TO_EDGE;
                case Wrap::REPEAT:
                default: return GL_REPEAT;
            }
        }

        // The driver's anisotropy limit: 1 where it has none (core in 4.6,
        // an extension before).
        float MaxAnisotropy() {
            static float maxAnisotropy = -1.0f;
            if (maxAnisotropy < 0.0f) {
                maxAnisotropy = 1.0f;
                if (GLAD_GL_VERSION_4_6 || SDL_GL_ExtensionSupported("GL_ARB_texture_filter_anisotropic") ||
                    SDL_GL_ExtensionSupported("GL_EXT_texture_filter_anisotropic")) {
                    GLfloat value = 1.0f;
                    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY, &value);
                    if (glGetError() == GL_NO_ERROR && value > 1.0f) maxAnisotropy = value;
                }
            }
            return maxAnisotropy;
        }
    }

    void ApplyAtlasSampling(const TextureSampling& sampling) {
        // One level: the shaders pick each texture's mip themselves
        // (textureLod 0 for magnified, 1 for minified, so the two filters
        // still apply), taking the bias and LOD range from uAtlasMip.
        constexpr GLenum target = GL_TEXTURE_2D_ARRAY;
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, sampling.minLinear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, sampling.magLinear ? GL_LINEAR : GL_NEAREST);
        glTexParameterf(target, GL_TEXTURE_LOD_BIAS, 0.0f);
        glTexParameterf(target, GL_TEXTURE_MIN_LOD, -1000.0f);
        glTexParameterf(target, GL_TEXTURE_MAX_LOD, 1000.0f);
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 0);
        if (MaxAnisotropy() > 1.0f) glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY, 1.0f);
    }

    void ApplyTextureSampling(const TextureSampling& sampling, const GLenum target, const bool wraps) {
        using Mip = CustomRendererSettings::MipmapMode;

        // Mips are made from the base level, so from the full image (level
        // 0) whatever base level the setting picks. Left at a base level
        // above 0 from the last time, a texture redone in place (the atlas
        // gaining a texture on demand) made its mips from that stale
        // level: textures added since showed transparent.
        if (sampling.mipmaps) {
            glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
            glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 1000);
            glGenerateMipmap(target);
        }

        GLint minFilter = sampling.minLinear ? GL_LINEAR : GL_NEAREST;
        if (sampling.mipmapMode == Mip::NEAREST)
            minFilter = sampling.minLinear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
        else if (sampling.mipmapMode == Mip::LINEAR)
            minFilter = sampling.minLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR;

        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, minFilter);
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, sampling.magLinear ? GL_LINEAR : GL_NEAREST);

        glTexParameterf(target, GL_TEXTURE_LOD_BIAS, sampling.lodBias);
        glTexParameterf(target, GL_TEXTURE_MIN_LOD, sampling.minLod);
        glTexParameterf(target, GL_TEXTURE_MAX_LOD, sampling.maxLod);
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, sampling.baseLevel);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, sampling.maxLevel);

        const float maxAnisotropy = MaxAnisotropy();
        if (maxAnisotropy > 1.0f)
            glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY, std::clamp(sampling.anisotropy, 1.0f, maxAnisotropy));

        if (wraps) {
            glTexParameteri(target, GL_TEXTURE_WRAP_S, WrapToGl(sampling.wrapU));
            glTexParameteri(target, GL_TEXTURE_WRAP_T, WrapToGl(sampling.wrapV));
            glTexParameterfv(target, GL_TEXTURE_BORDER_COLOR, sampling.borderColor.data());
        }
    }
}

bool OpenGL::InitializeOpenGL() {
    using namespace OpenGLRendererInternal;

    if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4)) {
        spdlog::critical(
            "SDL_GL_SetAttribute failed while setting OpenGL major version: {}",
            SDL_GetError()
        );
        return false;
    }

    if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 5)) {
        spdlog::critical(
            "SDL_GL_SetAttribute failed while setting OpenGL minor version: {}",
            SDL_GetError()
        );
        return false;
    }

    if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE)) {
        spdlog::critical(
            "SDL_GL_SetAttribute failed while setting OpenGL core profile: {}",
            SDL_GetError()
        );
        return false;
    }

    if (!SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1)) {
        spdlog::critical(
            "SDL_GL_SetAttribute failed while enabling double buffering: {}",
            SDL_GetError()
        );
        return false;
    }

    // Windows (WGL) takes the closest pixel format to 64, so it gets the
    // deepest buffer the driver has. GLX/EGL on Linux treat the size as a
    // minimum, and no driver offers 64 bits, so ask for 24 there.
#ifdef _WIN32
    constexpr int depthBits = 64;
#else
    constexpr int depthBits = 24;
#endif
    if (!SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, depthBits)) {
        spdlog::critical(
            "SDL_GL_SetAttribute failed while setting depth buffer size: {}",
            SDL_GetError()
        );
        return false;
    }

    glContext = SDL_GL_CreateContext(window);

    if (glContext == nullptr) {
        spdlog::critical(
            "SDL_GL_CreateContext failed: {}",
            SDL_GetError()
        );

        SDL_DestroyWindow(window);
        window = nullptr;

        return false;
    }

    // Back to what the window has (its pixel format was picked when it was
    // created, see InitSDL): the attributes stay set for every window made
    // later, and no pixel format has a 64-bit depth buffer - the editor's
    // panels pulled out into windows of their own couldn't be created.
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress))) {
        spdlog::critical("Failed to initialize GLAD");
        return false;
    }
    if (!GLAD_GL_VERSION_4_5) {
        spdlog::critical("Reverse-Z with glClipControl requires OpenGL 4.5");
        return false;
    }

    {
        GLint stencilBits = 0;
        glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_STENCIL, GL_FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE, &stencilBits);
        hasStencil = stencilBits > 0;

        if (!hasStencil) spdlog::warn("The window has no stencil buffer: gateways will show black");
    }

    glViewport(0, 0, screenWidth, screenHeight);

    // Default fallback incase something happens to user defined settings
    SetVSync(-1);

    glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
    glClearDepth(0.0);
    glDepthRange(0.0, 1.0);

    spdlog::info("OpenGL initialized successfully");

    return true;
}

bool OpenGL::InitSDL(const std::string& windowName, const bool startHidden) {
    using namespace OpenGLRendererInternal;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        spdlog::critical(
            "SDL_Init failed while initializing video subsystem: {}",
            SDL_GetError()
        );
        return false;
    }

    // The window's pixel format is picked when it is created, so these go
    // first. Depth 24 is what the window always got; the stencil is where
    // gateways mark the screen their views draw to.
    if (!SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24) || !SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8)) {
        spdlog::critical(
            "SDL_GL_SetAttribute failed while setting the depth/stencil buffer size: {}",
            SDL_GetError()
        );
        return false;
    }

    // A hidden window is maximized the first time SetWindowVisible shows it.
    window = SDL_CreateWindow(
        windowName.c_str(),
        screenWidth,
        screenHeight,
        startHidden ? SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN : WINDOW_FLAGS
    );

    if (window == nullptr) {
        spdlog::critical(
            "SDL_CreateWindow failed: {}",
            SDL_GetError()
        );
        return false;
    }

    // The project's .svg (Project Settings > Game Window) or the fox.
    WindowIcon::Apply(window);

    if (!InitializeOpenGL()) {
        spdlog::critical("OpenGL initialization failed");
        return false;
    }

    spdlog::info("Renderer SDL initialization completed");

    return true;
}

// Only for Play in the engine (the runtime editor draws in the editor's own
// context); the standalone game has no ImGui.
#ifndef TILKY_STANDALONE
bool OpenGL::InitImGui() {
    IMGUI_CHECKVERSION();
    // In the engine the editor's context already exists, and CreateContext
    // only makes the new one current when none is.
    imguiContext = ImGui::CreateContext();
    ImGui::SetCurrentContext(imguiContext);

    ImGuiIO& io = ImGui::GetIO();
    // No layout file: Play's overlays have no layout worth keeping, and
    // writing the editor's imgui.ini would let this context overwrite its
    // window positions and dock ids. (imgui_runtime.ini, which the runtime
    // editor's own context used to keep, is no longer read.)
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Every number field is a drag field; a click without dragging still types a value.
    io.ConfigDragClickToInputText = true;

    // The same text font the editor loads (Editor.cpp), so Play's overlays
    // look the same. Each context has its own font atlas, so it's loaded
    // again here rather than shared. A missing file just falls back.
    std::error_code ec;

    if (const std::filesystem::path textFont = ProjectManager::FindAssetPath("EngineAssets/Fonts/Notosans.ttf");
        std::filesystem::exists(textFont, ec)) {
        if (ImFont* uiFont = io.Fonts->AddFontFromFileTTF(textFont.string().c_str(), 18.0f)) io.FontDefault = uiFont;
    }

    // Whatever design the editor had, so Play's overlays match it.
    EditorStyle::Apply(EditorStyle::ActiveDesign());

    ImGui_ImplSDL3_InitForOpenGL(window, glContext);
    ImGui_ImplOpenGL3_Init("#version 430");

    spdlog::info("Renderer ImGui initialized");

    return true;
}
#endif

bool OpenGL::InitProjection() {
    using namespace OpenGLRendererInternal;

    baseProjectionShader = std::make_unique<Shader>("Rendering/Rendering.vs.glsl", "Rendering/Rendering.fs.glsl");
    projectionShader = baseProjectionShader.get();

    if (projectionShader->ID == 0) {
        spdlog::critical("Projection shader creation failed (Rendering/Rendering.vs.glsl, Rendering/Rendering.fs.glsl)");
        return false;
    }

    backgroundShader = std::make_unique<Shader>("Background/Background.vs.glsl", "Background/Background.fs.glsl");

    if (backgroundShader->ID == 0) {
        spdlog::critical("Background shader creation failed (Background/Background.vs.glsl, Background/Background.fs.glsl)");
        return false;
    }

    backgroundShader->use();

    glUniform1i(glGetUniformLocation(backgroundShader->ID, "backgroundTexture"), 0);

    glGenVertexArrays(1, &VAO);
    glBindVertexArray(VAO);
    glBindVertexArray(0);

    spdlog::info("Projection and background shaders initialized");

    return true;
}

bool OpenGL::InitUI() {
    constexpr float vertices[] = {
        // x, y,      u, v
         0.5f,  0.5f, 1.0f, 0.0f,
         0.5f, -0.5f, 1.0f, 1.0f,
        -0.5f, -0.5f, 0.0f, 1.0f,
        -0.5f,  0.5f, 0.0f, 0.0f
    };

    const unsigned int indices[] = {
        0, 1, 3,
        1, 2, 3
    };

    uiShader = std::make_unique<Shader>("UI/UI.vs.glsl", "UI/UI.fs.glsl");

    if (uiShader->ID == 0) {
        spdlog::critical("UI shader creation failed (UI/UI.vs.glsl, UI/UI.fs.glsl)");
        return false;
    }

    glGenVertexArrays(1, &uiVAO);
    glGenBuffers(1, &uiVBO);
    glGenBuffers(1, &uiEBO);

    glBindVertexArray(uiVAO);

    glBindBuffer(GL_ARRAY_BUFFER, uiVBO);
    glBufferData(
        GL_ARRAY_BUFFER,
        sizeof(vertices),
        vertices,
        GL_STATIC_DRAW
    );

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, uiEBO);
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        sizeof(indices),
        indices,
        GL_STATIC_DRAW
    );

    glVertexAttribPointer(
        0,
        2,
        GL_FLOAT,
        GL_FALSE,
        4 * sizeof(float),
        reinterpret_cast<void*>(0)
    );
    glEnableVertexAttribArray(0);

    glVertexAttribPointer(
        1,
        2,
        GL_FLOAT,
        GL_FALSE,
        4 * sizeof(float),
        reinterpret_cast<void*>(2 * sizeof(float))
    );
    glEnableVertexAttribArray(1);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    spdlog::info("Renderer UI buffers and shader initialized");

    return true;
}

bool OpenGL::InitText() {
    using namespace OpenGLRendererInternal;

    textShader = std::make_unique<Shader>("Glyph/glyph.vs.glsl", "Glyph/glyph.fs.glsl");

    if (textShader->ID == 0) {
        spdlog::critical("Text shader creation failed (Glyph/glyph.vs.glsl, Glyph/glyph.fs.glsl)");
        return false;
    }

    textShader->use();

    const Matrix4 projection = Matrix4::Orthographic(
        0.0f, static_cast<float>(screenWidth),
        static_cast<float>(screenHeight), 0.0f,
        -1.0f, 1.0f
    );

    glUniformMatrix4fv(
        glGetUniformLocation(textShader->ID, "projection"),
        1,
        GL_TRUE,
        &projection.m[0][0]
    );

    glUniform1i(glGetUniformLocation(textShader->ID, "text"),0);

    if (!InitializeFont()) {
        spdlog::critical("Failed to initialize renderer font system");
        return false;
    }

    spdlog::info("Renderer text system initialized");

    return true;
}

bool OpenGL::Initialize(const std::string windowName, const bool startHidden) {
    if (!InitSDL(windowName, startHidden)) {
        spdlog::critical("Renderer initialization stopped at InitSDL");
        return false;
    }

    RefreshTexturesFromLevel();

#ifndef TILKY_STANDALONE
    if (!InitImGui()) {
        spdlog::critical("Renderer initialization stopped at InitImGui");
        return false;
    }
#endif

    if (!InitProjection()) {
        spdlog::critical("Renderer initialization stopped at InitProjection");
        return false;
    }

    if (!InitUI()) {
        spdlog::critical("Renderer initialization stopped at InitUI");
        return false;
    }

    if (!InitText()) {
        spdlog::critical("Renderer initialization stopped at InitText");
        return false;
    }

    if (!startHidden) SDL_SetWindowRelativeMouseMode(window, true);

    spdlog::info("OpenGL renderer initialized successfully");

    return true;
}