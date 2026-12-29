// The project's post shaders on OpenGL (PostShaders.hpp): the world is drawn
// into an offscreen colour + depth target, each shader in the stack runs over
// it as a full-screen triangle, and the result goes onto the real target.

#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"

#include <cstring>

#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/GameTime.hpp"
#include "Headers/Runtime/Renderer/EmbeddedShaders.hpp"
#include "Headers/Runtime/RuntimeEditor/EditorFunctions.hpp"
#include "Headers/Engine/Profiler/Profiler.hpp"
#include "tracy/Tracy.hpp"

namespace {
    // Units no other pass uses (0 = atlas, 1 = model textures).
    constexpr GLuint POST_SCENE_UNIT = 4;
    constexpr GLuint POST_DEPTH_UNIT = 5;
    constexpr GLuint POST_MASK_UNIT = 6;
    // The shaders' own textures: this one and the next (kMaxTextures - 1).
    constexpr GLuint POST_TEXTURE_UNIT = 7;

    GLuint CompileStage(const GLenum stage, const std::string& source, std::string& log) {
        const GLuint shader = glCreateShader(stage);
        const char* text = source.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);

        GLint ok = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok == GL_TRUE) return shader;

        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        log.assign(static_cast<size_t>(std::max(length, 1)), '\0');
        glGetShaderInfoLog(shader, length, nullptr, log.data());
        log.resize(std::strlen(log.c_str()));
        glDeleteShader(shader);
        return 0;
    }

    GLuint MakeColorTexture(const int width, const int height) {
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        return texture;
    }

    // Both stages compiled and linked; 0 and `log` when it fails.
    GLuint LinkProgram(const std::string& vertexSource, const std::string& fragmentSource, std::string& log) {
        const GLuint vertex = CompileStage(GL_VERTEX_SHADER, vertexSource, log);
        if (vertex == 0) return 0;

        const GLuint fragment = CompileStage(GL_FRAGMENT_SHADER, fragmentSource, log);
        if (fragment == 0) {
            glDeleteShader(vertex);
            return 0;
        }

        const GLuint program = glCreateProgram();
        glAttachShader(program, vertex);
        glAttachShader(program, fragment);
        glLinkProgram(program);
        glDeleteShader(vertex);
        glDeleteShader(fragment);

        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (linked == GL_TRUE) return program;

        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        log.assign(static_cast<size_t>(std::max(length, 1)), '\0');
        glGetProgramInfoLog(program, length, nullptr, log.data());
        log.resize(std::strlen(log.c_str()));
        glDeleteProgram(program);
        return 0;
    }

    void SetUserUniform(const GLint location, const PostShaders::UserUniform& uniform, const float* v) {
        if (location < 0) return;
        switch (uniform.type) {
            case PostShaders::UniformType::Float: glUniform1f(location, v[0]); break;
            case PostShaders::UniformType::Vec2: glUniform2f(location, v[0], v[1]); break;
            case PostShaders::UniformType::Vec3: glUniform3f(location, v[0], v[1], v[2]); break;
            case PostShaders::UniformType::Vec4: glUniform4f(location, v[0], v[1], v[2], v[3]); break;
            case PostShaders::UniformType::Int: glUniform1i(location, static_cast<GLint>(v[0])); break;
            case PostShaders::UniformType::Bool: glUniform1i(location, v[0] != 0.0f ? 1 : 0); break;
            case PostShaders::UniformType::Texture: break; // post shaders only (RunPostShaders)
        }
    }

    void SetMatrix(const GLint location, const Matrix4& matrix) {
        // Row major, as the scene shader takes them.
        if (location >= 0) glUniformMatrix4fv(location, 1, GL_TRUE, matrix.Data());
    }
}

