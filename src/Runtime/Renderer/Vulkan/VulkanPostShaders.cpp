// The project's post shaders on Vulkan (PostShaders.hpp), as OpenGL runs them
// (OpenGLPostShaders.cpp): the world is drawn into an offscreen colour + depth
// target, each shader in the stack runs over it as a full-screen triangle,
// and the result goes onto the real target.
//
// The user's file goes through the same GL-to-Vulkan translator as the
// engine's own shaders (VulkanShaders.cpp). Rendered pictures are stored the
// other way up on Vulkan; the post header flips its lookups under
// TILKY_VULKAN, so a shader reads the same on both renderers.
//
// An exported game reads the SPIR-V the exporter made instead (a ".tspv"
// beside each .glsl in Data.pak), so it never runs glslang for them.

#include "Headers/Runtime/Renderer/Vulkan/Vulkan.hpp"
#include "Headers/Runtime/Gameplay/CameraSystem.hpp"

#include <spdlog/spdlog.h>

#include "Headers/Engine/AssetFS.hpp"
#include "Headers/Engine/GameTime.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "Headers/Runtime/Renderer/EmbeddedShaders.hpp"
#include "Headers/Runtime/Renderer/ModelLoader.hpp"
#include "Headers/Engine/Profiler/Profiler.hpp"
#include "tracy/Tracy.hpp"

using namespace VulkanInternal;

namespace {
    // What a post shader compiles from: the same for the game and for the
    // exporter's precompiled file, so the two keys match.
    struct PostProgramSources {
        std::string name;
        std::string vertex;
        std::string fragment;
    };

    PostProgramSources PostSources(const std::string& shader, const PostShaders::ParsedSource& parsed) {
        return {"Post " + shader, std::string(PostShaders::GlVertexSource()), PostShaders::BuildGlFragmentSource(parsed)};
    }

    // The exporter's SPIR-V for `shader`, if it's there and made from this source.
    bool ReadPrecompiled(const std::string& shader, const PostProgramSources& sources, CompiledProgram& out,
                         const std::string_view extension = Vulkan::kPrecompiledPostExtension, const char* define = nullptr) {
        const std::filesystem::path file = ProjectManager::GetAssetsPath() / std::filesystem::path(shader + std::string(extension));
        if (!AssetFS::Exists(file)) return false;

        std::string data;
        if (!AssetFS::ReadFile(file, data)) return false;

        if (!Vulkan::DeserializeProgram(data, Vulkan::ProgramInput(sources.name, define, sources.vertex, sources.fragment), out)) {
            spdlog::info("Shader {}: its precompiled file is for another version; compiling it", shader);
            return false;
        }
        return true;
    }

    // A vertex shader's two programs: the world's and the automap seen pass's.
    constexpr const char* WALL_SEEN_DEFINE = "WALL_SEEN_PASS";

    PostProgramSources VertexWorldSources(const std::string& shader, const std::string& vertexSource) {
        const std::optional<std::string_view> fragment = EmbeddedShaders::Find("Rendering/Rendering.fs.glsl");
        return {"Vertex " + shader, vertexSource, fragment ? std::string(*fragment) : std::string()};
    }

    PostProgramSources VertexSeenSources(const std::string& shader, const std::string& vertexSource) {
        const std::optional<std::string_view> fragment = EmbeddedShaders::Find("Rendering/WallSeen.fs.glsl");
        return {"Vertex seen " + shader, vertexSource, fragment ? std::string(*fragment) : std::string()};
    }

    // As InitScenePrograms gives the engine's world program.
    std::vector<VertexAttribute> SceneAttributes() {
        using ModelLoader::ModelVertex;
        return {{0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, position))},
                {1, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, normal))},
                {2, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(ModelVertex, uv))}};
    }
}

