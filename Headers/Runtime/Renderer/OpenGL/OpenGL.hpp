#ifndef TILKY_ENGINE_OPENGLRENDERER_HPP
#define TILKY_ENGINE_OPENGLRENDERER_HPP

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glad/glad.h>
#include <SDL3/SDL.h>

#include "Headers/Runtime/Renderer/PostShaders.hpp"
#include "Headers/Runtime/Renderer/RendererCore.hpp"
#include "Headers/Runtime/Renderer/Shader.hpp"

#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Math/Vector/Vector4.hpp"
#include "Headers/Map/Gateways.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Level.hpp"

struct Texture;

namespace ModelLoader {
    struct ModelData;
}

namespace OpenGLRendererInternal {
    // The GPU structs and constants are shared with every backend.
    using namespace RendererGpu;

    inline constexpr SDL_WindowFlags WINDOW_FLAGS = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_MAXIMIZED;

    struct GpuMesh {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint ebo = 0;
        GLuint skinBuffer = 0; // ModelVertexSkin per vertex, 0 = no bones
        GLsizei indexCount = 0;
        unsigned materialIndex = 0;
    };

    struct GpuModelMaterial {
        Vector4 baseColor = {1.0f, 1.0f, 1.0f, 1.0f};
        GLuint texture = 0; // 0 = untextured
    };

    // One mesh placed by one model node, column major.
    struct GpuModelDraw {
        unsigned meshIndex = 0;
        float localMatrix[16]{};
        float localNormalMatrix[9]{};
    };

    // GPU resources of one model file, shared by every entity that uses it.
    // Vertex data is uploaded once and never changes.
    struct GpuModelAsset {
        std::vector<GpuMesh> meshes;
        std::vector<GpuModelMaterial> materials;
        std::vector<GLuint> textures;
        std::vector<GpuModelDraw> draws;
        ModelPose restPose; // only filled when the model has bones
        Uint64 lastUsedTicks = 0;
    };

    // A model on its way to the graphics card. The editor sends its textures a
    // few megabytes per frame: a big one at once is a visible pause.
    struct GpuModelUpload {
        std::shared_ptr<const ModelLoader::ModelData> model;
        std::vector<GLuint> textures; // the last one is unfinished while nextRow isn't 0
        int nextRow = 0;
        Uint64 lastUsedTicks = 0;
    };

    // Every entity using one asset this frame; their instances are contiguous
    // in the model SSBO starting at firstInstance.
    struct GpuModelBatch {
        const GpuModelAsset* asset = nullptr;
        GLint firstInstance = 0;
        GLsizei instanceCount = 0;
        int firstPose = -1; // into modelPartPoses, one per draw; -1 = placed by the draws themselves
        int firstBone = 0;  // into modelBones, where the pose's bones start
        ModelCulling culling = ModelCulling::BACKFACE;
    };

    // Filtering, mipmaps, anisotropy and LOD range for the texture bound to
    // `target`, following the level's texture setting. Shared by the atlas (a
    // GL_TEXTURE_2D_ARRAY, one layer per page, always clamped) and model
    // textures so both look the same; `wraps` sets the wraps and border
    // colour too (models).
    void ApplyTextureSampling(const TextureSampling& sampling, GLenum target = GL_TEXTURE_2D, bool wraps = false);
    // The bound GL_TEXTURE_2D_ARRAY atlas: one level, the min and mag filters
    // only (the shaders pick the mips, see RendererCore::AtlasMipSettings).
    void ApplyAtlasSampling(const TextureSampling& sampling);
}

class OpenGL final : public RendererCore {
public:
    OpenGL() = default;
    ~OpenGL() override = default;

    bool Initialize(std::string windowName, bool startHidden) override;
    void Shutdown() override;

    void SetWindowVisible(bool visible) override;
    void MakeCurrent() override;
    void SetVSync(int mode) override;
    void SetDrawMode(DrawMode mode) override;

    void BeginFrame() override;
    void Update(bool renderDebug, bool renderUI) override;
    void EndFrame() override;