void OpenGL::CompilePostProgram(PostShaderProgram& entry, const std::string& shader) {
    ZoneScopedN("Compile Post Shader");

    const PostShaders::ParsedSource parsed = PostShaders::Parse(entry.watch.source);
    if (parsed.kind == PostShaders::ShaderKind::Vertex) {
        PostShaders::ReportError(shader, "it's a vertex shader (it has Vertex()); turn it on with Renderer.SetVertexShader");
        return;
    }
    if (!parsed.errors.empty()) {
        const PostShaders::Diagnostic& first = parsed.errors.front();
        PostShaders::ReportError(shader, (first.line > 0 ? "line " + std::to_string(first.line) + ": " : std::string()) + first.message
                                      + (entry.program != 0 ? " (still running the last version that worked)" : ""));
        return;
    }

    std::string log;
    const GLuint vertex = CompileStage(GL_VERTEX_SHADER, std::string(PostShaders::GlVertexSource()), log);
    if (vertex == 0) {
        PostShaders::ReportError(shader, "the engine's vertex shader didn't compile: " + log);
        return;
    }

    const GLuint fragment = CompileStage(GL_FRAGMENT_SHADER, PostShaders::BuildGlFragmentSource(parsed), log);
    if (fragment == 0) {
        glDeleteShader(vertex);
        PostShaders::ReportError(shader, log + (entry.program != 0 ? " (still running the last version that worked)" : ""));
        return;
    }

    const GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        log.assign(static_cast<size_t>(std::max(length, 1)), '\0');
        glGetProgramInfoLog(program, length, nullptr, log.data());
        glDeleteProgram(program);
        PostShaders::ReportError(shader, log + (entry.program != 0 ? " (still running the last version that worked)" : ""));
        return;
    }

    if (entry.program != 0) glDeleteProgram(entry.program);
    entry.program = program;
    entry.uniforms = parsed.uniforms;

    entry.uniformLocations.clear();
    for (const PostShaders::UserUniform& uniform : entry.uniforms)
        entry.uniformLocations.push_back(glGetUniformLocation(program, uniform.name.c_str()));

    entry.scene = glGetUniformLocation(program, "uScene");
    entry.depth = glGetUniformLocation(program, "uDepth");
    entry.mask = glGetUniformLocation(program, "uMask");
    entry.usesMask = parsed.usesMask;
    entry.resolution = glGetUniformLocation(program, "uResolution");
    entry.time = glGetUniformLocation(program, "uTime");
    entry.deltaTime = glGetUniformLocation(program, "uDeltaTime");
    entry.cameraPosition = glGetUniformLocation(program, "uCameraPosition");
    entry.cameraForward = glGetUniformLocation(program, "uCameraForward");
    entry.fov = glGetUniformLocation(program, "uFov");
    entry.view = glGetUniformLocation(program, "uView");
    entry.projection = glGetUniformLocation(program, "uProjection");
    entry.inverseView = glGetUniformLocation(program, "uInverseView");
    entry.inverseProjection = glGetUniformLocation(program, "uInverseProjection");

    spdlog::info("Compiled post shader {}", shader);
}

OpenGL::PostShaderProgram* OpenGL::AcquirePostProgram(const std::string& shader) {
    PostShaderProgram& entry = postPrograms[shader];

    switch (PostShaders::PollSource(entry.watch, shader)) {
        case PostShaders::SourceCheck::Missing: return nullptr;
        case PostShaders::SourceCheck::Changed: CompilePostProgram(entry, shader); break;
        case PostShaders::SourceCheck::Unchanged: break;
    }

    return entry.program != 0 ? &entry : nullptr;
}