bool Vulkan::PrecompileVertexShader(const std::string& shader, const std::string& source, std::string& worldFile,
                                    std::string& seenFile, std::string& error) {
    if (const std::vector<PostShaders::Diagnostic> errors = PostShaders::Validate(source); !errors.empty()) {
        const PostShaders::Diagnostic& first = errors.front();
        error = (first.line > 0 ? "line " + std::to_string(first.line) + ": " : std::string()) + first.message;
        return false;
    }

    const std::string vertexSource = PostShaders::BuildWorldVertexSource(PostShaders::Parse(source));

    const PostProgramSources world = VertexWorldSources(shader, vertexSource);
    CompiledProgram compiled;
    if (!CompileProgram(world.name, world.vertex, world.fragment, nullptr, compiled, &error)) {
        error = "Vulkan couldn't compile it: " + error;
        return false;
    }
    worldFile = SerializeProgram(ProgramInput(world.name, nullptr, world.vertex, world.fragment), compiled);

    // The seen pass is only made when the automap runs; a failure here leaves it to compile then.
    const PostProgramSources seen = VertexSeenSources(shader, vertexSource);
    CompiledProgram compiledSeen;
    std::string seenError;
    if (CompileProgram(seen.name, seen.vertex, seen.fragment, WALL_SEEN_DEFINE, compiledSeen, &seenError))
        seenFile = SerializeProgram(ProgramInput(seen.name, WALL_SEEN_DEFINE, seen.vertex, seen.fragment), compiledSeen);
    else seenFile.clear();

    return true;
}

bool Vulkan::PrecompilePostShader(const std::string& shader, const std::string& source, std::string& file, std::string& error) {
    if (const std::vector<PostShaders::Diagnostic> errors = PostShaders::Validate(source); !errors.empty()) {
        const PostShaders::Diagnostic& first = errors.front();
        error = (first.line > 0 ? "line " + std::to_string(first.line) + ": " : std::string()) + first.message;
        return false;
    }

    const PostProgramSources sources = PostSources(shader, PostShaders::Parse(source));

    CompiledProgram compiled;
    if (!CompileProgram(sources.name, sources.vertex, sources.fragment, nullptr, compiled, &error)) {
        error = "Vulkan couldn't compile it: " + error;
        return false;
    }

    file = SerializeProgram(ProgramInput(sources.name, nullptr, sources.vertex, sources.fragment), compiled);
    return true;
}

void Vulkan::CompilePostProgram(PostShaderProgram& entry, const std::string& shader) {
    ZoneScopedN("Compile Post Shader");

    const std::string stillRunning = entry.program != nullptr ? " (still running the last version that worked)" : "";

    const PostShaders::ParsedSource parsed = PostShaders::Parse(entry.watch.source);
    if (parsed.kind == PostShaders::ShaderKind::Vertex) {
        PostShaders::ReportError(shader, "it's a vertex shader (it has Vertex()); turn it on with Renderer.SetVertexShader");
        return;
    }
    const PostProgramSources sources = PostSources(shader, parsed);

    // An exported game: the exporter checked and compiled it already.
    if (CompiledProgram precompiled; ReadPrecompiled(shader, sources, precompiled)) {
        if (std::unique_ptr<Program> program = MakeProgram(sources.name, precompiled, {})) {
            RetireProgram(entry.program);
            entry.program = std::move(program);
            entry.uniforms = parsed.uniforms;
            entry.usesMask = parsed.usesMask;
            spdlog::info("Loaded precompiled post shader {}", shader);
            return;
        }
    }

    // Checked with OpenGL's rules first: those errors name the user's own
    // lines, where the translator's would name lines of its rewritten text.
    if (const std::vector<PostShaders::Diagnostic> errors = PostShaders::Validate(entry.watch.source); !errors.empty()) {
        const PostShaders::Diagnostic& first = errors.front();
        PostShaders::ReportError(shader, (first.line > 0 ? "line " + std::to_string(first.line) + ": " : std::string()) + first.message + stillRunning);
        return;
    }

    std::string error;
    std::unique_ptr<Program> program = LoadProgramFromSource(sources.name, sources.vertex, sources.fragment, nullptr, {}, &error);
    if (program == nullptr) {
        PostShaders::ReportError(shader, "Vulkan couldn't compile it: " + error + stillRunning);
        return;
    }

    RetireProgram(entry.program);
    entry.program = std::move(program);
    entry.uniforms = parsed.uniforms;
    entry.usesMask = parsed.usesMask;

    spdlog::info("Compiled post shader {}", shader);
}