    // On resize Window
    void OnResize(int width, int height) override;

    bool CreateMap() override;
    void ReloadMap() override;

    void DrawScreenRectangle(Vector2 position, Vector2 size, Vector4 color, const std::string& texture) override;

    // `color` 0..255, `rotation` in degrees.
    void DrawUIRectangle(const UISystem::ImageDraw& image, const Vector4& color, float rotation, const std::string& texture) const;

    [[nodiscard]] SDL_Window* GetWindow() const override {
        return window;
    }

    [[nodiscard]] const char* GetName() const override {
        return "OPENGL";
    }

    void BeginImGuiFrame() const override;
    void EndImGuiFrame() const override;

    bool InitImGuiBackend() override;
    void ShutdownImGuiBackend() override;
    void ImGuiBackendNewFrame() override;
    void RenderImGuiDrawData(ImDrawData* drawData, int width, int height) override;
    void RenderImGuiPlatformWindows() override;
    void ClearWindow(Vector4 color, int width, int height) override;

protected:
    [[nodiscard]] bool AtlasExists() const override;
    [[nodiscard]] int MaxAtlasPages() const override;
    void CreateAtlasGpu(int pageCount) override;
    void UploadAtlasPage(int page, const unsigned char* pixels) override;
    void FinishAtlasGpu(const TextureSampling& sampling) override;
    void UploadAtlasRegionGpu(int page, int x, int y, int width, int height, const unsigned char* pixels) override;
    void RefreshAtlasGpu(const TextureSampling& sampling) override;

    // ---- Shadows of Lights (OpenGLShadows.cpp) ----
    bool CreateShadowAtlas(int width, int height) override;
    void DestroyShadowAtlas() override;
    void BeginShadows() override;
    void EndShadows() override;
    void DrawShadowViews(const std::vector<ShadowView>& views, const Vector3& eye) override;
    GLuint shadowAtlas = 0;
    GLuint shadowFramebuffer = 0;
    [[nodiscard]] GLuint SceneFramebuffer() const; // what the frame is being drawn into
    // The texture unit of uShadowAtlas: past the ones the background and
    // models use, so it stays bound for every view.
    static constexpr GLint SHADOW_ATLAS_UNIT = 8;
    bool wireframe = false; // SetDrawMode

    // The level's UI Sprites and Texts over what's drawn (the end of Update).
    // `automap` (if any) goes over the UI Sprites with a negative Draw
    // Order and under the rest.
    void DrawLevelUI(Level& level, const Editor2D::Frame* automap = nullptr, int uiPass = 0);
public:
    void DrawLoadingScreen(Level& uiLevel) override;
protected:
    void DestroyAtlasGpu() override;

    unsigned UploadTextureGpu(const void* pixels, int width, int height) override;
    void DestroyTextureGpu(unsigned id) override;
    [[nodiscard]] ImTextureID TextureImGuiID(unsigned id) const override;

    void AddGlyphPageGpu() override;
    void UploadGlyphGpu(int page, int x, int y, int width, int height, const unsigned char* coverage) override;
    void DestroyGlyphPagesGpu() override;
    void BeginTextGpu(Vector4 color) override;
    void DrawGlyphsGpu(int page, const std::vector<float>& vertices) override;
    void EndTextGpu() override;

private:
    using GpuEditorGizmo = RendererGpu::GpuEditorGizmo;
    using GpuModelAsset = OpenGLRendererInternal::GpuModelAsset;
    using GpuModelBatch = OpenGLRendererInternal::GpuModelBatch;

    SDL_Window* window = nullptr;
    SDL_GLContext glContext = nullptr;
    // Play's overlays (the runtime editor draws in the editor's context).
    // Stays nullptr in the standalone game, which has no ImGui.
    ImGuiContext* imguiContext = nullptr;
    bool windowShownOnce = false;

