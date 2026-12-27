#ifndef TILKY_ENGINE_IRENDERER_HPP
#define TILKY_ENGINE_IRENDERER_HPP

#include <imgui.h>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Runtime/Renderer/SurfaceMetaData.hpp"

struct Level;

namespace Editor2D {
    struct Frame;
}

class IRenderer {
public:
    virtual ~IRenderer() = default;

    // startHidden: the engine creates the game window once at launch and
    // shows it with SetWindowVisible(true) for each Play session.
    virtual bool Initialize(std::string windowName, bool startHidden) = 0;
    virtual void Shutdown() = 0;

    virtual void SetWindowVisible(bool visible) = 0;

    // Makes this renderer's graphics and ImGui contexts current. The editor
    // keeps its own alive next to them, so call this before using either.
    virtual void MakeCurrent() = 0;

    // Swap interval of the game window: 1 VSync, -1 adaptive VSync, 0 off.
    // Call with this renderer's context current (after MakeCurrent()).
    virtual void SetVSync(int mode) = 0;

    enum class DrawMode : bool {
        WIREFRAME = false,
        SOLID = true
    };

    virtual void SetDrawMode(DrawMode mode) = 0;

    // Session state that shouldn't outlive one Play / runtime editor session.
    void EndSession() {
        useEditorCamera = false;
        DestroyEditorCamera();
        ClearSurfaceMarks();
        fullbright = false;
        entityMarkers = EntityMarkers::Off;
        automapFrame = nullptr;
        SetWallSeenTracking(false);
    }

    virtual void BeginFrame() = 0;
    virtual void Update(bool renderDebug, bool renderUI) = 0;
    virtual void EndFrame() = 0;

    // No-ops in the standalone game, which draws nothing with ImGui. They
    // are declared there too so both executables share one IRenderer layout.
    virtual void BeginImGuiFrame() const = 0;
    virtual void EndImGuiFrame() const = 0;

    int screenWidth = 1600, screenHeight = 900;
    virtual void OnResize(int width, int height) = 0;

    [[nodiscard]] virtual const char* GetName() const = 0;
    [[nodiscard]] virtual SDL_Window* GetWindow() const = 0;

    virtual int CreateTexture(const std::string& fileName) = 0;
    // The editor: redoes the textures of materials (.mat) edited since the
    // last call. Before anything of the frame is drawn.
    virtual void UpdateMaterialTextures() {}

    virtual void RefreshTexturesFromLevel() = 0;

    // RefreshTexturesFromLevel, but only when the level now uses a texture
    // the renderer doesn't have yet - cheap enough to call after every edit.
    // Renderers without a cheaper check just refresh.
    virtual void RefreshTexturesIfLevelNeedsNew() {
        RefreshTexturesFromLevel();
    }

    // Re-reads every image whose file was written since it was loaded (a
    // WAD swap overwriting the template's pictures), then rebuilds the atlas,
    // so previews and the level show the new pictures. Editor only.
    virtual void ReloadChangedTextureFiles() {
        RefreshTexturesFromLevel();
    }

    // The engine's first texture atlas is built in the background, so the
    // editor opens at once; the 3D view shows untextured surfaces until it
    // is in. The exported game builds it before its first frame instead.
    struct BackgroundLoadProgress {
        bool listed = false; // false while the Assets folder is still being scanned
        size_t total = 0;
        size_t done = 0;
    };

    // Builds the atlas once its images are decoded. Once a frame, on the
    // main thread, with this renderer current.
    virtual void UpdateBackgroundLoad() {}
    // Waits for the atlas and builds it. Play does, so it never starts untextured.
    virtual void FinishBackgroundLoad() {}