void Vulkan::RetireProgram(std::unique_ptr<Program>& retired) {
    if (retired == nullptr) return;

    // Its pipelines are keyed by its address, which a new program may get.
    for (auto it = pipelines.begin(); it != pipelines.end();) {
        if (it->first.program != retired.get()) {
            ++it;
            continue;
        }
        const VkPipeline pipeline = it->second;
        DeferDelete([this, pipeline] { vkDestroyPipeline(device, pipeline, nullptr); });
        it = pipelines.erase(it);
    }

    const VkShaderModule vertex = retired->vertex;
    const VkShaderModule fragment = retired->fragment;
    DeferDelete([this, vertex, fragment] {
        vkDestroyShaderModule(device, vertex, nullptr);
        vkDestroyShaderModule(device, fragment, nullptr);
    });

    if (program == retired.get()) program = nullptr;
    retired.reset();
}

Vulkan::PostShaderProgram* Vulkan::AcquirePostProgram(const std::string& shader) {
    PostShaderProgram& entry = postPrograms[shader];

    switch (PostShaders::PollSource(entry.watch, shader)) {
        case PostShaders::SourceCheck::Missing: return nullptr;
        case PostShaders::SourceCheck::Changed: CompilePostProgram(entry, shader); break;
        case PostShaders::SourceCheck::Unchanged: break;
    }

    return entry.program != nullptr ? &entry : nullptr;
}

Vulkan::Image* Vulkan::AcquirePostTexture(const std::string& texture) {
    if (texture.empty()) return nullptr;
    PostTexture& entry = postTextures[texture];
    if (!PostShaders::PollTexture(entry.watch, texture))
        return entry.image.image != VK_NULL_HANDLE ? &entry.image : nullptr;

    ZoneScopedN("Load Post Shader Texture");

    const auto current = [&] { return entry.image.image != VK_NULL_HANDLE ? &entry.image : nullptr; };

    // Top row first: the post header flips every lookup on Vulkan.
    PostShaders::TextureImage pixels;
    std::string error;
    if (!PostShaders::LoadTextureImage(texture, false, pixels, error)) {
        PostShaders::ReportError("texture " + texture, error);
        return current(); // the last version that loaded, if any
    }

    const bool grey = pixels.channels == 1;
    Image image;
    if (!UploadImage(pixels.pixels.data(), pixels.width, pixels.height, grey ? VK_FORMAT_R8_UNORM : VK_FORMAT_R8G8B8A8_UNORM, 1, image)) {
        PostShaders::ReportError("texture " + texture, "Vulkan couldn't make the image");
        return current();
    }

    if (grey) {
        // A grey image reads as grey, as the RGBA file would.
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = image.image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = VK_FORMAT_R8_UNORM;
        viewInfo.components = {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_ONE};
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView view = VK_NULL_HANDLE;
        if (vkCreateImageView(device, &viewInfo, nullptr, &view) != VK_SUCCESS) {
            DestroyImage(image);
            PostShaders::ReportError("texture " + texture, "Vulkan couldn't make the image's view");
            return current();
        }
        vkDestroyImageView(device, image.view, nullptr);
        image.view = view;
    }

    image.slot = AllocateTextureSlot(false);
    WriteTextureSlot(image, false);

    DeferDestroyImage(entry.image);
    entry.image = image;

    spdlog::info("Loaded post shader texture {} ({}x{}, {})", texture, pixels.width, pixels.height, grey ? "grey" : "RGBA");
    return &entry.image;
}