GLuint OpenGL::AcquirePostTexture(const std::string& texture) {
    if (texture.empty()) return 0;
    PostTexture& entry = postTextures[texture];
    if (!PostShaders::PollTexture(entry.watch, texture)) return entry.texture;

    ZoneScopedN("Load Post Shader Texture");

    PostShaders::TextureImage image;
    std::string error;
    if (!PostShaders::LoadTextureImage(texture, true, image, error)) {
        PostShaders::ReportError("texture " + texture, error);
        return entry.texture; // the last version that loaded, if any
    }

    // On a unit of its own, so no other pass's binding changes.
    GLint previousUnit = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previousUnit);
    glActiveTexture(GL_TEXTURE0 + POST_TEXTURE_UNIT + PostShaders::kMaxTextures);

    if (entry.texture == 0) glGenTextures(1, &entry.texture);
    glBindTexture(GL_TEXTURE_2D, entry.texture);
    GLint previousAlignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const bool grey = image.channels == 1;
    glTexImage2D(GL_TEXTURE_2D, 0, grey ? GL_R8 : GL_RGBA8, image.width, image.height, 0, grey ? GL_RED : GL_RGBA,
                 GL_UNSIGNED_BYTE, image.pixels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
    // Pixel-exact: nearest, clamped, one level.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    // A grey image reads as grey, as the RGBA file would.
    const GLint swizzle[4] = {GL_RED, grey ? GL_RED : GL_GREEN, grey ? GL_RED : GL_BLUE, grey ? GL_ONE : GL_ALPHA};
    glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, swizzle);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(static_cast<GLenum>(previousUnit));

    spdlog::info("Loaded post shader texture {} ({}x{}, {})", texture, image.width, image.height, grey ? "grey" : "RGBA");
    return entry.texture;
}

void OpenGL::PreparePostShaders(const std::vector<std::string>& shaders) {
    // Only with this renderer's context current; otherwise the first frame
    // that runs them compiles them.
    if (glContext == nullptr || SDL_GL_GetCurrentContext() != glContext) return;

    for (const std::string& shader : shaders) {
        if (shader.empty()) continue;
        if (PostShaders::KindOfAsset(shader) == PostShaders::ShaderKind::Vertex) AcquireVertexProgram(shader);
        else if (const PostShaderProgram* program = AcquirePostProgram(shader))
            // Their images now too, so the first frame doesn't wait for them.
            for (const PostShaders::UserUniform& uniform : program->uniforms)
                if (uniform.type == PostShaders::UniformType::Texture) AcquirePostTexture(PostShaders::TextureFor(shader, uniform));
    }
}

// ============================================================================
// The vertex shader
// ============================================================================

void OpenGL::CompileVertexProgram(VertexShaderProgram& entry, const std::string& shader) {
    ZoneScopedN("Compile Vertex Shader");

    constexpr PostShaders::ShaderKind VERTEX = PostShaders::ShaderKind::Vertex;
    const std::string stillRunning = entry.world != nullptr ? " (still running the last version that worked)" : "";

    const PostShaders::ParsedSource parsed = PostShaders::Parse(entry.watch.source);
    if (parsed.kind != VERTEX) {
        PostShaders::ReportError(shader, "it isn't a vertex shader: it needs a `void Vertex(inout VertexData v)` function"
                                         " (a post shader goes in Renderer.AddPostShader)", VERTEX);
        return;
    }

    // glslang first: its errors name the user's own lines, a driver's don't always.
    if (const std::vector<PostShaders::Diagnostic> errors = PostShaders::Validate(entry.watch.source); !errors.empty()) {
        const PostShaders::Diagnostic& first = errors.front();
        PostShaders::ReportError(shader, (first.line > 0 ? "line " + std::to_string(first.line) + ": " : std::string()) + first.message + stillRunning, VERTEX);
        return;
    }

    const std::optional<std::string_view> fragment = EmbeddedShaders::Find("Rendering/Rendering.fs.glsl");
    if (!fragment) return;

    std::string vertexSource = PostShaders::BuildWorldVertexSource(parsed);
    std::string log;
    const GLuint program = LinkProgram(vertexSource, std::string(*fragment), log);
    if (program == 0) {
        PostShaders::ReportError(shader, log + stillRunning, VERTEX);
        return;
    }

    // The old programs go; their uniform locations with them.
    if (entry.world != nullptr) {
        if (projectionShader == entry.world.get()) projectionShader = baseProjectionShader.get();
        glDeleteProgram(entry.world->ID);
    }
    if (entry.wallSeen != nullptr) glDeleteProgram(entry.wallSeen->ID);
    sceneUniformsProgram = 0;

    entry.world = std::make_unique<Shader>();
    entry.world->ID = program;
    entry.wallSeen.reset();
    entry.wallSeenTried = false;
    entry.usesClock = parsed.usesClock;
    entry.build = ++vertexShaderBuilds;
    entry.vertexSource = std::move(vertexSource);
    entry.uniforms = parsed.uniforms;

    spdlog::info("Compiled vertex shader {}", shader);
}