    // An exported game's level change: the next level's images decode on
    // worker threads while the loading screen shows (DrawLoadingScreen,
    // between BeginFrame and EndFrame); the atlas build after
    // FinishTexturePreload finds them decoded. Progress is done / total.
    virtual void BeginTexturePreload(const std::vector<std::string>& /*imageNames*/) {}
    [[nodiscard]] virtual std::pair<size_t, size_t> TexturePreloadProgress() const { return {0, 0}; }
    virtual void FinishTexturePreload() {}
    // A black screen with `uiLevel`'s UI over it.
    virtual void DrawLoadingScreen(Level& /*uiLevel*/) {}
    [[nodiscard]] virtual bool IsBackgroundLoading() const { return false; }
    [[nodiscard]] virtual BackgroundLoadProgress GetBackgroundLoadProgress() const { return {}; }

    virtual void RenderTextRaw(const std::string& text, Vector2 position, Vector2 scale, Vector3 color) = 0;

    // Text in a project font (relative to Assets, empty = the default font)
    // at `pixelSize` screen pixels. Characters the font lacks come from the
    // default font.
    struct FontMetrics {
        float ascender = 0.0f;   // baseline below the top of a line
        float lineHeight = 0.0f; // baseline to baseline
    };
    [[nodiscard]] virtual FontMetrics GetFontMetrics(const std::string& font, float pixelSize) = 0;

    // Width of one line of text (no line breaks), in pixels.
    [[nodiscard]] virtual float MeasureTextLine(const std::string& font, float pixelSize, const std::string& text) = 0;

    // One line of text with its baseline starting at `baseline`. RGBA 0..1.
    virtual void DrawTextLine(const std::string& font, float pixelSize, const std::string& text,
                              Vector2 baseline, Vector4 color) = 0;

    // A screen rectangle from its top-left `position`, in pixels: `color`
    // (RGBA 0..1) times `texture`, or solid with an empty texture.
    virtual void DrawScreenRectangle(Vector2 position, Vector2 size, Vector4 color, const std::string& texture) = 0;

    virtual bool CreateMap() = 0;

    // Rebuilds the map's GPU data and textures for a level that replaced
    // the current one while the game runs (Game.LoadLevel). Call after
    // CreateMap() has run once.
    virtual void ReloadMap() = 0;

    void SetUseEditorCamera(const bool enabled) {
        useEditorCamera = enabled;

        if (useEditorCamera) CreateEditorCamera();
    }

    [[nodiscard]] bool IsUsingEditorCamera() const {
        return useEditorCamera;
    }

    [[nodiscard]] ComponentCamera* GetEditorCamera() {
        CreateEditorCamera();
        return editorCamera;
    }

    [[nodiscard]] ComponentTransform* GetEditorCameraTransform() {
        CreateEditorCamera();
        return editorCameraTransform;
    }

    [[nodiscard]] virtual ImTextureID GetImGuiTextureID(const std::string& fileName) {
        return static_cast<ImTextureID>(0);
    }

    // Draws a 2D editor canvas (map editor / UI editor) into the bound
    // framebuffer, clearing it first. Declared in the standalone game too, so
    // both executables share one IRenderer layout; only the editor calls it.
    virtual void DrawEditor2D(const Editor2D::Frame& frame) {
        (void)frame;
    }

    // The editor's panels that show a rendered view, each with an offscreen
    // texture of its own: the runtime editor's Scene and the 2D Map.
    enum class PanelTarget {
        Scene,
        Map,
        UI,
        Count
    };

    // Between BeginPanelTarget() and EndPanelTarget(), BeginFrame(),
    // Update() and DrawEditor2D() draw into the panel's offscreen texture of
    // `width` x `height` pixels (made or resized as needed) instead of the
    // window; screenWidth/screenHeight are its size. 0 or less uses the
    // window's size. EndPanelTarget() goes back to the window, with the
    // window's size, without clearing it. Play and the game never call them.
    virtual void BeginPanelTarget(PanelTarget target, int width, int height) {
        (void)target;
        (void)width;
        (void)height;
    }

    virtual void EndPanelTarget() {}

    // How ImGui shows the panel's last BeginPanelTarget() picture: its
    // texture id (0 before the first) and the UVs of its top-left and
    // bottom-right corners - GL keeps the bottom row first, Vulkan the top.
    struct PanelImage {
        ImTextureID texture = ImTextureID{};
        ImVec2 uv0 = {0.0f, 0.0f};
        ImVec2 uv1 = {1.0f, 1.0f};
    };