void Vulkan::PreparePostShaders(const std::vector<std::string>& shaders) {
    if (device == VK_NULL_HANDLE) return;

    for (const std::string& shader : shaders) {
        if (shader.empty()) continue;
        if (PostShaders::KindOfAsset(shader) == PostShaders::ShaderKind::Vertex) AcquireVertexProgram(shader);
        else if (const PostShaderProgram* entry = AcquirePostProgram(shader))
            // Their images now too, so the first frame doesn't wait for them.
            for (const PostShaders::UserUniform& uniform : entry->uniforms)
                if (uniform.type == PostShaders::UniformType::Texture) AcquirePostTexture(PostShaders::TextureFor(shader, uniform));
    }
}

// ============================================================================
// The vertex shader
// ============================================================================

void Vulkan::CompileVertexProgram(VertexShaderProgram& entry, const std::string& shader) {
    ZoneScopedN("Compile Vertex Shader");

    constexpr PostShaders::ShaderKind VERTEX = PostShaders::ShaderKind::Vertex;
    const std::string stillRunning = entry.world != nullptr ? " (still running the last version that worked)" : "";

    const PostShaders::ParsedSource parsed = PostShaders::Parse(entry.watch.source);
    if (parsed.kind != VERTEX) {
        PostShaders::ReportError(shader, "it isn't a vertex shader: it needs a `void Vertex(inout VertexData v)` function"
                                         " (a post shader goes in Renderer.AddPostShader)", VERTEX);
        return;
    }

    std::string vertexSource = PostShaders::BuildWorldVertexSource(parsed);
    const PostProgramSources sources = VertexWorldSources(shader, vertexSource);

    std::unique_ptr<Program> program;

    // An exported game: the exporter checked and compiled it already.
    if (CompiledProgram precompiled; ReadPrecompiled(shader, sources, precompiled))
        program = MakeProgram(sources.name, precompiled, SceneAttributes());
    const bool precompiledUsed = program != nullptr;

    if (program == nullptr) {
        // Checked with OpenGL's rules first: those errors name the user's own lines.
        if (const std::vector<PostShaders::Diagnostic> errors = PostShaders::Validate(entry.watch.source); !errors.empty()) {
            const PostShaders::Diagnostic& first = errors.front();
            PostShaders::ReportError(shader, (first.line > 0 ? "line " + std::to_string(first.line) + ": " : std::string()) + first.message + stillRunning, VERTEX);
            return;
        }

        std::string error;
        program = LoadProgramFromSource(sources.name, sources.vertex, sources.fragment, nullptr, SceneAttributes(), &error);
        if (program == nullptr) {
            PostShaders::ReportError(shader, "Vulkan couldn't compile it: " + error + stillRunning, VERTEX);
            return;
        }
    }

    if (entry.world != nullptr && projectionProgram == entry.world.get()) projectionProgram = baseProjectionProgram.get();
    RetireProgram(entry.world);
    RetireProgram(entry.wallSeen);

    entry.world = std::move(program);
    entry.wallSeenTried = false;
    entry.usesClock = parsed.usesClock;
    entry.build = ++vertexShaderBuilds;
    entry.vertexSource = std::move(vertexSource);
    entry.uniforms = parsed.uniforms;

    spdlog::info("{} vertex shader {}", precompiledUsed ? "Loaded precompiled" : "Compiled", shader);
}

Vulkan::VertexShaderProgram* Vulkan::AcquireVertexProgram(const std::string& shader) {
    VertexShaderProgram& entry = vertexPrograms[shader];

    switch (PostShaders::PollSource(entry.watch, shader)) {
        case PostShaders::SourceCheck::Missing: return nullptr;
        case PostShaders::SourceCheck::Changed: CompileVertexProgram(entry, shader); break;
        case PostShaders::SourceCheck::Unchanged: break;
    }

    return entry.world != nullptr ? &entry : nullptr;
}

void Vulkan::DestroyVertexPrograms() {
    const auto destroyModules = [this](const std::unique_ptr<Program>& retired) {
        if (retired == nullptr) return;
        vkDestroyShaderModule(device, retired->vertex, nullptr);
        vkDestroyShaderModule(device, retired->fragment, nullptr);
    };

    for (auto& [shader, entry] : vertexPrograms) {
        destroyModules(entry.world);
        destroyModules(entry.wallSeen);
    }

    // The pipelines' keys still hold these addresses; DestroyPrograms destroys them.
    vertexPrograms.clear();
    frameVertexProgram = nullptr;
    frameVertexShader.clear();
    projectionProgram = baseProjectionProgram.get();
}

