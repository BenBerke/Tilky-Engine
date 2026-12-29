#ifndef TILKY_ENGINE_RENDERERCORE_HPP
#define TILKY_ENGINE_RENDERERCORE_HPP

// What every graphics backend (OpenGL, Vulkan) shares: the CPU side of
// drawing a level. The GPU structs the shaders read, the texture atlas
// layout, standalone textures, fonts and the glyph atlas, visibility
// culling, the camera's eye and step smoothing, and the per-frame arrays
// (walls, flats, sectors, sprites, colliders, markers, gizmos) are built
// here. A backend only uploads and draws them, through the hooks below.
//
// One layout in every executable: no TILKY_STANDALONE in here.

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <SDL3/SDL.h>

#include <ft2build.h>
#include FT_FREETYPE_H

#include "Headers/Runtime/Renderer/IRenderer.hpp"

#include "Headers/Math/Matrix/Matrix4.hpp"
#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Math/Vector/Vector4.hpp"
#include "Headers/Map/Gateways.hpp"
#include "Headers/Map/SectorLighting.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/UISystem.hpp"

namespace Editor2D {
    struct Frame;
    struct Label;
    struct LabelBatch;
    struct GpuOverlayVertex;
}

namespace RendererGpu {
    inline constexpr float FLAT_NEAR_PLANE = 0.1f;

    inline constexpr int RENDER_WALL = 0;
    inline constexpr int RENDER_FLAT = 1;
    inline constexpr int RENDER_SPRITE = 2;
    inline constexpr int RENDER_COLLIDER = 4;
    inline constexpr int RENDER_MODEL = 5;
    inline constexpr int RENDER_ENTITY_MARKER = 6;
    inline constexpr int RENDER_EDITOR_GIZMO = 7;
    inline constexpr int RENDER_GATEWAY = 8;

    // Rendering.fs.glsl's light buffers.
    inline constexpr int LIGHT_BINDING = 12;
    inline constexpr int LIGHT_LIST_BINDING = 14;

    inline constexpr int ATLAS_SIZE = 4096;
    // The atlas has one level: each texture brings its whole mip chain, down
    // to 1x1, as smaller copies beside it (RendererCore::LayoutAtlasBlock),
    // and the shaders pick the level themselves (SampleAtlasGrad). Hardware
    // mips of a shared page mixed neighbours (gaps); capping them left far
    // surfaces without small enough levels (moire).
    // Each copy's edge pixels are repeated ATLAS_PADDING out round it. One
    // is enough: the shaders' rects are inset half a texel, so even linear
    // filtering only touches the copy's own edge.
    inline constexpr int ATLAS_PADDING = 1;

    // Pixel size RenderTextRaw's scale 1 stands for (the console and debug text).
    inline constexpr float UI_FONT_SIZE = 48.0f;
    // Inset of UI Text from its rectangle's top-left, at the project's UI Reference Height.

    // Glyphs are rasterized the first time they're drawn, into single-channel
    // GLYPH_PAGE_SIZE square atlas pages. When GLYPH_MAX_PAGES are full the
    // whole atlas is dropped and refilled with whatever is drawn next.
    inline constexpr int GLYPH_PAGE_SIZE = 1024;
    inline constexpr int GLYPH_MAX_PAGES = 8;
    inline constexpr int GLYPH_PADDING = 2;
    inline constexpr unsigned MAX_GLYPH_PIXEL_SIZE = 512;

    // Vertices per collider outline (Rendering.vs.glsl), per entity marker.
    inline constexpr int COLLIDER_VERTICES_PER_COLLIDER = 24 * 6;
    inline constexpr int VERTICES_PER_ENTITY_MARKER = 6;

    // However many gateways are in sight, a frame draws at most this many
    // views through them.
    inline constexpr int MAX_GATEWAY_VIEWS = 32;

    // One rasterized glyph: a font face, a pixel size and a glyph index
    // (not a character, so fallback and "missing" glyphs share the cache).
    struct GlyphKey {
        FT_Face face = nullptr;
        unsigned pixelSize = 0;
        unsigned glyphIndex = 0;

        bool operator==(const GlyphKey&) const = default;
    };

    struct GlyphKeyHash {
        size_t operator()(const GlyphKey& key) const noexcept {
            size_t hash = std::hash<const void*>{}(key.face);
            hash ^= std::hash<unsigned>{}(key.pixelSize) + 0x9e3779b9 + (hash << 6) + (hash >> 2);
            hash ^= std::hash<unsigned>{}(key.glyphIndex) + 0x9e3779b9 + (hash << 6) + (hash >> 2);
            return hash;
        }
    };

    struct Glyph {
        int page = -1;              // atlas page, -1 = nothing to draw (spaces)
        Vector4 uv;                 // uMin, vMin, uMax, vMax
        Vector2 size;               // bitmap size in pixels
        Vector2 bearing;            // left, top: from the pen position to the bitmap's top-left
        float advance = 0.0f;       // pixels to the next pen position
    };

    // Structs that will be pushed to the GPU
    struct GpuFlatTriangle {
        Vector4 a;
        Vector4 b;
        Vector4 c;
        Vector4 color;
        Vector4 data;
    };

    struct alignas(16) IntVector4 {
        int x = -1;
        int y = -1;
        int z = -1;
        int w = -1;
    };

    struct GpuWall {
        Vector4 startEnd;
        Vector4 color;
        Vector4 heights;
        Vector4 data;
        //data.x = texture region/index;
        //data.y = 0 seen from the front sector, 1 from the back;
        //data.z = texture anchor height (world height of V = 0);
        //data.w = SurfaceMetaData flags of this piece;
        Vector4 data2;
        //x = textureOffset.x
        //y = textureOffset.y
        //z = textureScale.x
        //w = textureScale.y
        Vector4 data3;
        //x = flipX
        //y = flipY
        //z = distance from the wall's start to the piece's start
        //w = length of the whole wall
        IntVector4 info;
        //x = the wall's Object State (Rendering.vs.glsl's Vertex() reads it)
        //y = Shader Mask (bits 0-7) and Draw Only To Mask (bit 8)
        //z = the level wall's index (the automap's seen pass)
        //w = culling key: front sector index + 1 | (back sector index + 1) << 16, 0 for none
        Vector4 light;
        //rgb = the colour before the sector's light, which Lights shine on
        //w = the light list (RendererCore::gpuLightLists), -1 for none
    };

    static_assert(sizeof(GpuWall) == 128);