OpenGL::VertexShaderProgram* OpenGL::AcquireVertexProgram(const std::string& shader) {
    VertexShaderProgram& entry = vertexPrograms[shader];

    switch (PostShaders::PollSource(entry.watch, shader)) {
        case PostShaders::SourceCheck::Missing: return nullptr;
        case PostShaders::SourceCheck::Changed: CompileVertexProgram(entry, shader); break;
        case PostShaders::SourceCheck::Unchanged: break;
    }

    return entry.world != nullptr ? &entry : nullptr;
}

void OpenGL::DestroyVertexPrograms() {
    for (auto& [shader, entry] : vertexPrograms) {
        if (entry.world != nullptr) glDeleteProgram(entry.world->ID);
        if (entry.wallSeen != nullptr) glDeleteProgram(entry.wallSeen->ID);
    }
    vertexPrograms.clear();
    frameVertexProgram = nullptr;
    frameVertexShader.clear();

    if (projectionShader != baseProjectionShader.get()) {
        projectionShader = baseProjectionShader.get();
        sceneUniformsProgram = 0;
    }
}

void OpenGL::SelectWorldProgram() {
    const std::string shader = PostShaders::ActiveVertexShader(useEditorCamera);
    VertexShaderProgram* entry = shader.empty() ? nullptr : AcquireVertexProgram(shader);

    frameVertexProgram = entry;
    frameVertexShader = entry != nullptr ? shader : std::string();

    Shader* next = entry != nullptr ? entry->world.get() : baseProjectionShader.get();
    if (next == nullptr) return;

    projectionShader = next;
    if (projectionShader->ID != sceneUniformsProgram) {
        projectionShader->use();
        LookUpSceneUniforms();
    }
}

void OpenGL::SetVertexShaderUniforms(const Shader& program) const {
    if (frameVertexProgram == nullptr) return;

    // The editor's view stops game time, so it animates with real time.
    const float time = static_cast<float>(useEditorCamera ? GameTime::timeInSeconds : GameTime::time);
    const float deltaTime = useEditorCamera ? GameTime::unscaledDeltaTime : GameTime::deltaTime;
    glUniform1f(program.Uniform("uTime"), time);
    glUniform1f(program.Uniform("uDeltaTime"), deltaTime);

    for (const PostShaders::UserUniform& uniform : frameVertexProgram->uniforms) {
        const PostShaders::UniformValue* set = PostShaders::FindParam(frameVertexShader, uniform.name);
        const std::string name = PostShaders::HookUniformName(uniform.name);
        SetUserUniform(program.Uniform(name), uniform, (set != nullptr ? *set : uniform.startValue).v);
    }
}

RendererCore::WorldVertexShader OpenGL::FrameVertexShader() const {
    if (frameVertexProgram == nullptr) return {};
    return {true, frameVertexProgram->usesClock, PostShaders::ValuesPrint(frameVertexShader, frameVertexProgram->uniforms) + frameVertexProgram->build};
}

const Shader* OpenGL::FrameWallSeenProgram() {
    VertexShaderProgram* entry = frameVertexProgram;
    if (entry == nullptr) return nullptr;

    if (!entry->wallSeenTried) {
        entry->wallSeenTried = true;

        const std::optional<std::string_view> fragment = EmbeddedShaders::Find("Rendering/WallSeen.fs.glsl");
        std::string log;
        if (const GLuint program = fragment ? LinkProgram(entry->vertexSource, std::string(*fragment), log) : 0; program != 0) {
            entry->wallSeen = std::make_unique<Shader>();
            entry->wallSeen->ID = program;
        }
        if (entry->wallSeen == nullptr)
            PostShaders::ReportError(frameVertexShader, "the automap's seen pass didn't build with it: " + log, PostShaders::ShaderKind::Vertex);
    }

    return entry->wallSeen.get();
}