    [[nodiscard]] virtual PanelImage GetPanelImage(PanelTarget target) const {
        (void)target;
        return {};
    }

    // The editor's ImGui (its context current), drawing into this
    // renderer's window. Declared in the standalone game too, so both
    // executables share one IRenderer layout; there they do nothing.
    virtual bool InitImGuiBackend() = 0;
    virtual void ShutdownImGuiBackend() = 0;
    // The backends' part of a new ImGui frame (before ImGui::NewFrame()).
    virtual void ImGuiBackendNewFrame() = 0;
    // Draws ImGui's draw data over the window, `width` x `height` pixels.
    virtual void RenderImGuiDrawData(ImDrawData* drawData, int width, int height) = 0;
    // The panels pulled out into OS windows of their own.
    virtual void RenderImGuiPlatformWindows() = 0;
    // Clears the whole window to `color` (RGB 0..1).
    virtual void ClearWindow(Vector4 color, int width, int height) = 0;

    // The editors' texture loading (EditorTextureCache) decodes images on
    // worker threads and hands them over here, so the editors, the runtime
    // editor and the game share one set of textures.
    struct LoadedTexture {
        unsigned id = 0; // the backend's texture
        int width = 0;
        int height = 0;
        ImTextureID imguiID = ImTextureID{}; // to show it with ImGui::Image
    };

    // A texture already loaded under `fileName`, without loading it.
    // False while it isn't (or its load failed).
    [[nodiscard]] virtual bool FindLoadedTexture(const std::string& fileName, LoadedTexture* out) const {
        (void)fileName;
        (void)out;
        return false;
    }

    // Makes a texture from decoded RGBA8 pixels and files it under
    // `fileName`, as if loaded from `path`. Nothing on a null `pixels` but
    // the failure is remembered, as a failed load is.
    virtual bool AddDecodedTexture(const std::string& fileName, const std::filesystem::path& path, const void* pixels, int width, int height) {
        (void)fileName;
        (void)path;
        (void)pixels;
        (void)width;
        (void)height;
        return false;
    }

    // Surfaces to draw differently (see SurfaceMetaData). Kept until
    // cleared, so a caller re-marking every frame clears first.
    void ClearSurfaceMarks() {
        surfaceMarks.clear();
    }

    void MarkSurface(const SurfaceMark& mark) {
        if (mark.metaData != SURFACE_META_NONE) surfaceMarks.push_back(mark);
    }

    // Compiles these Shader assets (PostShaders.hpp) now, so turning one on
    // later doesn't stall a frame. A level calls it as it starts, for its
    // default stack and its scripts' Shader fields. Renderers without post
    // shaders say so once.
    virtual void PreparePostShaders(const std::vector<std::string>& shaders) {
        static bool warned = false;
        if (shaders.empty() || warned) return;
        warned = true;
        WarnPostShadersUnsupported();
    }

    // Draws every sector at full light, with no distance darkening or wall
    // shading - for judging textures in dark areas. Ends with the session.
    void SetFullbright(const bool enabled) { fullbright = enabled; }
    [[nodiscard]] bool IsFullbright() const { return fullbright; }

    // The renderer drawing the game window (RuntimeSession's), for Lua's
    // Renderer table. nullptr while there is none.
    [[nodiscard]] static IRenderer* Current() { return current; }
    static void SetCurrent(IRenderer* renderer) { current = renderer; }

    // A ring on every entity, so ones with nothing to draw (no sprite, model
    // or collider) can still be found. Ends with the session.
    enum class EntityMarkers {
        Off,
        Always,     // drawn over walls too
        VisibleOnly // depth tested, so walls hide them
    };

    void SetEntityMarkers(const EntityMarkers markers) { entityMarkers = markers; }