    // One level wall as Shaders/Rendering/WallBuild.cs.glsl reads it: what
    // the GPU needs to cut it into GpuWall pieces itself, every frame.
    struct GpuWallInput {
        Vector4 startEnd;              // start.xy, end.xy
        Vector4 color;                 // the wall's colour
        Vector4 surfaceColor[3];       // top, bottom, middle (showing frame's color)
        Vector4 surfaceOffsetScale[3]; // xy = shown frame's offset + scroll, zw = its scale
        IntVector4 build;              // x/y = front/back sector index (-1: none), z = GPU_WALL_* flags, w = wall length (float bits)
        IntVector4 info;               // x = Object State, y = Shader Mask (+256), z = SurfaceMetaData top | bottom << 8 | middle << 16,
                                       // w = anchors top | bottom << 4 | middle << 8, flips from bit 12 (topX, topY, bottomX, ...)
        IntVector4 textures;           // xyz = texture region of top/bottom/middle, w = culling key (GpuWall::info.w)
        IntVector4 prebuilt;           // GPU_WALL_PREBUILT: x = first piece in the prebuilt pieces, y = count
    };

    static_assert(sizeof(GpuWallInput) == 192);

    // A sector as WallBuild.cs.glsl reads it.
    struct GpuWallSector {
        Vector4 bounds;     // minX, minY, maxX, maxY of the flat triangles (WallPieces::SectorBounds)
        Vector4 light;      // rgb = the sector's light 0..255, w = 1 when bounds are valid
        IntVector4 floors;  // x = first floor in the sector floor buffer, y = floor count
    };

    static_assert(sizeof(GpuWallSector) == 48);

    // GpuWallInput::build.z
    inline constexpr int GPU_WALL_HAS_MIDDLE = 1;
    inline constexpr int GPU_WALL_IS_PORTAL = 2;
    // Built on the CPU (WallPieces) and copied by the GPU build: a wall cut
    // by more planes than WallBuild.cs.glsl holds (MAX_PLANES), or one that
    // could make too many pieces to reserve room for.
    inline constexpr int GPU_WALL_PREBUILT = 4;

    // WallBuild.cs.glsl's MAX_PLANES and workgroup size.
    inline constexpr int GPU_WALL_MAX_PLANES = 24;
    inline constexpr int GPU_WALL_MAX_RESERVED_PIECES = 64;
    inline constexpr int GPU_WALL_BUILD_GROUP_SIZE = 64;

    // WallBuild.cs.glsl's uPass.
    inline constexpr int GPU_WALL_PASS_COUNT = 0;
    inline constexpr int GPU_WALL_PASS_SCAN = 1;
    inline constexpr int GPU_WALL_PASS_WRITE = 2;

    // The indirect draw the GPU build fills in (GL's DrawArraysIndirectCommand,
    // Vulkan's VkDrawIndirectCommand).
    struct GpuDrawCommand {
        std::uint32_t vertexCount = 6;
        std::uint32_t instanceCount = 0;
        std::uint32_t firstVertex = 0;
        std::uint32_t firstInstance = 0;
    };

    struct GpuSprite {
        Vector4 positionSize;
        Vector4 color;

        IntVector4 textureIndices0; // N, NE, E, SE
        IntVector4 textureIndices1; // S, SW, W, NW

        Vector4 data;
        // data.x = sprite width / scale.x
        // data.y = sideCount
        // data.z = facing.x (rotation's local +Z on the map)
        // data.w = facing.z

        Vector4 rotation;
        // Quaternion: x, y, z, w

        IntVector4 flags;
        // flags.x = isStatic
        // flags.y = SurfaceMetaData flags of the owning entity
        // flags.z = the owning entity's Object State (0 for particles and stains)
        // flags.w = the owning entity's Shader Mask (+256: Draw Only To Mask)

        Vector4 light = {0.0f, 0.0f, 0.0f, -1.0f}; // as GpuWall::light
    };

    static_assert(sizeof(GpuSprite) == 128);

    struct GpuSector {
        Vector4 floorData; // x = offset into sectorFloors, y = floor count
        // minX, minY, maxX, maxY of the sector's flat triangles in map XY -
        // the rectangle slopes are measured from (WallPieces::SectorBounds).
        Vector4 bounds;
    };

    struct GpuSectorFloor {
        Vector4 heights;
        Vector4 slopeData;
        Vector4 floorColor;
        Vector4 ceilingColor;
        Vector4 textureData; // x/y = floor/ceiling texture region, z/w = floor/ceiling SurfaceMetaData flags

        // xy = floor offset, zw = ceiling offset
        Vector4 textureOffsets;

        // xy = floor flip X/Y, zw = ceiling flip X/Y
        Vector4 textureFlip;
        //todo TILKYTODO bitpacking

        // xy = floor scale X/Y, zw = ceiling scale X/Y
        Vector4 textureScales = {1.0f, 1.0f, 1.0f, 1.0f};

        IntVector4 info; // x = the floor layer's Object State, y = its Shader Mask (+256: Draw Only To Mask)

        // The colours before the sector's light, which Lights shine on. The
        // layer's light list has the same index as the layer.
        Vector4 floorTint;
        Vector4 ceilingTint;
    };

    static_assert(sizeof(GpuSectorFloor) == 176);

    struct GpuCollider {
        Vector4 positionType; // World x, y, z; type. 0 = sphere, 1 = AABB, 2 = capsule, 3 = lines of a mesh (BuildGpuColliders)
        Vector4 scale; // if sphere, x = radius. if box use vec3 is x y z
    };

    static_assert(sizeof(GpuCollider) == sizeof(float) * 8);

    // One runtime editor gizmo; Rendering.vs.glsl makes its triangles
    // (RenderEditorGizmoVertex). Facing arrow: a = origin, b = unit
    // direction. Beam: a and b = its ends; a camera frustum's edge, or with a
    // colour a thin line (a Light's outline).
    struct GpuEditorGizmo {
        Vector4 a; // w unused
        Vector4 b; // w = a line's colour: 1 + red + green * 256 + blue * 65536 (0..255 each), 0 = a frustum edge
    };

    static_assert(sizeof(GpuEditorGizmo) == sizeof(float) * 8);

    // Vertices the shader makes per gizmo (6 sides: 5 or 2 triangles each).
    inline constexpr int EDITOR_GIZMO_ARROW_VERTICES = 90;
    inline constexpr int EDITOR_GIZMO_BEAM_VERTICES = 36;

    // One entity drawing a model. Matches ModelInstance in Rendering.vs.glsl
    // (std430). Matrices are column major.
    struct alignas(16) GpuModelInstance {
        float modelMatrix[16]{};  // mat4: transform.position * rotation * scale
        float normalMatrix[12]{}; // mat3: std430 pads each column to a vec4
        Vector4 color;            // rgb = sector light, a = SurfaceMetaData flags
        IntVector4 info;          // x = the owning entity's Object State, y = its Shader Mask (+256: Draw Only To Mask)
        Vector4 light = {1.0f, 1.0f, 1.0f, -1.0f}; // as GpuWall::light
    };

    static_assert(sizeof(GpuModelInstance) == 160);