void Vulkan::SelectWorldProgram() {
    const std::string shader = PostShaders::ActiveVertexShader(useEditorCamera);
    VertexShaderProgram* entry = shader.empty() ? nullptr : AcquireVertexProgram(shader);

    frameVertexProgram = entry;
    frameVertexShader = entry != nullptr ? shader : std::string();
    projectionProgram = entry != nullptr ? entry->world.get() : baseProjectionProgram.get();
}

void Vulkan::SetVertexShaderUniforms() {
    if (frameVertexProgram == nullptr) return;

    // The editor's view stops game time, so it animates with real time.
    SetFloat("uTime", static_cast<float>(useEditorCamera ? GameTime::timeInSeconds : GameTime::time));
    SetFloat("uDeltaTime", useEditorCamera ? GameTime::unscaledDeltaTime : GameTime::deltaTime);

    for (const PostShaders::UserUniform& uniform : frameVertexProgram->uniforms) {
        const PostShaders::UniformValue* set = PostShaders::FindParam(frameVertexShader, uniform.name);
        const float* v = (set != nullptr ? *set : uniform.startValue).v;
        const std::string hookName = PostShaders::HookUniformName(uniform.name);
        const char* name = hookName.c_str();

        switch (uniform.type) {
            case PostShaders::UniformType::Float: SetFloat(name, v[0]); break;
            case PostShaders::UniformType::Vec2: SetVec2(name, v[0], v[1]); break;
            case PostShaders::UniformType::Vec3: SetVec3(name, v[0], v[1], v[2]); break;
            case PostShaders::UniformType::Vec4: SetVec4(name, v[0], v[1], v[2], v[3]); break;
            case PostShaders::UniformType::Int: SetInt(name, static_cast<int>(v[0])); break;
            case PostShaders::UniformType::Bool: SetInt(name, v[0] != 0.0f ? 1 : 0); break;
            case PostShaders::UniformType::Texture: break; // post shaders only
        }
    }
}

RendererCore::WorldVertexShader Vulkan::FrameVertexShader() const {
    if (frameVertexProgram == nullptr) return {};
    return {true, frameVertexProgram->usesClock, PostShaders::ValuesPrint(frameVertexShader, frameVertexProgram->uniforms) + frameVertexProgram->build};
}

Vulkan::Program* Vulkan::FrameWallSeenProgram() {
    VertexShaderProgram* entry = frameVertexProgram;
    if (entry == nullptr) return nullptr;

    if (!entry->wallSeenTried) {
        entry->wallSeenTried = true;

        const PostProgramSources sources = VertexSeenSources(frameVertexShader, entry->vertexSource);
        if (CompiledProgram precompiled; ReadPrecompiled(frameVertexShader, sources, precompiled, kPrecompiledSeenExtension, WALL_SEEN_DEFINE))
            entry->wallSeen = MakeProgram(sources.name, precompiled, SceneAttributes());

        std::string error;
        if (entry->wallSeen == nullptr)
            entry->wallSeen = LoadProgramFromSource(sources.name, sources.vertex, sources.fragment, WALL_SEEN_DEFINE, SceneAttributes(), &error);
        if (entry->wallSeen == nullptr)
            PostShaders::ReportError(frameVertexShader, "the automap's seen pass didn't build with it: " + error, PostShaders::ShaderKind::Vertex);
    }

    return entry->wallSeen.get();
}