    GLuint VAO = 0;
    GLuint wallSSBO = 0;
    GLuint sectorFloorSSBO = 0;
    GLuint lightSSBO = 0;
    GLuint lightListSSBO = 0;
    std::vector<RendererGpu::GpuLight> uploadedLights;
    std::vector<std::int32_t> uploadedLightLists;
    void UploadLights();

    GLuint textVAO = 0;
    GLuint textVBO = 0;

    GLuint uiVAO = 0;
    GLuint uiVBO = 0;
    GLuint uiEBO = 0;

    // The world's program: the engine's own (baseProjectionShader) or, while
    // a vertex shader runs, its program (SelectWorldProgram, each frame).
    std::unique_ptr<Shader> baseProjectionShader;
    Shader* projectionShader = nullptr;
    // The program the *Uniform locations below were looked up in (0: none).
    GLuint sceneUniformsProgram = 0;
    std::unique_ptr<Shader> textShader;
    std::unique_ptr<Shader> uiShader;
    std::unique_ptr<Shader> backgroundShader;

    GLint renderModeUniform = -1;
    GLint viewUniform = -1;
    GLint projectionUniform = -1;

    // ---- Text (OpenGLText.cpp) ----
    std::vector<GLuint> glyphPages; // GL_TEXTURE_2D, GL_R8
    bool textDepthWasEnabled = false;
    bool textBlendWasEnabled = false;

    // What this context has on, for what puts it back after: asking OpenGL
    // (glIsEnabled) makes the CPU wait for the driver. These are the only
    // places in the engine that switch them.
    mutable bool depthTestOn = false;
    mutable bool blendOn = false;
    mutable bool cullFaceOn = false;
    static void Switch(const GLenum capability, bool& now, const bool on) {
        if (on) glEnable(capability);
        else glDisable(capability);
        now = on;
    }
    void SetDepthTest(const bool on) const { Switch(GL_DEPTH_TEST, depthTestOn, on); }
    void SetBlend(const bool on) const { Switch(GL_BLEND, blendOn, on); }
    void SetCullFace(const bool on) const { Switch(GL_CULL_FACE, cullFaceOn, on); }

    GLuint flatSSBO = 0;
    GLuint spriteSSBO = 0;
    GLuint sectorSSBO = 0;
    GLuint colliderSSBO = 0;
    GLuint entityMarkerSSBO = 0;
    GLuint editorGizmoSSBO = 0;

    GLuint modelSSBO = 0;
    GLsizeiptr modelSSBOCapacity = 0;
    GLuint modelBoneSSBO = 0;

    GLint modelInstanceOffsetUniform = -1;
    GLint modelLocalUniform = -1;
    GLint modelLocalNormalUniform = -1;
    GLint modelFirstBoneUniform = -1;
    GLint modelBaseColorUniform = -1;
    GLint modelHasTextureUniform = -1;
    GLint modelTextureUniform = -1;
    GLint cameraWorldPosUniform = -1;
    GLint tanHalfFovYUniform = -1;
    GLint fullbrightUniform = -1;
    GLint distanceLightStartUniform = -1;
    GLint distanceLightEndUniform = -1;
    GLint distanceLightDarkestUniform = -1;
    GLint wallEdgeShadingUniform = -1;
    GLint viewportSizeUniform = -1;

    GLint flatInstanceOffsetUniform = -1;

    GLint clipPlaneUniform = -1;
    GLint gatewayCornersUniform = -1;
    GLint gatewayFarDepthUniform = -1;

    // The window got a stencil buffer. Without one gateways draw black.
    bool hasStencil = false;

    // Keyed by ComponentModel::fileName. Assets nobody used for
    // MODEL_UNUSED_LIFETIME_MS are released; failed loads are remembered so a
    // broken reference is not retried every frame (cleared by
    // RefreshTexturesFromLevel, the editor's "assets may have changed" signal).
    std::unordered_map<std::string, GpuModelAsset> modelAssets;
    TextureSampling modelTextureSetting;
    // The atlas's filters for walls, flats and sprites (UseAtlasSampling), by
    // TextureUse: sampler objects, which override the atlas texture's own
    // while bound. Made and updated when used, which UI drawing (const) does too.
    static constexpr size_t ATLAS_USE_COUNT = static_cast<size_t>(TextureUse::Models);
    mutable std::array<GLuint, ATLAS_USE_COUNT> atlasSamplers{};
    mutable std::array<TextureSampling, ATLAS_USE_COUNT> atlasSamplings;