bool OpenGL::EnsurePostTargets(const int width, const int height) {
    if (width <= 0 || height <= 0) return false;
    if (postSceneFramebuffer != 0 && width == postTargetWidth && height == postTargetHeight) return true;

    DestroyPostTargets();

    postSceneColor = MakeColorTexture(width, height);

    // Depth + stencil like the window (gateways use the stencil), as a
    // texture the shaders can read.
    glGenTextures(1, &postSceneDepth);
    glBindTexture(GL_TEXTURE_2D, postSceneDepth);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, width, height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);

    // The shader mask: exact values (nearest), 0-255 / 255 in red.
    glGenTextures(1, &postSceneMask);
    glBindTexture(GL_TEXTURE_2D, postSceneMask);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &postSceneFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, postSceneFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, postSceneColor, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, postSceneMask, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, postSceneDepth, 0);
    // Colour only, until SetMaskWrites adds the mask for the world's draws.
    constexpr GLenum COLOR_ONLY = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &COLOR_ONLY);
    bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;

    for (int i = 0; i < 2 && complete; ++i) {
        postPingColor[i] = MakeColorTexture(width, height);
        glGenFramebuffers(1, &postPingFramebuffer[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, postPingFramebuffer[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, postPingColor[i], 0);
        complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, postOriginalFramebuffer);

    if (!complete) {
        spdlog::error("The post shaders' framebuffers are incomplete; drawing without post shaders");
        DestroyPostTargets();
        return false;
    }

    if (postVAO == 0) glGenVertexArrays(1, &postVAO);

    postTargetWidth = width;
    postTargetHeight = height;
    return true;
}

bool OpenGL::EnsurePostViewModelTarget() {
    if (postViewModelFramebuffer != 0) return true;

    glGenRenderbuffers(1, &postViewModelDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, postViewModelDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, postTargetWidth, postTargetHeight);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    glGenFramebuffers(1, &postViewModelFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, postViewModelFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, postSceneColor, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, postSceneMask, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, postViewModelDepth);
    constexpr GLenum COLOR_ONLY = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &COLOR_ONLY);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) return true;

    spdlog::error("The view models' framebuffer is incomplete; they aren't drawn");
    glBindFramebuffer(GL_FRAMEBUFFER, postSceneFramebuffer);
    glDeleteFramebuffers(1, &postViewModelFramebuffer);
    glDeleteRenderbuffers(1, &postViewModelDepth);
    postViewModelFramebuffer = 0;
    postViewModelDepth = 0;
    return false;
}

void OpenGL::DestroyPostTargets() {
    if (postViewModelFramebuffer != 0) glDeleteFramebuffers(1, &postViewModelFramebuffer);
    if (postViewModelDepth != 0) glDeleteRenderbuffers(1, &postViewModelDepth);
    postViewModelFramebuffer = 0;
    postViewModelDepth = 0;

    if (postSceneFramebuffer != 0) glDeleteFramebuffers(1, &postSceneFramebuffer);
    if (postSceneColor != 0) glDeleteTextures(1, &postSceneColor);
    if (postSceneDepth != 0) glDeleteTextures(1, &postSceneDepth);
    if (postSceneMask != 0) glDeleteTextures(1, &postSceneMask);
    for (int i = 0; i < 2; ++i) {
        if (postPingFramebuffer[i] != 0) glDeleteFramebuffers(1, &postPingFramebuffer[i]);
        if (postPingColor[i] != 0) glDeleteTextures(1, &postPingColor[i]);
        postPingFramebuffer[i] = 0;
        postPingColor[i] = 0;
    }

    postSceneFramebuffer = 0;
    postSceneColor = 0;
    postSceneDepth = 0;
    postSceneMask = 0;
    postTargetWidth = 0;
    postTargetHeight = 0;
}

void OpenGL::DestroyPostShaders() {
    DestroyPostTargets();
    DestroyVertexPrograms();

    for (auto& [shader, entry] : postPrograms)
        if (entry.program != 0) glDeleteProgram(entry.program);
    postPrograms.clear();

    for (auto& [texture, entry] : postTextures)
        if (entry.texture != 0) glDeleteTextures(1, &entry.texture);
    postTextures.clear();
    postFramePrograms.clear();
    postFrameShaders.clear();

    if (postVAO != 0) glDeleteVertexArrays(1, &postVAO);
    postVAO = 0;
}