bool Vulkan::EnsurePostTargets(const int width, const int height) {
    if (width <= 0 || height <= 0) return false;
    if (postScene.color.image != VK_NULL_HANDLE && width == postScene.width && height == postScene.height) return true;

    DestroyPostTargets(true);

    // Some GPUs can't sample their depth/stencil format: uDepth then reads 0 (far).
    VkFormatProperties depthProperties{};
    vkGetPhysicalDeviceFormatProperties(physicalDevice, depthFormat, &depthProperties);
    const bool depthSampled = (depthProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;

    constexpr VkImageUsageFlags COLOR_USAGE = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    constexpr VkImageAspectFlags DEPTH_STENCIL = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;

    bool made = CreateImage(width, height, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, COLOR_USAGE, VK_IMAGE_ASPECT_COLOR_BIT, false, postScene.color) &&
                CreateImage(width, height, 1, 1, depthFormat,
                            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | (depthSampled ? VK_IMAGE_USAGE_SAMPLED_BIT : 0u),
                            DEPTH_STENCIL, false, postScene.depth) &&
                CreateImage(width, height, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, COLOR_USAGE, VK_IMAGE_ASPECT_COLOR_BIT, false, postWork.color) &&
                CreateImage(width, height, 1, 1, depthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, DEPTH_STENCIL, false, postWork.depth) &&
                CreateImage(width, height, 1, 1, VK_FORMAT_R8G8B8A8_UNORM, COLOR_USAGE, VK_IMAGE_ASPECT_COLOR_BIT, false, postSpare) &&
                CreateImage(width, height, 1, 1, VK_FORMAT_R8_UNORM, COLOR_USAGE, VK_IMAGE_ASPECT_COLOR_BIT, false, postMask);

    if (made && depthSampled) {
        // Sampling reads one aspect: the depth.
        VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        viewInfo.image = postScene.depth.image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = depthFormat;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        made = vkCreateImageView(device, &viewInfo, nullptr, &postDepthView) == VK_SUCCESS;
    }

    if (!made) {
        spdlog::error("Vulkan: the post shaders' images could not be made; drawing without post shaders");
        DestroyPostTargets(true);
        return false;
    }

    for (Image* image : {&postScene.color, &postWork.color, &postSpare, &postMask}) {
        image->slot = AllocateTextureSlot(false);
        WriteTextureSlot(*image, false);
    }

    if (postDepthView != VK_NULL_HANDLE) {
        Image depthView;
        depthView.view = postDepthView;
        depthView.slot = postDepthSlot = AllocateTextureSlot(false);
        WriteTextureSlot(depthView, false);
    }

    postScene.width = postWork.width = width;
    postScene.height = postWork.height = height;
    return true;
}

void Vulkan::DestroyPostTargets(const bool deferred) {
    // The view before the image it views.
    if (postDepthView != VK_NULL_HANDLE) {
        const VkImageView view = postDepthView;
        if (deferred) {
            FreeTextureSlot(postDepthSlot, false);
            DeferDelete([this, view] { vkDestroyImageView(device, view, nullptr); });
        }
        else vkDestroyImageView(device, view, nullptr);
    }
    postDepthView = VK_NULL_HANDLE;
    postDepthSlot = UINT32_MAX;

    for (Image* image : {&postScene.color, &postScene.depth, &postWork.color, &postWork.depth, &postSpare, &postMask}) {
        if (deferred) DeferDestroyImage(*image);
        else DestroyImage(*image);
    }

    postScene = {};
    postWork = {};
    postSpare = {};
    postMask = {};
}

void Vulkan::DestroyPostShaders() {
    // At shutdown, with the device idle. DestroyPrograms destroys the pipelines.
    DestroyPostTargets(false);
    DestroyVertexPrograms();

    const auto destroyModules = [this](const std::unique_ptr<Program>& retired) {
        if (retired == nullptr) return;
        vkDestroyShaderModule(device, retired->vertex, nullptr);
        vkDestroyShaderModule(device, retired->fragment, nullptr);
    };

    for (auto& [shader, entry] : postPrograms) destroyModules(entry.program);
    destroyModules(postCopyProgram);

    for (auto& [texture, entry] : postTextures) DestroyImage(entry.image);
    postTextures.clear();

    // The pipelines' keys still hold these addresses; nothing looks them up again.
    postPrograms.clear();
    postCopyProgram.reset();
    postCopyTried = false;
    postFramePrograms.clear();
    postFrameShaders.clear();
}

void Vulkan::DrawPostTriangle() {
    state.depthTest = false;
    state.depthWrite = false;
    state.blend = false;
    state.cull = VK_CULL_MODE_NONE;
    state.stencilTest = false;
    state.scissorTest = false;
    state.polygonOffset = false;
    state.clipDistance = false;
    state.colorMask = 0xF;
    wireframe = false;

    const Target target = CurrentTarget();
    SetViewport(target.width, target.height);

    Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 3);
}