    std::vector<GpuModelInstance> gpuModelInstances;
    std::vector<GpuModelInstance> uploadedModelInstances;
    std::vector<GpuModelBatch> modelBatches;
    std::vector<ModelPartPose> modelPartPoses;
    std::vector<ModelBone> modelBones;

    GLuint atlasTexture = 0; // GL_TEXTURE_2D_ARRAY, one ATLAS_SIZE layer per page
    GLuint textureRegionSSBO = 0;

    bool InitializeOpenGL();

    bool InitSDL(const std::string& windowName, bool startHidden);
    bool InitImGui(); // editor only; not defined in the standalone game
    bool InitProjection();
    bool InitUI();
    bool InitText();

    // glBufferData of `bytes` into `buffer`, bound at `binding`.
    static void UploadSSBO(GLuint buffer, GLuint binding, const void* data, size_t bytes);

    // OpenGLModel.cpp
    void BuildGpuModels();
    void DrawGpuModels() const;
    GpuModelAsset* AcquireModelAsset(const std::string& fileName);

    std::unordered_map<std::string, OpenGLRendererInternal::GpuModelUpload> modelUploads;
    int framesUntilThreadStall = 3; // see EndFrame
    size_t modelUploadBudget = 0; // bytes of texture left for this frame
    // False when it has to go on next frame.
    bool UploadModelTextures(const std::string& fileName, OpenGLRendererInternal::GpuModelUpload& upload);
    void ReleaseUnusedModelAssets(Uint64 nowTicks);
    void ApplyModelTextureSampling(const TextureSampling& setting);
    // The atlas on unit 0 as the level's setting for `use` (not Models) has
    // it, for the program in use, until another use or EndAtlasSampling.
    // `mipUniform` is the program's uAtlasMip. OpenGLTexture.cpp.
    void UseAtlasSampling(TextureUse use, GLint mipUniform) const;
    static void EndAtlasSampling();
    void DestroyAllModelAssets();

    void RefreshFlatTrianglesIfLayoutChanged();

    // ---- GPU wall build (OpenGLWallBuild.cpp) ----
    // Shaders/Rendering/WallBuild.cs.glsl cuts the level's walls into the
    // pieces in wallSSBO once a frame and fills wallCommandBuffer's indirect
    // draw; every view (gateways too) draws those.
    GLuint wallBuildProgram = 0;
    bool wallBuildTried = false;
    GLint wallBuildPassUniform = -1;
    GLint wallBuildCountUniform = -1;
    GLint wallBuildCapacityUniform = -1;
    GLint wallBuildFullbrightUniform = -1;
    GLint wallBuildContrastUniform = -1;
    GLuint wallInputSSBO = 0;
    GLuint wallSectorSSBO = 0;
    GLuint wallOffsetSSBO = 0;
    GLuint wallPrebuiltSSBO = 0;
    GLuint wallCommandBuffer = 0;
    GLuint sectorVisibleSSBO = 0;
    GLsizeiptr wallSSBOCapacity = 0; // bytes
    // The level walls this frame's build covered (0: no walls to draw).
    size_t builtWallCount = 0;
    // The current program's uCullWalls (LookUpSceneUniforms).
    GLint cullWallsUniform = -1;
    // Runtime editor gizmos (RenderEditorGizmoVertex).
    GLint gizmoKindUniform = -1;
    GLint gizmoFirstUniform = -1;
    GLint gizmoEyeUniform = -1;
    GLint gizmoForwardUniform = -1;
    GLint gizmoWorldPerPixelUniform = -1;

