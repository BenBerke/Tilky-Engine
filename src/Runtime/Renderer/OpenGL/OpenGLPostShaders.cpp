// The project's post shaders on OpenGL (PostShaders.hpp): the world is drawn
// into an offscreen colour + depth target, each shader in the stack runs over
// it as a full-screen triangle, and the result goes onto the real target.

#include "Headers/Runtime/Renderer/OpenGL/OpenGL.hpp"

#include <cstring>

#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/GameTime.hpp"
#include "Headers/Runtime/RuntimeEditor/EditorFunctions.hpp"
#include "tracy/Tracy.hpp"

namespace {
    // Units no other pass uses (0 = atlas, 1 = model textures).
    constexpr GLuint POST_SCENE_UNIT = 4;
    constexpr GLuint POST_DEPTH_UNIT = 5;

    // How often a file on disk is checked for edits from other programs.
    constexpr Uint64 POST_FILE_CHECK_MS = 500;

    void ReportPostShaderError(const std::string& shader, const std::string& message) {
        const std::string text = "Post shader " + shader + ": " + message;
        spdlog::error("{}", text);
        EditorFunctions::Print(text, Vector3{200.0f, 60.0f, 60.0f}, 15.0f);
    }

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

    void SetMatrix(const GLint location, const Matrix4& matrix) {
        // Row major, as the scene shader takes them.
        if (location >= 0) glUniformMatrix4fv(location, 1, GL_TRUE, matrix.Data());
    }
}