void Vulkan::SetMaskWrites(const bool on) {
    state.maskWrite = on;
}

bool Vulkan::BeginPostFrame() {
    postFramePrograms.clear();
    postFrameShaders.clear();
    maskFrameActive = false;
    state.maskWrite = false;

    const std::vector<std::string> stack = PostShaders::ActiveStack(useEditorCamera);
    if (stack.empty()) return false;

    ZoneScopedN("Begin Post Shaders");
    ProfileZone("post_shaders");

    for (const std::string& shader : stack)
        if (PostShaderProgram* entry = AcquirePostProgram(shader)) {
            postFramePrograms.push_back(entry);
            postFrameShaders.push_back(shader);
        }

    if (postFramePrograms.empty()) return false;

    if (!postCopyTried) {
        postCopyTried = true;
        postCopyProgram = LoadProgram("Post Copy", "Post/Post.vs.glsl", "Post/Copy.fs.glsl", nullptr, {});
    }

    if (postCopyProgram == nullptr || !EnsurePostTargets(screenWidth, screenHeight)) {
        postFramePrograms.clear();
        postFrameShaders.clear();
        return false;
    }

    // Cleared as BeginFrame clears the real target.
    Commands();
    EndRendering();
    postOriginalTarget = activePanelTarget;
    activePanelTarget = &postScene;

    // The mask only when one of the shaders reads it.
    for (const PostShaderProgram* entry : postFramePrograms) maskFrameActive |= entry->usesMask;
    maskFrameActive = maskFrameActive && independentBlendSupported;
    postScene.mask = maskFrameActive ? &postMask : nullptr;

    BeginRendering(true, {1.0f, 1.0f, 1.0f, 1.0f}, true);

    if (!rendering) {
        activePanelTarget = postOriginalTarget;
        postOriginalTarget = nullptr;
        postFramePrograms.clear();
        postFrameShaders.clear();
        postScene.mask = nullptr;
        maskFrameActive = false;
        return false;
    }

    return true;
}