    // One lit Light. SceneLight in Rendering.fs.glsl.
    struct GpuLight {
        Vector4 positionRange;  // xyz, w = range
        Vector4 colorInner;     // rgb = colour * intensity, w = cosine of half the inner angle
        Vector4 directionOuter; // xyz = the way a Spot faces, w = cosine of half the outer angle, -2 = Point

        // Its place in the shadow atlas: x, y = first pixel, z = a square's
        // size in pixels (0 = no shadows), w = the squares' near plane.
        Vector4 shadowTile;
        // One square: xyz = the light's right, w = its projection's scale.
        // w = 0: six, one per direction, three to a row.
        Vector4 shadowRight;
    };

    static_assert(sizeof(GpuLight) == 80);

    // A standalone texture (not in the atlas): previews, the sky, the 2D
    // editor's images. `id` is the backend's handle for it, 0 = none.
    struct GPUTexture {
        unsigned id = 0;
        int width = 0;
        int height = 0;

        // The file it was loaded from, so an atlas rebuild can reload just
        // the textures whose file changed.
        std::filesystem::path path;
        std::filesystem::file_time_type writeTime{};
        Vector3 tint = {1.0f, 1.0f, 1.0f}; // a material's colour, already in the pixels
    };

    struct GPUTextureRegion {
        Vector4 uvRect; // x = uMin, y = vMin, z = uMax, w = vMax
        Vector4 data;   // x = valid, y = atlas page (texture array layer), z/w = image width/height in pixels
        Vector4 skyCap; // a sky surface's colour above its Cylinder strip (RendererCore::SkyCapOf), a = coverage
        // x = its first mip level's entry in the level list (stored after the
        // regions in the same buffer: index uTextureCount + x), y = level count.
        // z = 1 when some of it is see-through.
        // w = 0, or a material's entry in the same list + 1: uvRect.rgb = its colour,
        // data.x = its normal map's region + 1 (0 = none), data.y, z = that one's
        // strength across and up, skyCap.x, y = its highlight's power and strength,
        // skyCap.z = how much it glows (0 = not), w = its glow map's region + 1 (0 = all of it),
        // mip.x = its height map's region + 1 (0 = none), y = that one's depth in world units,
        // z = its specular map's region + 1 (0 = all of it shines).
        // A level entry uses uvRect and data.y (page) only.
        Vector4 mip;
    };

    // An image decoded to tightly packed RGBA8, kept between atlas rebuilds
    // until its file changes on disk.
    struct DecodedImage {
        std::vector<unsigned char> pixels;
        int width = 0;
        int height = 0;
        std::filesystem::file_time_type writeTime;
    };

    // Model helpers shared by the backends' model code.
    namespace Models {
        // How long a loaded model stays in memory after the last entity using
        // it is removed or switched to another file. Long enough that a script
        // swapping between two models does not reload them from disk every time.
        inline constexpr Uint64 MODEL_UNUSED_LIFETIME_MS = 5000;

        // How much of a new model's textures the editor sends to the graphics
        // card per frame: a big one at once is a visible pause.
        inline constexpr size_t MODEL_UPLOAD_BYTES_PER_FRAME = 8 * 1024 * 1024;

        void ToColumnMajor(const Matrix4& matrix, float out[16]);
        // Inverse transpose of the upper 3x3, column major.
        void ToNormalMatrix(const Matrix4& matrix, float out[9]);
        GpuModelInstance BuildModelInstance(const ComponentTransform& transform, const Vector3& offset, const Level& level, bool fullbright);
    }

    // Gateway view math shared by the backends (see OpenGLGateway.cpp).
    namespace GatewayMath {
        // The view through a gateway keeps what is in front of its exit wall
        // and a hair behind it.
        inline constexpr float CLIP_EPSILON = 0.001f;

        float BoxDepth(const ComponentCamera& camera);
        bool NeedsWholeBox(const Gateways::Opening& opening, Vector2 eye, float boxDepth);
        Matrix4 ExitToEntry(const Gateways::Opening& opening);
        std::array<Vector3, 4> OpeningCorners(const Gateways::Opening& opening);
        bool OpeningScreenRect(const Gateways::Opening& opening, const Matrix4& viewProjection,
                               int screenWidth, int screenHeight, const int bounds[4], int out[4]);
        // The opening's box: 8 corners (front 0-3, behind 4-7) as x, y, z, 1.
        std::array<float, 8 * 4> BoxCorners(const Gateways::Opening& opening, float depthBehind);
    }
}

struct RayHit;

class RendererCore : public IRenderer {
public:
    int CreateTexture(const std::string& fileName) override;
    void UpdateMaterialTextures() override;

    void RefreshTexturesFromLevel() override;
    void RefreshTexturesIfLevelNeedsNew() override;
    void ReloadChangedTextureFiles() override;

    void RenderTextRaw(const std::string& text, Vector2 position, Vector2 scale, Vector3 color) override;
    [[nodiscard]] FontMetrics GetFontMetrics(const std::string& font, float pixelSize) override;
    [[nodiscard]] float MeasureTextLine(const std::string& font, float pixelSize, const std::string& text) override;
    void DrawTextLine(const std::string& font, float pixelSize, const std::string& text, Vector2 baseline, Vector4 color) override;

    [[nodiscard]] ImTextureID GetImGuiTextureID(const std::string& fileName) override;
    [[nodiscard]] bool FindLoadedTexture(const std::string& fileName, LoadedTexture* out) const override;
    bool AddDecodedTexture(const std::string& fileName, const std::filesystem::path& path, const void* pixels, int width, int height) override;

    bool BuildTextureAtlasFromLevel();
    // Why it couldn't goes to `error`, or the log without one.
    const RendererGpu::DecodedImage* GetDecodedImage(const std::filesystem::path& path, std::string* error = nullptr);

    void UpdateBackgroundLoad() override;
    void FinishBackgroundLoad() override;

    void BeginTexturePreload(const std::vector<std::string>& imageNames) override;
    [[nodiscard]] std::pair<size_t, size_t> TexturePreloadProgress() const override;
    void FinishTexturePreload() override;
    [[nodiscard]] bool IsBackgroundLoading() const override;
    [[nodiscard]] BackgroundLoadProgress GetBackgroundLoadProgress() const override;

protected:
    using Glyph = RendererGpu::Glyph;
    using GlyphKey = RendererGpu::GlyphKey;
    using GpuFlatTriangle = RendererGpu::GpuFlatTriangle;
    using GpuWall = RendererGpu::GpuWall;
    using GpuWallInput = RendererGpu::GpuWallInput;
    using GpuWallSector = RendererGpu::GpuWallSector;
    using GpuSprite = RendererGpu::GpuSprite;
    using GpuSector = RendererGpu::GpuSector;
    using GPUTexture = RendererGpu::GPUTexture;
    using GpuCollider = RendererGpu::GpuCollider;
    using GpuSectorFloor = RendererGpu::GpuSectorFloor;
    using GpuModelInstance = RendererGpu::GpuModelInstance;