    // Backface culling of walls, floors and ceilings in the editor's view
    // (the runtime editor's "..." menu). The game's views go by the level's
    // RendererSettings instead.
    void SetEditorBackfaceCulling(const bool enabled) { editorBackfaceCulling = enabled; }

    // The automap (AutomapSystem): a 2D canvas frame Update() draws over the
    // game, between the UI Sprites with a negative Draw Order (the weapon)
    // and the rest of the UI, without clearing. nullptr: none. The frame
    // must outlive the next Update(). Ends with the session.
    void SetAutomapFrame(const Editor2D::Frame* frame) { automapFrame = frame; }

    // While on, the game camera's view marks the walls that end up on
    // screen with WALL_AUTOMAP_SEEN, a frame or two after they were drawn.
    // Ends with the session; turning it off drops any result not in yet.
    virtual void SetWallSeenTracking(const bool enabled) { wallSeenTracking = enabled; }

private:
    inline static IRenderer* current = nullptr;

    // Logs that this renderer runs no post shaders (PostShaders.cpp).
    static void WarnPostShadersUnsupported();

protected:
    const Editor2D::Frame* automapFrame = nullptr;
    bool wallSeenTracking = false;

    std::vector<SurfaceMark> surfaceMarks;
    bool fullbright = false;
    EntityMarkers entityMarkers = EntityMarkers::Off;

    // A sector's light as the renderer should use it.
    [[nodiscard]] Vector3 SectorLight(const Sector& sector) const {
        return fullbright ? Vector3{255.0f, 255.0f, 255.0f} : sector.light;
    }

    // The flags of every mark on that wall piece / floor or ceiling, OR'd.
    [[nodiscard]] uint8_t WallPieceMetaData(const int wallIndex, const WallSurfaceSlot slot) const {
        uint8_t metaData = SURFACE_META_NONE;

        for (const SurfaceMark& mark : surfaceMarks)
            if (mark.kind == MarkedSurfaceKind::Wall && mark.wallIndex == wallIndex && mark.wallSlot == slot)
                metaData |= mark.metaData;

        return metaData;
    }

    [[nodiscard]] uint8_t FlatMetaData(const int sectorIndex, const int floorIndex, const MarkedSurfaceKind kind) const {
        uint8_t metaData = SURFACE_META_NONE;

        for (const SurfaceMark& mark : surfaceMarks)
            if (mark.kind == kind && mark.sectorIndex == sectorIndex && mark.floorIndex == floorIndex)
                metaData |= mark.metaData;

        return metaData;
    }

    [[nodiscard]] uint8_t EntityMetaData(const ID entityID) const {
        uint8_t metaData = SURFACE_META_NONE;

        for (const SurfaceMark& mark : surfaceMarks)
            if (mark.kind == MarkedSurfaceKind::Entity && mark.entityID == entityID) metaData |= mark.metaData;

        return metaData;
    }

    bool useEditorCamera = false;
    bool editorBackfaceCulling = true;

    static constexpr ID EDITOR_CAMERA_ENTITY_ID = 0;

    inline static ComponentCamera* editorCamera = nullptr;
    inline static ComponentTransform* editorCameraTransform = nullptr;

    static void CreateEditorCamera() {
        if (editorCamera != nullptr && editorCameraTransform != nullptr) return;

        DestroyEditorCamera();

        editorCamera = new ComponentCamera();
        editorCameraTransform = new ComponentTransform();

        editorCamera->ownerID = EDITOR_CAMERA_ENTITY_ID;
        editorCameraTransform->ownerID = EDITOR_CAMERA_ENTITY_ID;

        editorCameraTransform->position = {0.0f, 0.0f, 10.0f};

        editorCamera->yaw = 0.0f;
        editorCamera->pitch = 0.0f;

        editorCamera->fov = 90.0f;
        editorCamera->nearPlane = 1.0f;
        editorCamera->farPlane = 10000.0f;

        editorCamera->isActive = true;
    }

    static void DestroyEditorCamera() {
        delete editorCamera;
        editorCamera = nullptr;

        delete editorCameraTransform;
        editorCameraTransform = nullptr;
    }
};

#endif