void Vulkan::RunPostShaders(const ComponentCamera& camera, const Vector3& eye) {
    if (postFramePrograms.empty()) return;

    ZoneScopedN("Post Shaders");

    VkCommandBuffer commands = Commands();
    EndRendering();

    const DrawState savedState = state;
    const bool savedWireframe = wireframe;

    const Vector3 viewForward = CameraSystem::ViewForward(camera.view);
    const Matrix4 inverseView = Matrix4::Invert(camera.view).value_or(Matrix4::Identity());
    const Matrix4 inverseProjection = Matrix4::Invert(camera.projection).value_or(Matrix4::Identity());

    // The editor's view stops game time, so it animates with real time.
    const float time = static_cast<float>(useEditorCamera ? GameTime::timeInSeconds : GameTime::time);
    const float deltaTime = useEditorCamera ? GameTime::unscaledDeltaTime : GameTime::deltaTime;

    // uDepth: the world's depth, or the black placeholder (slot 0) if this GPU can't sample it.
    if (postDepthSlot != UINT32_MAX) Transition(commands, postScene.depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    Image depthImage;
    depthImage.slot = postDepthSlot;

    // The mask is done: read from here on, and what's drawn after the post
    // shaders (editor overlays) draws to colour alone.
    postScene.mask = nullptr;
    if (maskFrameActive) Transition(commands, postMask, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    Image* input = &postScene.color;

    for (size_t index = 0; index < postFramePrograms.size(); ++index) {
        const PostShaderProgram& entry = *postFramePrograms[index];
        const std::string& shader = postFrameShaders[index];

        Transition(commands, *input, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

        activePanelTarget = &postWork;
        BeginRendering(false, {}, false);

        UseProgram(entry.program.get());
        SetTexture("uScene", input, SAMPLER_LINEAR_CLAMP);
        SetTexture("uDepth", &depthImage, SAMPLER_NEAREST_CLAMP);
        // Without the mask (the GPU can't draw it): the black placeholder (slot 0), so every mask reads 0.
        Image noMask;
        noMask.slot = 0;
        SetTexture("uMask", maskFrameActive ? &postMask : &noMask, SAMPLER_NEAREST_CLAMP);
        SetVec2("uResolution", static_cast<float>(postScene.width), static_cast<float>(postScene.height));
        SetFloat("uTime", time);
        SetFloat("uDeltaTime", deltaTime);
        SetVec3("uCameraPosition", eye.x, eye.y, eye.z);
        SetVec3("uCameraForward", viewForward.x, viewForward.y, viewForward.z);
        SetFloat("uFov", CameraSystem::DrawnFov(camera));
        SetMat4RowMajor("uView", camera.view.Data());
        SetMat4RowMajor("uProjection", camera.projection.Data());
        SetMat4RowMajor("uInverseView", inverseView.Data());
        SetMat4RowMajor("uInverseProjection", inverseProjection.Data());

        for (const PostShaders::UserUniform& uniform : entry.uniforms) {
            const PostShaders::UniformValue* set = PostShaders::FindParam(shader, uniform.name);
            const float* v = (set != nullptr ? *set : uniform.startValue).v;
            const char* name = uniform.name.c_str();

            switch (uniform.type) {
                case PostShaders::UniformType::Float: SetFloat(name, v[0]); break;
                case PostShaders::UniformType::Vec2: SetVec2(name, v[0], v[1]); break;
                case PostShaders::UniformType::Vec3: SetVec3(name, v[0], v[1], v[2]); break;
                case PostShaders::UniformType::Vec4: SetVec4(name, v[0], v[1], v[2], v[3]); break;
                case PostShaders::UniformType::Int: SetInt(name, static_cast<int>(v[0])); break;
                case PostShaders::UniformType::Bool: SetInt(name, v[0] != 0.0f ? 1 : 0); break;
                case PostShaders::UniformType::Texture:
                    // Pixel-exact; none (slot 0) reads black.
                    SetTexture(name, AcquirePostTexture(PostShaders::TextureFor(shader, uniform)), SAMPLER_NEAREST_CLAMP);
                    break;
            }
        }

        DrawPostTriangle();
        EndRendering();

        // The picture this shader drew is the next one's input.
        std::swap(postWork.color, postSpare);
        input = &postSpare;
    }

    // The result becomes postScene's picture, whose depth what's drawn next
    // tests against: the two change places instead of being copied.
    std::swap(postScene.color, postSpare);
    activePanelTarget = &postScene;
    BeginRendering(false, {}, false);

    // The scene's state again, for the editor overlays after this.
    state = savedState;
    wireframe = savedWireframe;
    UseProgram(projectionProgram);
    SetSceneCamera(camera, eye);
}

void Vulkan::EndPostFrame() {
    if (postFramePrograms.empty()) return;

    VkCommandBuffer commands = Commands();
    EndRendering();
    Transition(commands, postScene.color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    const DrawState savedState = state;
    const bool savedWireframe = wireframe;
    Program* savedProgram = program;

    activePanelTarget = postOriginalTarget;
    postOriginalTarget = nullptr;
    BeginRendering(false, {}, false);

    UseProgram(postCopyProgram.get());
    SetTexture("uScene", &postScene.color, SAMPLER_NEAREST_CLAMP);
    DrawPostTriangle();

    state = savedState;
    wireframe = savedWireframe;
    UseProgram(savedProgram);

    postFramePrograms.clear();
    postFrameShaders.clear();
    maskFrameActive = false;
}