    // ---- Backend hooks ----

    // The atlas: a 2D array texture of ATLAS_SIZE square RGBA8 pages.
    [[nodiscard]] virtual bool AtlasExists() const = 0;
    [[nodiscard]] virtual int MaxAtlasPages() const = 0;
    // One level, no hardware mips: the shaders read each texture's own (see ATLAS_PADDING).
    virtual void CreateAtlasGpu(int pageCount) = 0;
    virtual void UploadAtlasPage(int page, const unsigned char* pixels) = 0;
    // After every page is uploaded: sampling for the level's setting and the
    // region list (AtlasRegionBuffer) for the shaders.
    virtual void FinishAtlasGpu(const TextureSampling& sampling) = 0;
    virtual void DestroyAtlasGpu() = 0;
    // A late texture's block into a built atlas: then RefreshAtlasGpu redoes
    // the region list.
    virtual void UploadAtlasRegionGpu(int page, int x, int y, int width, int height, const unsigned char* pixels) = 0;
    virtual void RefreshAtlasGpu(const TextureSampling& sampling) = 0;

    // A standalone RGBA8 texture, mipmapped and repeating. Returns its id (not 0).
    virtual unsigned UploadTextureGpu(const void* pixels, int width, int height) = 0;
    virtual void DestroyTextureGpu(unsigned id) = 0;
    // For one whose ImGui id nobody keeps past this frame.
    virtual void DropTextureGpu(const unsigned id) { DestroyTextureGpu(id); }
    [[nodiscard]] virtual ImTextureID TextureImGuiID(unsigned id) const = 0;

    // The glyph atlas: GLYPH_PAGE_SIZE square single-channel pages, cleared to 0.
    virtual void AddGlyphPageGpu() = 0;
    virtual void UploadGlyphGpu(int page, int x, int y, int width, int height, const unsigned char* coverage) = 0;
    virtual void DestroyGlyphPagesGpu() = 0;
    // Around one RenderTextString: no depth test, alpha blended, `color`
    // (RGBA 0..1, clamped) times each glyph's coverage, top-left origin
    // screenWidth x screenHeight projection. Vertices are x, y, u, v.
    virtual void BeginTextGpu(Vector4 color) = 0;
    virtual void DrawGlyphsGpu(int page, const std::vector<float>& vertices) = 0;
    virtual void EndTextGpu() = 0;

    // ---- Textures and the atlas ----

    std::vector<GPUTexture> textures;
    std::unordered_map<std::string, RendererGpu::DecodedImage> decodedImageCache; // keyed by absolute path

    struct SkyCap {
        std::filesystem::file_time_type writeTime;
        Vector4 color;
    };
    std::unordered_map<std::string, SkyCap> skyCapColors; // GetSkyCapColor, keyed by absolute path
    // Fingerprint of the image list, their file times and the sampling
    // setting the atlas was built from; an unchanged one skips the rebuild.
    size_t atlasSignature = 0;

    // The engine's first atlas, decoding on worker threads (RendererCoreTextures.cpp).
    // Shared so the type can stay in that file; it joins its threads when destroyed.
    struct BackgroundAtlasLoad;
    std::shared_ptr<BackgroundAtlasLoad> backgroundAtlas;
    bool buildingAfterBackgroundLoad = false; // FinishBackgroundLoad's build: never back to the background

    // BeginTexturePreload's decode (RendererCoreTextures.cpp).
    struct TexturePreload;
    std::shared_ptr<TexturePreload> texturePreload;
    void CancelBackgroundAtlas();

    std::vector<RendererGpu::GPUTextureRegion> textureRegions;
    std::unordered_map<std::string, int> textureRegionIndexByName;
    std::unordered_map<std::string, int> textureIndexByName;

    // Level textures a refresh already failed to find (missing or broken
    // files), so RefreshTexturesIfLevelNeedsNew doesn't rescan for them after
    // every edit. Cleared by a full RefreshTexturesFromLevel.
    std::unordered_set<std::string> unresolvedLevelTextures;

    // An exported game with per-level sets builds the atlas from the level's
    // set plus one spare page. A texture outside it is noted on first use
    // (missedTextures) and added at the start of the next frame
    // (ServiceLateTextures) where there's room; once there's none the atlas
    // is rebuilt with it. Late ones are dropped when the level changes.
    struct AtlasCursor {
        // The next cell's top-left corner (the image starts ATLAS_PADDING in).
        int page = 0;
        int x = 0;
        int y = 0;
        int shelfHeight = 0;
    };
    bool lateTexturesEnabled = false;
    int atlasPageCount = 0;
    AtlasCursor atlasCursor;
    std::vector<std::string> lateTextures;
    // The editor's: every image its atlas held since `keptAtlasLevel` was
    // opened, so Play and back don't rebuild it (BuildTextureAtlasFromLevel).
    std::vector<std::string> keptAtlasImages;
    std::string keptAtlasLevel;
    std::uint64_t lateTexturesGeneration = 0; // AssetSets::SessionGeneration() they belong to
    mutable std::unordered_set<std::string> missedTextures;
    // Editor Play: each region checked against the level's set once (see GetTextureRegionIndex).
    mutable std::vector<char> regionSetChecked;
    mutable std::uint64_t regionSetCheckedGeneration = 0;

    // Places a w x h block at the cursor (out x/y its corner). False when it
    // doesn't fit in `pageLimit` pages.
    static bool PlaceInAtlas(int width, int height, int pageLimit, AtlasCursor& cursor, int& outPage, int& outX, int& outY);

    // A texture's block in the atlas: its mip levels, each with ATLAS_PADDING
    // of repeated edge round it. Level 0 at the top left; the rest in a row
    // under it (wide images) or a column beside it (tall ones).
    struct AtlasBlockLayout {
        struct Level {
            int x = 0; // the level's own corner in the block (inside its padding)
            int y = 0;
            int width = 0;
            int height = 0;
        };
        int width = 0;
        int height = 0;
        std::vector<Level> levels; // 0 = full size, down to 1x1
    };
    static AtlasBlockLayout LayoutAtlasBlock(int imageWidth, int imageHeight);
    // The block's pixels (layout.width x layout.height RGBA8). Each level is
    // made from the one above, colour weighted by alpha so clear texels don't
    // darken the edges.
    static std::vector<unsigned char> BuildAtlasBlock(const RendererGpu::DecodedImage& image, const AtlasBlockLayout& layout);
    // The texture's region and its level entries, for a block at (x, y) of `page`.
    RendererGpu::GPUTextureRegion MakeAtlasRegion(const RendererGpu::DecodedImage& image, const AtlasBlockLayout& layout, int page, int x,
                                                  int y);
    // Each region's mip levels (GPUTextureRegion::mip), after textureRegions in the shaders' buffer.
    std::vector<RendererGpu::GPUTextureRegion> atlasLevelRegions;
    // textureRegions then atlasLevelRegions: what the backends upload.
    [[nodiscard]] std::vector<RendererGpu::GPUTextureRegion> AtlasRegionBuffer() const;
    // The shaders' uAtlasMip from the level's texture setting: x = mip mode
    // (0 none, 1 nearest, 2 linear), y = LOD bias, z/w = LOD range.
    [[nodiscard]] static Vector4 AtlasMipSettings(const TextureSampling& sampling);
    void ServiceLateTextures();