    bool InitWallBuild();
    void BuildWallsOnGpu();
    // The pieces BuildWallsOnGpu made, one indirect draw.
    void DrawWallPieces() const;
    // This view's sector visibility for the wall culling in `program`
    // (uniform location `cullUniform`).
    void SetWallCulling(GLint cullUniform);
    void DestroyWallBuild();

    void DrawFlats() const;

    // OpenGLUpdate.cpp: one view of the world - the camera's own, or one
    // seen through a gateway. The view's uniforms, then flats, walls,
    // models and sprites as the current visibility allows.
    void SetSceneCamera(const ComponentCamera& camera, const Vector3& eye) const;
    void SetupSceneShader(const Level& level, const ComponentCamera& camera, const Vector3& eye);
    void DrawSceneGeometry();

    // The models under `camera` with Draw As View Model on, over what's drawn
    // so far. With post shaders into postScene, and their depth and stencil
    // are postViewModelDepth: the shaders and the editor's overlays still get
    // the world's. Without, the target's own is cleared for them.
    void DrawViewModels(const Level& level, const ComponentCamera& camera, const Vector3& eye);
    // The stencil the UI tests against the view models with (IsBehindViewModels).
    void TestViewModelStencil(bool on) const;

    // OpenGLGateway.cpp: everything seen through the gateways visible in
    // the view (recursively, Rendering > Gateway Depth deep), into the
    // stencil buffer's `stencilRef` area of the screen.
    void DrawGatewayViews(const Level& level, const GatewayView& view, int stencilRef, int& passesLeft);
    // The opening as a box reaching a little behind its wall, so a camera
    // right at the wall still has its view through it. farDepth puts it at
    // the far plane instead of where it is. Not whole: its front face alone.
    void DrawGatewayBox(const Gateways::Opening& opening, float depthBehind, bool farDepth, bool whole) const;
    void SetGatewayClip(const GatewayView& view) const;

    // ---- Automap seen pass (OpenGLUpdate.cpp) ----
    // One pass in flight at a time: its flags are read once its fence has
    // passed, and only then is the next one drawn.
    std::unique_ptr<Shader> wallSeenShader;
    bool wallSeenInitTried = false;
    bool wallSeenReady = false;
    GLuint wallSeenSSBO = 0;
    GLsizeiptr wallSeenCapacity = 0;
    GLsync wallSeenFence = nullptr;
    WallSeenPass wallSeenPending;
    std::vector<std::uint32_t> wallSeenFlags;

    bool InitWallSeenPass();
    // Over the main view, after its geometry, with its camera.
    void DrawWallSeenPass(const ComponentCamera& camera, const Vector3& eye);
    // Applies the pass in flight once the GPU is done with it.
    void CollectWallSeenPass();
    void DestroyWallSeenPass();

    // In game, when there's no active camera or its entity is disabled: a
    // black screen saying so.
    void DrawNoCameraScreen();

    // ---- Post shaders (OpenGLPostShaders.cpp) ----
    // A project's Shader asset, compiled. On a failed recompile the last
    // working program stays.
    struct PostShaderProgram {
        GLuint program = 0;
        PostShaders::SourceWatch watch; // the text `program` was built from (or last tried)
        std::vector<PostShaders::UserUniform> uniforms;
        std::vector<GLint> uniformLocations; // one per uniforms entry
        GLint scene = -1, depth = -1, mask = -1, resolution = -1, time = -1, deltaTime = -1;
        bool usesMask = false; // calls SurfaceMask
        GLint cameraPosition = -1, cameraForward = -1, fov = -1;
        GLint view = -1, projection = -1, inverseView = -1, inverseProjection = -1;
    };

    std::unordered_map<std::string, PostShaderProgram> postPrograms;

    // Images the post shaders' texture uniforms read, by asset path; loaded
    // the first time one is used and again when the file changes. 0 = the
    // file couldn't be read (the uniform reads black).
    struct PostTexture {
        GLuint texture = 0;
        PostShaders::TextureWatch watch;
    };
    std::unordered_map<std::string, PostTexture> postTextures;
    GLuint AcquirePostTexture(const std::string& texture);