void OpenGL::SetMaskWrites(const bool on) const {
    if (!maskFrameActive) return;
    static constexpr GLenum BUFFERS[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(on ? 2 : 1, BUFFERS);
}

bool OpenGL::BeginPostFrame() {
    postFramePrograms.clear();
    postFrameShaders.clear();
    maskFrameActive = false;

    const std::vector<std::string> stack = PostShaders::ActiveStack(useEditorCamera);
    if (stack.empty()) return false;

    ZoneScopedN("Begin Post Shaders");
    ProfileZone("post_shaders");

    for (const std::string& shader : stack)
        if (const PostShaderProgram* program = AcquirePostProgram(shader)) {
            postFramePrograms.push_back(program);
            postFrameShaders.push_back(shader);
        }

    if (postFramePrograms.empty()) return false;

    postOriginalFramebuffer = activePanelTarget != nullptr ? activePanelTarget->framebuffer : 0;

    if (!EnsurePostTargets(screenWidth, screenHeight)) {
        postFramePrograms.clear();
        postFrameShaders.clear();
        return false;
    }

    // Cleared as BeginFrame clears the real target.
    glBindFramebuffer(GL_FRAMEBUFFER, postSceneFramebuffer);
    glViewport(0, 0, screenWidth, screenHeight);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glStencilMask(0xFF);
    glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
    glClearDepth(0.0);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    // The mask only when one of the shaders reads it.
    for (const PostShaderProgram* program : postFramePrograms) maskFrameActive |= program->usesMask;
    if (maskFrameActive) {
        SetMaskWrites(true);
        constexpr GLfloat ZERO[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        glClearBufferfv(GL_COLOR, 1, ZERO);
        SetMaskWrites(false);
    }
    return true;
}

void OpenGL::RunPostShaders(const ComponentCamera& camera, const Vector3& eye) {
    if (postFramePrograms.empty()) return;

    ZoneScopedN("Post Shaders");

    if (wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    SetDepthTest(false);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    SetBlend(false);
    SetCullFace(false);
    glDisable(GL_CLIP_DISTANCE0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindVertexArray(postVAO);

    const Vector3 viewForward = CameraSystem::ViewForward(camera.view);
    const Matrix4 inverseView = Matrix4::Invert(camera.view).value_or(Matrix4::Identity());
    const Matrix4 inverseProjection = Matrix4::Invert(camera.projection).value_or(Matrix4::Identity());

    // The editor's view stops game time, so it animates with real time.
    const float time = static_cast<float>(useEditorCamera ? GameTime::timeInSeconds : GameTime::time);
    const float deltaTime = useEditorCamera ? GameTime::unscaledDeltaTime : GameTime::deltaTime;

    GLuint input = postSceneColor;
    int target = 0;

    for (size_t index = 0; index < postFramePrograms.size(); ++index) {
        const PostShaderProgram& program = *postFramePrograms[index];
        const std::string& shader = postFrameShaders[index];

        glBindFramebuffer(GL_FRAMEBUFFER, postPingFramebuffer[target]);
        glViewport(0, 0, screenWidth, screenHeight);
        glUseProgram(program.program);

        glActiveTexture(GL_TEXTURE0 + POST_SCENE_UNIT);
        glBindTexture(GL_TEXTURE_2D, input);
        glActiveTexture(GL_TEXTURE0 + POST_DEPTH_UNIT);
        glBindTexture(GL_TEXTURE_2D, postSceneDepth);
        glActiveTexture(GL_TEXTURE0 + POST_MASK_UNIT);
        glBindTexture(GL_TEXTURE_2D, postSceneMask);

        if (program.scene >= 0) glUniform1i(program.scene, static_cast<GLint>(POST_SCENE_UNIT));
        if (program.depth >= 0) glUniform1i(program.depth, static_cast<GLint>(POST_DEPTH_UNIT));
        if (program.mask >= 0) glUniform1i(program.mask, static_cast<GLint>(POST_MASK_UNIT));
        if (program.resolution >= 0) glUniform2f(program.resolution, static_cast<float>(screenWidth), static_cast<float>(screenHeight));
        if (program.time >= 0) glUniform1f(program.time, time);
        if (program.deltaTime >= 0) glUniform1f(program.deltaTime, deltaTime);
        if (program.cameraPosition >= 0) glUniform3f(program.cameraPosition, eye.x, eye.y, eye.z);
        if (program.cameraForward >= 0) glUniform3f(program.cameraForward, viewForward.x, viewForward.y, viewForward.z);
        if (program.fov >= 0) glUniform1f(program.fov, CameraSystem::DrawnFov(camera));
        SetMatrix(program.view, camera.view);
        SetMatrix(program.projection, camera.projection);
        SetMatrix(program.inverseView, inverseView);
        SetMatrix(program.inverseProjection, inverseProjection);

        GLuint textureUnit = POST_TEXTURE_UNIT;
        for (size_t u = 0; u < program.uniforms.size(); ++u) {
            const GLint location = program.uniformLocations[u];
            if (location < 0) continue; // declared but unused: compiled away

            const PostShaders::UserUniform& uniform = program.uniforms[u];
            if (uniform.type == PostShaders::UniformType::Texture) {
                glActiveTexture(GL_TEXTURE0 + textureUnit);
                glBindTexture(GL_TEXTURE_2D, AcquirePostTexture(PostShaders::TextureFor(shader, uniform)));
                glUniform1i(location, static_cast<GLint>(textureUnit));
                ++textureUnit;
                continue;
            }
            const PostShaders::UniformValue* set = PostShaders::FindParam(shader, uniform.name);
            const float* v = (set != nullptr ? *set : uniform.startValue).v;

            switch (uniform.type) {
                case PostShaders::UniformType::Float: glUniform1f(location, v[0]); break;
                case PostShaders::UniformType::Vec2: glUniform2f(location, v[0], v[1]); break;
                case PostShaders::UniformType::Vec3: glUniform3f(location, v[0], v[1], v[2]); break;
                case PostShaders::UniformType::Vec4: glUniform4f(location, v[0], v[1], v[2], v[3]); break;
                case PostShaders::UniformType::Int: glUniform1i(location, static_cast<GLint>(v[0])); break;
                case PostShaders::UniformType::Bool: glUniform1i(location, v[0] != 0.0f ? 1 : 0); break;
                case PostShaders::UniformType::Texture: break;
            }
        }

        glDrawArrays(GL_TRIANGLES, 0, 3);

        // Their units go back to nothing, for whatever draws next.
        for (GLuint unit = POST_TEXTURE_UNIT; unit < textureUnit; ++unit) {
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, 0);
        }

        input = postPingColor[target];
        target ^= 1;
    }

    // The result becomes postScene's picture, whose depth what's drawn next
    // tests against: the two change places instead of being copied.
    const int last = target ^ 1;
    std::swap(postSceneColor, postPingColor[last]);
    const auto show = [](const GLuint framebuffer, const GLuint color) {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    };
    show(postPingFramebuffer[last], postPingColor[last]);
    if (postViewModelFramebuffer != 0) show(postViewModelFramebuffer, postSceneColor);
    show(postSceneFramebuffer, postSceneColor);
    glViewport(0, 0, screenWidth, screenHeight);
    glActiveTexture(GL_TEXTURE0);
    if (wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);

    // The scene's state again, for the editor overlays after this.
    SetDepthTest(true);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_GREATER);
    projectionShader->use();
    glBindVertexArray(VAO);
    SetSceneCamera(camera, eye);
}

void OpenGL::EndPostFrame() {
    if (postFramePrograms.empty()) return;

    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, postSceneFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postOriginalFramebuffer);
    glBlitFramebuffer(0, 0, screenWidth, screenHeight, 0, 0, screenWidth, screenHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glBindFramebuffer(GL_FRAMEBUFFER, postOriginalFramebuffer);
    glViewport(0, 0, screenWidth, screenHeight);

    postFramePrograms.clear();
    postFrameShaders.clear();
    maskFrameActive = false;
}