    // Materials (.mat) have a region of their own beside their picture's.
    bool PlaceMaterial(const std::string& name);
    [[nodiscard]] bool MapMissing(const std::string& name) const;
    bool AddLevelMaterials();      // true when it added one
    bool UpdateChangedMaterials(); // true when one changed
    std::set<std::string> atlasMaterials; // every one the atlas should hold, also ones without a picture
    std::uint64_t atlasMaterialsGeneration = 0; // MaterialLibrary::Generation() they're from
    std::uint32_t atlasMaterialsVersion = 0;    // for the shadows: a picture's holes may have changed
    std::uint64_t materialTexturesGeneration = 0;

    // A model that failed to load may have been imported or fixed since; a
    // full refresh clears this (the backends' model code fills it).
    std::unordered_set<std::string> failedModelFiles;

    int GetOrCreateTextureIndex(const std::string& fileName);
    // The Cylinder sky's cap: the average colour of the image's top rows,
    // 0..1, alpha their average alpha. Transparent if it can't be read.
    [[nodiscard]] Vector4 GetSkyCapColor(const std::string& fileName);
    // The same colour worked out from an image already decoded.
    [[nodiscard]] static Vector4 SkyCapOf(const RendererGpu::DecodedImage& image);
    [[nodiscard]] int GetTextureRegionIndex(const std::string& fileName) const;
    // GetTextureRegionIndex's answer with nothing written, so threads can
    // share it; `note` turns true when GetTextureRegionIndex would note
    // something (a missed texture, a region not yet checked against the set).
    [[nodiscard]] int PeekTextureRegionIndex(const std::string& fileName, bool& note) const;
    [[nodiscard]] const GPUTexture& GetTexture(int index) const;
    [[nodiscard]] int GetTextureCount() const;
    void DestroyAllTextures();
    // Loads `path` into a new texture. False (and `out` untouched) if it can't be read.
    bool LoadTextureFile(const std::filesystem::path& path, GPUTexture& out, const Vector3& tint = {1.0f, 1.0f, 1.0f});
    // The texture for RGBA8 pixels, set up as LoadTextureFile's are.
    void UploadTexturePixels(const std::filesystem::path& path, const void* pixels, int width, int height, GPUTexture& out);
    // The atlas and its regions only, not the standalone textures.
    void DestroyAtlas();
    // Re-uploads every standalone texture whose file changed on disk since
    // it was loaded. Indices (and with them textureIndexByName) stay valid.
    void ReloadChangedTextures();

    // A surface's offset per second so far, wrapped by one repeat of the
    // atlas region it shows, so the GPU only ever sees a small offset.
    [[nodiscard]] Vector2 SurfaceScroll(const SurfaceTexture& texture, int regionIndex) const;

    // ---- Text ----

    FT_Library ft = nullptr;
    FT_Face defaultFontFace = nullptr; // EngineAssets/Fonts/Notosans.ttf, also the fallback for missing characters
    // Project fonts by absolute path. nullptr = failed to load (not retried
    // until RefreshTexturesFromLevel).
    std::unordered_map<std::string, FT_Face> fontFaces;
    std::unordered_map<GlyphKey, Glyph, RendererGpu::GlyphKeyHash> glyphCache;
    int glyphPageCount = 0;
    int glyphCursorX = 0;
    int glyphCursorY = 0;
    int glyphShelfHeight = 0;
    std::unordered_set<std::string> warnedMissingCharacters; // "font|codepoint", warned once

    bool InitializeFontLibrary();
    FT_Face GetFontFace(const std::string& fontReference);
    static void SetFontPixelSize(FT_Face face, unsigned pixelSize);
    const Glyph* GetGlyph(FT_Face face, unsigned pixelSize, unsigned glyphIndex, const std::function<void()>& beforeAtlasReset);
    bool PackGlyph(int width, int height, int& page, int& x, int& y);
    void AddGlyphPage();
    void ResetGlyphAtlas();
    void ReloadFonts();
    void DestroyFonts();
    // Draws UTF-8 text with its first line's baseline at baselineY. '\n'
    // starts a new line; characters the face lacks come from the default font.
    void RenderTextString(FT_Face face, unsigned pixelSize, const std::string& text,
                          float x, float baselineY, float xStretch, Vector4 color);
    // `shown` is what the label says (Level::ShownUIText).
    void RenderUIText(const ComponentUIText& text, const std::string& shown, const ComponentUITransform& transform);
    static unsigned PixelSizeFor(float size);

    // ---- The level's GPU arrays ----

    static constexpr int SECTOR_FLOOR_COUNT = 3;
    static constexpr int SECTOR_HEIGHT_COUNT = SECTOR_FLOOR_COUNT + 1;

    std::vector<GpuSector> gpuSectors;
    std::vector<GpuSectorFloor> gpuSectorFloors;

    // Walls are cut into pieces on the GPU (Shaders/Rendering/WallBuild.cs.glsl)
    // once a frame; the CPU only packs the level's walls and sectors.
    std::vector<GpuWallInput> gpuWallInputs;
    std::vector<GpuWallSector> gpuWallSectors;
    // Pieces of the walls the GPU build leaves to the CPU (GPU_WALL_PREBUILT).
    std::vector<GpuWall> gpuPrebuiltWallPieces;
    // Debugging: every wall's pieces from the CPU (WallPieces::Build), copied
    // to the GPU as they are, so the GPU build can be checked against them.
    bool cpuWallPieces = false;
    // BuildGpuWallInputs' scratch: surface marks per wall, a byte per slot.
    std::vector<uint32_t> wallMarkMetaData;
    // ...and what each wall's parallel packing left for the pass after it.
    std::vector<uint32_t> wallPieceBounds;
    std::vector<uint8_t> wallPackFlags;

    // What the last GPU wall build was made from (WallBuildInputsChanged):
    // an editor frame where nothing moved uploads and dispatches nothing.
    struct WallBuildKey {
        std::vector<GpuWallInput> inputs;
        std::vector<GpuWallSector> sectors;
        std::vector<GpuWall> prebuilt;
        std::vector<Vector4> floors; // heights and slopeData of each floor, all the build reads
        bool fullbright = false;
        float wallContrast = 0.0f;
        bool valid = false;
    };
    WallBuildKey lastWallBuild;
    std::vector<Vector4> wallBuildFloorScratch;
    // Room the GPU build can't run out of: the sum of each wall's most pieces.
    size_t gpuWallPieceBound = 0;
    // Sector visibility for wall culling at draw time (Rendering.vs.glsl's
    // SectorVisibleBuffer): 1 per visible sector index.
    std::vector<std::uint32_t> gpuSectorVisible;