    // The world is drawn into postScene (colour + depth/stencil textures),
    // the shaders go back and forth between postPing[0/1], and the result
    // changes places with postScene's for what's drawn after them, then goes onto the
    // real target at the end of Update.
    GLuint postSceneFramebuffer = 0;
    GLuint postSceneColor = 0;
    GLuint postSceneDepth = 0;
    GLuint postPingFramebuffer[2] = {};
    GLuint postPingColor[2] = {};
    // The shader mask (post shaders' SurfaceMask): postScene's second colour
    // attachment, an R8 Shader Mask / 255 per pixel. Drawn into only while
    // maskFrameActive (a post shader of the frame reads it) and only by the
    // world and UI sprites (SetMaskWrites); everything else draws to colour
    // alone.
    GLuint postSceneMask = 0;
    bool maskFrameActive = false;
    void SetMaskWrites(bool on) const;
    // The Draw Only To Mask objects, after the rest of DrawSceneGeometry.
    void DrawMaskOnlyPass();
    // postScene's colour and mask with the view models' own depth and
    // stencil. Made the first time a frame has both.
    GLuint postViewModelFramebuffer = 0;
    GLuint postViewModelDepth = 0;
    bool EnsurePostViewModelTarget();
    int postTargetWidth = 0;
    int postTargetHeight = 0;
    GLuint postVAO = 0;

    // This frame's: the programs to run, and the framebuffer they draw over.
    std::vector<const PostShaderProgram*> postFramePrograms;
    std::vector<std::string> postFrameShaders; // their Shader assets, for Lua's values
    GLuint postOriginalFramebuffer = 0;

    PostShaderProgram* AcquirePostProgram(const std::string& shader);
    void CompilePostProgram(PostShaderProgram& entry, const std::string& shader);
    bool EnsurePostTargets(int width, int height);
    void DestroyPostTargets();
    void DestroyPostShaders();
    // True if any post shader runs this frame; the world then draws into postScene.
    bool BeginPostFrame();
    // Runs them over postScene and leaves postScene bound with their result.
    void RunPostShaders(const ComponentCamera& camera, const Vector3& eye);
    // Copies postScene onto the real target and binds that again.
    void EndPostFrame();

    // ---- The vertex shader (OpenGLPostShaders.cpp, see PostShaders.hpp) ----
    // A vertex shader's world program, and its automap seen-pass program
    // (made when the automap first needs it). A failed recompile keeps the
    // last working ones.
    struct VertexShaderProgram {
        std::unique_ptr<Shader> world;
        std::unique_ptr<Shader> wallSeen;
        bool wallSeenTried = false;
        bool usesClock = false;
        std::uint32_t build = 0; // vertexShaderBuilds when it was compiled
        std::string vertexSource; // what `world` was built from, for wallSeen
        PostShaders::SourceWatch watch;
        std::vector<PostShaders::UserUniform> uniforms;
    };

    std::unordered_map<std::string, VertexShaderProgram> vertexPrograms;
    // The one this frame draws with (nullptr: the engine's own program).
    VertexShaderProgram* frameVertexProgram = nullptr;
    std::string frameVertexShader;

    VertexShaderProgram* AcquireVertexProgram(const std::string& shader);
    void CompileVertexProgram(VertexShaderProgram& entry, const std::string& shader);
    void DestroyVertexPrograms();
    // Picks the world program for this view (and looks its uniforms up when
    // it changed). Before projectionShader->use() in SetupSceneShader.
    void SelectWorldProgram();
    // The per-program uniform locations (renderModeUniform ...).
    void LookUpSceneUniforms();
    // uTime, uDeltaTime and the vertex shader's own values, into `program`
    // (in use). Nothing without a vertex shader this frame.
    void SetVertexShaderUniforms(const Shader& program) const;
    [[nodiscard]] WorldVertexShader FrameVertexShader() const override;
    // The seen pass's program for this frame's vertex shader (nullptr: use the
    // engine's own).
    const Shader* FrameWallSeenProgram();

public:
    void PreparePostShaders(const std::vector<std::string>& shaders) override;

private:
    // Which UI DrawLevelUI draws: everything, or the ones in / out of the
    // post shaders (Entity "Affected by Post Shaders").
    enum class UIPass { All, AffectedByPostShaders, NotAffectedByPostShaders };