void OpenGL::CompilePostProgram(PostShaderProgram& entry, const std::string& shader) {
    ZoneScopedN("Compile Post Shader");

    const PostShaders::ParsedSource parsed = PostShaders::Parse(entry.source);
    if (!parsed.errors.empty()) {
        const PostShaders::Diagnostic& first = parsed.errors.front();
        ReportPostShaderError(shader, (first.line > 0 ? "line " + std::to_string(first.line) + ": " : std::string()) + first.message
                                      + (entry.program != 0 ? " (still running the last version that worked)" : ""));
        return;
    }

    std::string log;
    const GLuint vertex = CompileStage(GL_VERTEX_SHADER, std::string(PostShaders::GlVertexSource()), log);
    if (vertex == 0) {
        ReportPostShaderError(shader, "the engine's vertex shader didn't compile: " + log);
        return;
    }

    const GLuint fragment = CompileStage(GL_FRAGMENT_SHADER, PostShaders::BuildGlFragmentSource(parsed), log);
    if (fragment == 0) {
        glDeleteShader(vertex);
        ReportPostShaderError(shader, log + (entry.program != 0 ? " (still running the last version that worked)" : ""));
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
        ReportPostShaderError(shader, log + (entry.program != 0 ? " (still running the last version that worked)" : ""));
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

    const std::uint64_t revision = PostShaders::SourceRevision();
    const Uint64 now = SDL_GetTicks();
    const bool firstLook = entry.checkedRevision == 0;

    // Saved from the editor (revision), or maybe changed by another program.
    const bool look = firstLook || revision != entry.checkedRevision
                      || (!AssetFS::IsPacked() && now - entry.lastCheckTicks >= POST_FILE_CHECK_MS);
    if (!look) return entry.program != 0 ? &entry : nullptr;

    const bool revisionChanged = revision != entry.checkedRevision;
    entry.checkedRevision = revision;
    entry.lastCheckTicks = now;

    const std::int64_t stamp = AssetFS::IsPacked() ? entry.writeStamp : PostShaders::WriteStamp(shader);
    if (!firstLook && !revisionChanged && stamp == entry.writeStamp) return entry.program != 0 ? &entry : nullptr;
    entry.writeStamp = stamp;

    std::string text;
    if (!PostShaders::ReadSource(shader, text)) {
        if (!entry.missingReported) ReportPostShaderError(shader, "there's no such file in Assets");
        entry.missingReported = true;
        return nullptr;
    }
    entry.missingReported = false;

    if (firstLook || text != entry.source) {
        entry.source = std::move(text);
        CompilePostProgram(entry, shader);
    }

    return entry.program != 0 ? &entry : nullptr;
}

void OpenGL::PreparePostShaders(const std::vector<std::string>& shaders) {
    // Only with this renderer's context current; otherwise the first frame
    // that runs them compiles them.
    if (glContext == nullptr || SDL_GL_GetCurrentContext() != glContext) return;

    for (const std::string& shader : shaders)
        if (!shader.empty()) AcquirePostProgram(shader);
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

    glGenFramebuffers(1, &postSceneFramebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, postSceneFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, postSceneColor, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, postSceneDepth, 0);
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

void OpenGL::DestroyPostTargets() {
    if (postSceneFramebuffer != 0) glDeleteFramebuffers(1, &postSceneFramebuffer);
    if (postSceneColor != 0) glDeleteTextures(1, &postSceneColor);
    if (postSceneDepth != 0) glDeleteTextures(1, &postSceneDepth);
    for (int i = 0; i < 2; ++i) {
        if (postPingFramebuffer[i] != 0) glDeleteFramebuffers(1, &postPingFramebuffer[i]);
        if (postPingColor[i] != 0) glDeleteTextures(1, &postPingColor[i]);
        postPingFramebuffer[i] = 0;
        postPingColor[i] = 0;
    }

    postSceneFramebuffer = 0;
    postSceneColor = 0;
    postSceneDepth = 0;
    postTargetWidth = 0;
    postTargetHeight = 0;
}

void OpenGL::DestroyPostShaders() {
    DestroyPostTargets();

    for (auto& [shader, entry] : postPrograms)
        if (entry.program != 0) glDeleteProgram(entry.program);
    postPrograms.clear();
    postFramePrograms.clear();
    postFrameShaders.clear();

    if (postVAO != 0) glDeleteVertexArrays(1, &postVAO);
    postVAO = 0;
}

bool OpenGL::BeginPostFrame() {
    postFramePrograms.clear();
    postFrameShaders.clear();

    const std::vector<std::string> stack = PostShaders::ActiveStack(useEditorCamera);
    if (stack.empty()) return false;

    ZoneScopedN("Begin Post Shaders");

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
    return true;
}

void OpenGL::RunPostShaders(const ComponentCamera& camera, const Vector3& eye) {
    if (postFramePrograms.empty()) return;

    ZoneScopedN("Post Shaders");

    GLint polygonMode[2] = {GL_FILL, GL_FILL};
    glGetIntegerv(GL_POLYGON_MODE, polygonMode);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_CLIP_DISTANCE0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindVertexArray(postVAO);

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

        if (program.scene >= 0) glUniform1i(program.scene, static_cast<GLint>(POST_SCENE_UNIT));
        if (program.depth >= 0) glUniform1i(program.depth, static_cast<GLint>(POST_DEPTH_UNIT));
        if (program.resolution >= 0) glUniform2f(program.resolution, static_cast<float>(screenWidth), static_cast<float>(screenHeight));
        if (program.time >= 0) glUniform1f(program.time, time);
        if (program.deltaTime >= 0) glUniform1f(program.deltaTime, deltaTime);
        if (program.cameraPosition >= 0) glUniform3f(program.cameraPosition, eye.x, eye.y, eye.z);
        if (program.cameraForward >= 0) glUniform3f(program.cameraForward, camera.forward.x, camera.forward.y, camera.forward.z);
        if (program.fov >= 0) glUniform1f(program.fov, camera.fov);
        SetMatrix(program.view, camera.view);
        SetMatrix(program.projection, camera.projection);
        SetMatrix(program.inverseView, inverseView);
        SetMatrix(program.inverseProjection, inverseProjection);

        for (size_t u = 0; u < program.uniforms.size(); ++u) {
            const GLint location = program.uniformLocations[u];
            if (location < 0) continue; // declared but unused: compiled away

            const PostShaders::UserUniform& uniform = program.uniforms[u];
            const PostShaders::UniformValue* set = PostShaders::FindParam(shader, uniform.name);
            const float* v = (set != nullptr ? *set : uniform.startValue).v;

            switch (uniform.type) {
                case PostShaders::UniformType::Float: glUniform1f(location, v[0]); break;
                case PostShaders::UniformType::Vec2: glUniform2f(location, v[0], v[1]); break;
                case PostShaders::UniformType::Vec3: glUniform3f(location, v[0], v[1], v[2]); break;
                case PostShaders::UniformType::Vec4: glUniform4f(location, v[0], v[1], v[2], v[3]); break;
                case PostShaders::UniformType::Int: glUniform1i(location, static_cast<GLint>(v[0])); break;
                case PostShaders::UniformType::Bool: glUniform1i(location, v[0] != 0.0f ? 1 : 0); break;
            }
        }

        glDrawArrays(GL_TRIANGLES, 0, 3);

        input = postPingColor[target];
        target ^= 1;
    }

    // The result back into postScene, whose depth what's drawn next tests against.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, postPingFramebuffer[target ^ 1]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, postSceneFramebuffer);
    glBlitFramebuffer(0, 0, screenWidth, screenHeight, 0, 0, screenWidth, screenHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glBindFramebuffer(GL_FRAMEBUFFER, postSceneFramebuffer);
    glViewport(0, 0, screenWidth, screenHeight);
    glActiveTexture(GL_TEXTURE0);
    glPolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(polygonMode[0]));

    // The scene's state again, for the editor overlays after this.
    glEnable(GL_DEPTH_TEST);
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
}