    // ---- Automap seen walls (IRenderer::SetWallSeenTracking) ----

    // A seen pass draws the view's walls again over the finished picture,
    // depth tested before its fragment shader (Rendering/WallSeen.fs.glsl),
    // so only pieces that reached the screen write their flag. The flags
    // come back a frame or two later; the pieces they belong to are kept
    // with them. A new level, a level reload or the end of tracking bumps
    // the generation, which drops results still on their way.
    std::uint64_t wallSeenGeneration = 0;

    struct WallSeenPass {
        size_t wallCount = 0;          // the level's walls when drawn: one flag each
        std::uint64_t generation = 0;
    };

public:
    void SetWallSeenTracking(bool enabled) override;
protected:
    // Seen flags (one uint per level wall, non-zero = seen) onto the current level.
    void ApplyWallSeenFlags(const std::uint32_t* flags, size_t count, const WallSeenPass& pass) const;
    // Without a seen pass (a GPU that can't write from fragment shaders):
    // every wall of a sector the view's culling kept counts as seen.
    void MarkVisibleWallsSeen() const;
    // Whether this frame's view should mark walls: tracking is on and it's
    // the game camera's view.
    [[nodiscard]] bool WantsWallSeenPass() const { return wallSeenTracking && !useEditorCamera; }
    // After BuildGpuWallInputs: false when every wall of the sectors in view
    // is already seen, so a pass would find nothing.
    [[nodiscard]] bool AnyUnseenWallInView() const;

    std::vector<GpuFlatTriangle> flatTriangles;
    int flatTriangleCount = 0;

    // Each sector's run of flatTriangles, by sector index -
    // BuildFlatTrianglesFromSectors writes them sector by sector.
    struct FlatSectorRange {
        int first = 0;
        int count = 0;
    };
    std::vector<FlatSectorRange> flatSectorRanges;
    // Each sector's bounds from the same triangles, so slopes on the GPU
    // match the baked flats (GpuSector::bounds).
    std::vector<Vector4> flatSectorBounds;
    // Whether each sector had any triangles to take bounds from.
    std::vector<uint8_t> flatSectorBoundsValid;

    // Fingerprint of the sector/floor/triangle layout flatTriangles was built
    // from. Floors can be added or removed while the level is live, so the
    // instance list has to follow them. The editor's also has every corner.
    size_t flatLayoutSignature = 0;

    std::vector<GpuSprite> gpuSprites;
    int spriteCount = 0;

    std::vector<GpuCollider> gpuColliders;
    int colliderCount = 0;

    std::vector<Vector4> gpuEntityMarkers; // xyz = position
    int entityMarkerCount = 0;

    // Arrows first, then beams.
    std::vector<RendererGpu::GpuEditorGizmo> gpuEditorGizmos;
    int editorGizmoArrowCount = 0;
    int editorGizmoBeamCount = 0;
    // The view the gizmos are sized for (uGizmoEye/Forward/WorldPerPixel).
    Vector3 editorGizmoEye;
    Vector3 editorGizmoForward;
    float editorGizmoWorldPerPixel = 0.0f;

    void BuildGpuSectors();

    // ---- Lights ----

    // Which Lights reach which floor layers. Here, not in the Level: it only
    // serves drawing, and it notices another level by itself.
    SectorLighting lighting;
    std::vector<RendererGpu::GpuLight> gpuLights;
    // One list of gpuLights indices per floor layer of the level, numbered as
    // gpuSectorFloors, then the ones made for models. Starts with two numbers
    // per list (where it begins in this array, how many), then the indices.
    std::vector<std::int32_t> gpuLightLists;
    int lightListCount = 0; // 0 = no lit Light: shaders skip lighting
    // Models one floor layer's list doesn't cover, by component instance.
    std::unordered_map<ComponentInstanceID, int> modelLightLists;

    // Once a frame, before anything that asks for a light list. `eye`: the camera's.
    void BuildGpuLights(const Vector3& eye);
    // A floor layer's list; -1 outside the level.
    [[nodiscard]] int LightListOf(int sectorIndex, int floorIndex) const;
    // The list for something at `position` in a sector.
    [[nodiscard]] int LightListAt(int sectorIndex, const Vector3& position) const;
    [[nodiscard]] int ModelLightList(const ComponentModel& model, const ComponentTransform& transform) const;
    // Each sector's first list (= first floor layer).
    std::vector<int> firstLightList;

    // The floor layers' lists, kept while no light reaches other layers and
    // the same lights are sent in the same places.
    std::vector<std::vector<std::int32_t>> layerLightLists;
    std::vector<ComponentInstanceID> layerListLights; // the sent ones they were made for
    std::uint32_t layerListVersion = 0;               // SectorLighting::Version() they're from
    bool layerListsValid = false;
    // The models' own lists in gpuLightLists, in order.
    std::vector<std::pair<ComponentInstanceID, std::vector<std::int32_t>>> modelLists;

    // ---- Shadows (RendererCoreShadows.cpp) ----

    // The lights with room in the shadow atlas; past it, the nearest to the camera.
    static constexpr int MAX_SHADOW_LIGHTS = 16;

    struct ShadowLight {
        ComponentInstanceID light = INVALID_COMPONENT_INSTANCE_ID;
        ID owner = static_cast<ID>(-1);
        std::int32_t gpuIndex = -1; // into gpuLights
        int slot = -1;              // into shadowSlots
        bool sixWays = false;       // drawn in all six directions, not one
    };

    struct ShadowSlot {
        ComponentInstanceID light = INVALID_COMPONENT_INSTANCE_ID;
        // ShadowFingerprint of what the atlas holds in each direction (a Spot
        // has only the first), 0 = nothing yet.
        std::array<std::uint64_t, 6> drawn{};
    };

    // One square of the atlas, in pixels from the bottom left.
    struct ShadowView {
        Matrix4 view;
        Matrix4 projection;
        int x = 0;
        int y = 0;
        int size = 0;
    };

    // The light whose shadows are being drawn.
    struct ShadowPass {
        ShadowLight light;
        Vector3 position;
        float range = 0.0f;
        std::vector<ID> unshadowed; // entities that don't block it
        std::vector<int> sectors;   // it reaches, each once
    };

    // A ball around something that casts a shadow.
    struct ShadowCaster {
        Vector3 centre;
        float radius = 0.0f;
        bool unbounded = false; // may reach out of it: a posed model, a picture not found
    };