    // OpenGLBackground.cpp: the level's sky, drawn before the world.
    void DrawBackground(const ComponentCamera& camera, const SkySettings& sky);
    GLuint GetSkyTextureID(const std::string& fileName, GLint wrapS, GLint wrapT, Vector2* outSize);

    bool InitializeFont();

    // 2D editor canvas (OpenGLEditor2D.cpp). Made on the first
    // DrawEditor2D, so the game never builds them. Present in every build
    // so the class layout is the same in editor and standalone objects.
    enum Editor2DPass { EDITOR2D_SECTOR, EDITOR2D_WALL, EDITOR2D_LINEDEF, EDITOR2D_ENTITY, EDITOR2D_COLLIDER, EDITOR2D_OVERLAY, EDITOR2D_PASS_COUNT };
    enum Editor2DBuffer { EDITOR2D_BUFFER_SECTORS, EDITOR2D_BUFFER_SECTOR_TRIANGLES, EDITOR2D_BUFFER_SECTOR_FLAGS,
                          EDITOR2D_BUFFER_WALLS, EDITOR2D_BUFFER_WALL_FLAGS, EDITOR2D_BUFFER_LINEDEFS, EDITOR2D_BUFFER_LINEDEF_FLAGS,
                          EDITOR2D_BUFFER_ENTITIES, EDITOR2D_BUFFER_ENTITY_FLAGS, EDITOR2D_BUFFER_COLLIDERS, EDITOR2D_BUFFER_COLLIDER_FLAGS,
                          EDITOR2D_BUFFER_OVERLAY, EDITOR2D_BUFFER_LABEL_OVERLAY, EDITOR2D_BUFFER_COUNT };
    GLuint editor2DPrograms[EDITOR2D_PASS_COUNT] = {};
    GLuint editor2DBuffers[EDITOR2D_BUFFER_COUNT] = {};
    GLuint editor2DVAO = 0;
    GLuint editor2DSamplerRepeat = 0;
    GLuint editor2DSamplerClamp = 0;
    bool editor2DInitTried = false;
    bool editor2DReady = false;

    bool InitEditor2D();
    void DestroyEditor2D();

    // The editor panels' offscreen targets (OpenGL.cpp), one per
    // PanelTarget. In every build, like the 2D editor's members, so the
    // layout is the same everywhere.
    struct PanelTargetBuffers {
        GLuint framebuffer = 0;
        GLuint colorTexture = 0;
        GLuint depthStencil = 0;
        int width = 0;
        int height = 0;
    };

    PanelTargetBuffers panelTargets[static_cast<int>(PanelTarget::Count)];
    // The bound one, or nullptr while drawing to the window.
    const PanelTargetBuffers* activePanelTarget = nullptr;

    static void DestroyPanelTarget(PanelTargetBuffers& target);
    void DestroyPanelTargets();
    // screenWidth/screenHeight for this frame: the panel target's size while
    // one is bound, else the window's. False if the window size can't be read.
    bool UpdateScreenSize();
    void DrawEditor2DOverlay(const Editor2D::Frame& frame, int layer);
    // The labels of one Layer (Layer::Count = those drawn after everything).
    void DrawEditor2DLabels(const Editor2D::Frame& frame, int layer, const Editor2D::LabelBatch& batch);
    void SetEditor2DClip(const Editor2D::Frame& frame, bool clip);
    GLuint Editor2DTexture(const std::string& fileName);

public:
    void DrawEditor2D(const Editor2D::Frame& frame) override;
    void BeginPanelTarget(PanelTarget target, int width, int height) override;
    void EndPanelTarget() override;
    [[nodiscard]] PanelImage GetPanelImage(PanelTarget target) const override;
};

#endif