    // This frame's vertex shader (the project's Vertex()), as far as shadows
    // care: it moves what casts them.
    struct WorldVertexShader {
        bool running = false;
        bool usesClock = false;   // reads uTime or uDeltaTime: another picture every frame
        std::uint64_t print = 0;  // its text's and its values'
    };
    [[nodiscard]] virtual WorldVertexShader FrameVertexShader() const = 0;
    std::uint32_t vertexShaderBuilds = 0; // goes up with every one compiled

    std::vector<ShadowLight> shadowLights; // this frame's
    std::array<ShadowSlot, MAX_SHADOW_LIGHTS> shadowSlots;
    std::vector<ShadowView> shadowViews;
    int shadowSlotCapacity = 0; // slots the atlas has, 0 = no atlas
    int shadowAtlasResolution = 0;
    bool shadowAtlasReady = false;
    const ShadowPass* shadowPass = nullptr; // set while one is drawn: BuildGpuModels only takes casters
    bool shadowCasterLoading = false;       // a caster's model wasn't there yet
    int lastShadowRedraws = 0;              // lights drawn by the last DrawShadows
    int lastShadowViews = 0;                // directions of them
    // What each sector's walls and floors look like to a shadow.
    std::vector<std::uint64_t> sectorShadowPrints;

    // Part of BuildGpuLights. `indices`: each sent light's place in gpuLights.
    void AssignShadowSlots(const Vector3& eye, const std::unordered_map<ComponentInstanceID, std::int32_t>& indices);
    // It reaches something the frame's own view may show.
    [[nodiscard]] bool LightsTheView(const ShadowLight& light) const;
    // Brings the atlas up to date, after the frame's walls and sectors were
    // built and the scene shader set up. True when it drew, which leaves the
    // shader set up for the last light: set it up again.
    bool DrawShadows();
    // The atlas is gone (or about to be).
    void ForgetShadows();
    // One per direction (a Spot: the first): a thing that moves only changes those it's in.
    [[nodiscard]] std::array<std::uint64_t, 6> ShadowFingerprint(const ShadowPass& pass, const WorldVertexShader& vertexShader) const;
    void BuildSectorShadowPrints(const WorldVertexShader& vertexShader);
    // `caster`: filled in when it does.
    [[nodiscard]] bool CastsShadow(const ShadowPass& pass, const ComponentModel& model, const ComponentTransform& transform,
                                   ShadowCaster* caster = nullptr) const;
    [[nodiscard]] bool CastsShadow(const ShadowPass& pass, const ComponentSprite& sprite, const ComponentTransform& transform,
                                   ShadowCaster* caster = nullptr) const;
    [[nodiscard]] bool InShadowReach(const ShadowPass& pass, ID ownerID, const Vector3& centre, float radius) const;
    void BuildShadowViews(const ShadowLight& light); // all of its directions
    void BuildShadowSprites(); // into gpuSprites

    // The atlas: one depth image, cleared to 0 (nothing in the way).
    virtual bool CreateShadowAtlas(int width, int height) = 0;
    virtual void DestroyShadowAtlas() = 0;
    // Around a frame's DrawShadowViews.
    virtual void BeginShadows() = 0;
    virtual void EndShadows() = 0;
    // Draws what blocks the light at `eye` into each view: the walls and
    // floors the culling lets through, casting models and gpuSprites.
    virtual void DrawShadowViews(const std::vector<ShadowView>& views, const Vector3& eye) = 0;

    // Shadow = Blob: how wide a model is on the ground, at Transform scale 1.
    [[nodiscard]] float ModelFootprint(const std::string& fileName);
    std::unordered_map<std::string, float> modelFootprints;
    void AddBlobShadows(); // to gpuSprites

    // What this frame's view draws from behind too, as uNoBackfaceCulling in
    // Rendering.vs.glsl reads it: 1 = walls, 2 = floors and ceilings.
    [[nodiscard]] int DrawnBackfaces(const RendererSettings& settings) const {
        if (useEditorCamera) return editorBackfaceCulling ? 0 : 3;
        return (settings.wallBackfaceCulling ? 0 : 1) | (settings.flatBackfaceCulling ? 0 : 2);
    }

    // Shader Mask (bits 0-7) and Draw Only To Mask (bit 8) as one int, as
    // Rendering.vs.glsl reads them (info.y, sprite flags.w). Notes that the
    // source has a Draw Only To Mask object.
    enum class MaskSource { Walls, Floors, Sprites, Models, Count };
    int PackShaderMask(const uint8_t shaderMask, const bool maskOnly, const MaskSource source) {
        maskOnlyIn[static_cast<int>(source)] |= maskOnly;
        return shaderMask | (maskOnly ? 256 : 0);
    }
    // Per source, as each is rebuilt on its own schedule (walls only when the
    // map changes): cleared by that source's builder, set by PackShaderMask.
    bool maskOnlyIn[static_cast<int>(MaskSource::Count)] = {};
    // The Draw Only To Mask pass only runs when something has it.
    [[nodiscard]] bool AnyMaskOnly() const {
        for (const bool any : maskOnlyIn) if (any) return true;
        return false;
    }
    void ClearMaskOnly(const MaskSource source) { maskOnlyIn[static_cast<int>(source)] = false; }
    void BuildGpuSprites();
    // What the camera's view and the shadows share.
    [[nodiscard]] RendererGpu::GpuSprite PackSprite(const ComponentSprite& sprite, const ComponentTransform& transform) const;
    void BuildGpuColliders();
    void BuildGpuEntityMarkers();
    // Skips `cameraOwner`'s gizmos: the view is from its own eye. The view
    // sizes them, so they keep a fixed width on screen.
    void BuildGpuEditorGizmos(ID cameraOwner, const ComponentTransform& viewTransform, const ComponentCamera& viewCamera);
    // Packs the level's walls and sectors for the GPU wall build. After
    // BuildGpuSectors (floors' places in the floor buffer) and the flat
    // triangles (sector bounds).
    void BuildGpuWallInputs();
    // After BuildGpuWallInputs: false when the last build was made from the
    // same inputs (its pieces are still right); true remembers these.
    bool WallBuildInputsChanged();
    // The next WallBuildInputsChanged says true (the pieces' buffer is new or gone).
    void ForgetWallBuild() { lastWallBuild.valid = false; }
    // gpuSectorVisible from this view's culling; false: nothing is culled.
    bool BuildGpuSectorVisibility();
    void BuildFlatTrianglesFromSectors();
    // The flat layout no longer matches the one flatTriangles was built from.
    [[nodiscard]] bool FlatLayoutChanged() const;

    // ---- Visibility culling ----

    // Decided each frame by UpdateVisibleSectors. Only on with the game
    // camera (Play and the standalone game); the runtime editor's camera
    // always draws everything.
    bool visibilityCulling = false;
    std::vector<const Sector*> visibleSectors;
    std::vector<uint8_t> sectorVisible; // by sector index
    // Visible or next to a visible sector: an entity standing by a portal
    // can reach into the sector the camera sees.
    std::vector<uint8_t> sectorShowsEntities;

    void UpdateVisibleSectors(const Level& level, const ComponentCamera& camera, const ComponentTransform& renderCameraTransform);
    // The same from a given sector (a gateway's exit room) and view.
    void UpdateVisibleSectorsFrom(const Level& level, int startSector, const Matrix4& viewProjection);
    [[nodiscard]] bool IsSectorCulled(int sectorIndex) const;
    [[nodiscard]] bool IsWallCulled(const Level& level, const Wall& wall) const;
    [[nodiscard]] bool IsEntityCulled(const ComponentTransform& transform) const;

    // The player the frame's camera doesn't draw, see PlayerCamera::HiddenBodyOf.
    // Its shadow stays.
    ID hiddenBodyID = static_cast<ID>(-1);

    // ---- View models (ComponentModel::drawAsViewModel) ----
    // Drawn after the world, over it, with a depth buffer of their own and the
    // camera's View Model FOV. They mark the stencil, and UI with a lower Draw
    // Order leaves the marked pixels out, so it's behind them although it's
    // drawn later (after the post shaders, which the view models go through).

    // The camera whose view models the frame shows. INVALID: none (the
    // editor's camera, which draws them with the world, and 3rd person).
    ID viewModelCameraID = static_cast<ID>(-1);
    // Set while they're drawn: BuildGpuModels takes only them.
    bool drawingViewModels = false;
    // This frame's are drawn, and the stencil the UI tests has their pixels.
    bool viewModelsDrawn = false;
    int viewModelDrawOrder = 0;
    // They're lit where the eye is: a hand can be past a wall.
    int viewModelSector = -1;
    int viewModelLightList = -1;

    // Under the frame's view model camera.
    [[nodiscard]] bool IsFrameViewModel(ID ownerID) const;
    // There's something for DrawViewModels to draw. Also sets where they're lit.
    bool PrepareViewModels(const ComponentCamera& camera, const Vector3& eye);
    // A model packed for the GPU: once a frame, whichever views, gateways and
    // shadows show it.
    [[nodiscard]] RendererGpu::GpuModelInstance PackModel(const ComponentModel& model, const ComponentTransform& transform);
    std::vector<RendererGpu::GpuModelInstance> packedModels; // as level.models
    std::vector<std::uint8_t> modelPacked;                   // cleared by BuildGpuLights
    // Whether this pass (a view of the world, a light's shadows, the view
    // models) leaves the model out.
    [[nodiscard]] bool SkipsModel(const ComponentModel& model, const ComponentTransform& transform) const;
    // UI with this Draw Order is behind the view models.
    [[nodiscard]] bool IsBehindViewModels(const int drawOrder) const { return viewModelsDrawn && drawOrder < viewModelDrawOrder; }

    // ---- Camera ----

    enum class FrameCamera {
        Ready,
        NoCamera, // in game, no active camera or its entity is disabled: draw the no-camera screen
        Failed
    };

    // The camera this frame is drawn from: the editor camera, or the level's
    // active one.
    FrameCamera ResolveFrameCamera(Level& level, ComponentCamera*& camera, ComponentTransform*& cameraTransform);
    // Where the eye is: the game camera's transform lifted by its player
    // controller's eye height, with step smoothing; the editor camera's own.
    ComponentTransform ComputeRenderCameraTransform(Level& level, ComponentCamera& camera, const ComponentTransform& cameraTransform);

    // This frame's working gateways.
    std::vector<Gateways::Opening> gatewayOpenings;

    // One view through a gateway (see OpenGLGateway.cpp).
    struct GatewayView {
        ComponentCamera camera;           // matrices already built
        Vector3 eye;
        const Wall* exitWall = nullptr;   // the wall this view looks out of
        Vector4 clipPlane;                // world (x, y, z, 1) dot plane >= 0 is kept
        bool clipped = false;
        int depth = 0;                    // gateways gone through
        int scissor[4] = {0, 0, 0, 0};    // x, y, width, height in pixels, from the bottom left
    };

    struct SeenGateway {
        const Gateways::Opening* opening;
        int scissor[4];
    };

    // The openings `view` shows, before any is drawn: drawing a view through
    // one replaces the visibility this view was culled with.
    std::vector<SeenGateway> CollectSeenGateways(const GatewayView& view) const;
    // The view through `opening` from `view`.
    static GatewayView ViewThrough(const GatewayView& view, const SeenGateway& seen);

    // ---- UI ----

    // The light at the camera, for UI Sprites that show a material
    // (RendererCoreUILights.cpp). In the camera's space: x right, y up, z ahead.
    static constexpr int MAX_UI_LIGHTS = 8;             // in UI.fs.glsl too
    static constexpr float UI_LIGHT_DISTANCE = 24.0f; // how far ahead the UI hangs, as UI.fs.glsl's

    struct UILights {
        bool active = false; // false: UI is drawn as it is
        Vector3 sectorLoss;  // what the sector's light takes off, 0 = fully lit
        Vector2 viewTan;     // of half the view, across and up
        int count = 0;
        // Three each, as the first three of GpuLight. Shadows are in the colour.
        std::array<Vector4, MAX_UI_LIGHTS * 3> lights;
    };
    UILights uiLights;

    // Once a frame, after BuildGpuLights and the camera's matrices.
    void BuildUILights(Level& level, const ComponentCamera& camera, const ComponentTransform& eye);
    [[nodiscard]] bool LightPasses(const RayHit& hit) const;
    [[nodiscard]] float LightReaching(Level& level, const Vector3& light, const Vector3& eye, const Vector3& right, const Vector3& up) const;

    // What DrawUIRectangle draws for a UI Sprite.
    struct UISpriteDraw {
        UISystem::ImageDraw image;
        Vector4 color255;
        float rotation = 0.0f; // degrees
        const std::string* texture = nullptr; // empty = a solid rectangle
    };

    // The sprite with its state look, parent and fill worked out. nullopt if
    // there's nothing to draw (disabled, hidden, see-through, an empty fill).
    std::optional<UISpriteDraw> PrepareUISprite(const Level& level, const ComponentUISprite& sprite) const;

    // ---- 2D editor labels ----

    struct PlacedEditor2DLabel {
        const Editor2D::Label* label;
        FT_Face face;
        float x;
        float baseline;
    };

    // Where each of `layer`'s labels goes, and the backdrops (pills, tags)
    // drawn under them. Only the ones `batch` takes.
    void LayoutEditor2DLabels(const Editor2D::Frame& frame, int layer, const Editor2D::LabelBatch& batch,
                              std::vector<PlacedEditor2DLabel>& placed, std::vector<Editor2D::GpuOverlayVertex>& backdrops);
    // The background image's tiles as one quad; false when there's nothing to draw.
    static bool BuildEditor2DBackground(const Editor2D::Frame& frame, const GPUTexture& texture, std::vector<Editor2D::GpuOverlayVertex>& quad);
};

#endif
