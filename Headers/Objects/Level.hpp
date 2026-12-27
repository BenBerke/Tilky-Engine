//
// Created by berke on 5/2/2026.
//

#ifndef TILKY_ENGINE_LEVEL_H
#define TILKY_ENGINE_LEVEL_H

#include <AL/al.h>
#include <algorithm>
#include <array>
#include <vector>
#include <string>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <glad/glad.h>
#include <vulkan/vulkan_core.h>

#include "Components.hpp"
#include "Entity.hpp"
#include "Loadables.hpp"
#include "Sky.hpp"
#include "VectorIndexCache.hpp"
#include "Linedef.hpp"
#include "Event.hpp"
#include "Headers/GlobalEventVariables.hpp"
#include "Headers/Runtime/Renderer/RendererBackend.hpp"

struct ListenerSettings {
    float masterGain = 1.0f;
    float dopplerFactor = 0.0f;
    float speedOfSound = 343.3f;
    ALenum distanceModel = AL_INVERSE_DISTANCE_CLAMPED;

    // Falloff of sounds played once at a place: Play Sound dispatches, doors,
    // lifts and Audio.PlayAt. The defaults are a new Audio Source's.
    float oneShotReferenceDistance = 1.0f;
    float oneShotMaxDistance = 10000.0f;
};

// Where Show Message text sits on screen.
enum class MessageAnchor : uint8_t {
    TOP_LEFT, TOP_CENTER, TOP_RIGHT,
    MIDDLE_LEFT, CENTER, MIDDLE_RIGHT,
    BOTTOM_LEFT, BOTTOM_CENTER, BOTTOM_RIGHT
};

enum class MessageTextAlign : uint8_t { LEFT, CENTER, RIGHT };

// How the level's Show Message dispatches look (their text colour is the
// dispatch's own). Sizes are pixels at the project's UI Reference Height,
// scaled with the window like UI Text's Font Size.
struct MessageStyle {
    std::string font; // relative to Assets, with its extension; empty = the default font
    float fontSize = 36.0f;

    MessageAnchor anchor = MessageAnchor::TOP_CENTER;
    Vector2 offset = {0.0f, 100.0f}; // from the anchor, +x right, +y down
    MessageTextAlign align = MessageTextAlign::CENTER; // the lines inside the box
    float wrapWidth = 0.0f; // lines longer than this wrap between words; 0 = no wrapping

    bool background = false;
    Vector4 backgroundColor = {0.0f, 0.0f, 0.0f, 0.6f}; // RGBA 0..1, tints the texture
    std::string backgroundTexture; // stretched over the box; empty = a solid box
    Vector2 padding = {16.0f, 8.0f}; // between the text and the box's edges

    bool shadow = false;
    Vector4 shadowColor = {0.0f, 0.0f, 0.0f, 0.75f};
    Vector2 shadowOffset = {2.0f, 2.0f};

    bool outline = false;
    Vector4 outlineColor = {0.0f, 0.0f, 0.0f, 1.0f};
    float outlineThickness = 2.0f;

    // Seconds, inside the message's duration (shortened together if they
    // don't fit in it).
    float fadeIn = 0.0f;
    float fadeOut = 0.0f;

    // Off: a new message replaces the shown one. On: messages stack, newest
    // at the top, `spacing` apart, the oldest going once there are more
    // than `maxMessages`.
    bool stack = false;
    int maxMessages = 5;
    float spacing = 8.0f;

    bool operator==(const MessageStyle&) const = default;
};

// The level's music: a list of sound files played one after another by
// MusicPlayer (Runtime/Sound), unpositioned. Lua's Music table and the Music
// dispatch control it while playing.
struct MusicSettings {
    enum Mode : uint8_t {
        ONCE = 0,      // through the list, then stop
        LOOP = 1,      // back to the first after the last
        PING_PONG = 2, // 1, 2, 3, 2, 1, 2...
        SHUFFLE = 3    // every track once in a random order, then a new order
    };

    std::vector<std::string> tracks; // Assets-relative sound files
    bool playOnStart = true;
    Mode mode = LOOP;
    float volume = 1.0f;
    float fade = 0.0f; // seconds of fade out / in when switching or stopping, 0 = cut
    float gap = 0.0f;  // seconds of silence between a track ending and the next

    bool operator==(const MusicSettings&) const = default;
};

struct WorldSettings {
    float gravity = 1225.0f; // units per second, each second: Doom's 1 a tic, each tic

    // Most physics sub-steps per frame. A frame where something moves fast
    // for its size is split into up to this many, so it can't skip through
    // a wall; 1 turns sub-stepping off.
    int maxPhysicsSubsteps = 8;

    // What Cursor.lockState / Cursor.visible are set to when this level
    // starts (Play, the exported game, Game.LoadLevel), before its scripts'
    // Start. Locked is CursorLockMode.Locked, unlocked None.
    bool lockCursorOnStart = true;
    bool hideCursorOnStart = true;

    // This level's own event variables (IDs without GLOBAL_EVENT_VARIABLE_BIT;
    // project-wide ones are in GlobalEventVariables). The value is the
    // starting value in the editor and the live one during play. Play restores
    // the editor snapshot and Game.LoadLevel re-reads the file, so they reset
    // on every level load.
    std::unordered_map<EventVariableID, float> eventVariables;

    std::unordered_map<EventVariableID, std::string> eventVariableNames;
    std::unordered_map<std::string, EventVariableID> eventVariableIdsByName;
    EventVariableID nextEventVariableID = 1; // 0 stays unused, deleted IDs aren't reused

    // The level's own events and dispatches (EventOwnerKind::LEVEL).
    std::vector<Event> events;
    std::vector<Dispatch> dispatches;

    MessageStyle messageStyle;

    MusicSettings music;

    // The UI layouts (UILayouts) this level shows, by layout ID, bottom
    // first. The level's own UI draws on top of all of them.
    std::vector<std::uint64_t> uiLayouts;
};

// The level's Texture Filtering Preset. The values are saved as numbers, so
// they keep their places: RETRO and LOW_RES are no longer offered (they drew
// exactly like PIXEL_ART_SMOOTH_DISTANCE and REALISTIC_NORMAL), and levels
// saved with them load as those (LevelSerialization).
enum RendererTextureSettings {
    PIXEL_ART_SHIMMERY,
    PIXEL_ART_LESS_MOIRE,
    PIXEL_ART_SMOOTH_DISTANCE,
    REALISTIC_NORMAL,
    RETRO,   // retired: loads as PIXEL_ART_SMOOTH_DISTANCE
    LOW_RES, // retired: loads as REALISTIC_NORMAL
    CUSTOM,

    COUNT,
};

struct CustomRendererSettings {
    enum class FilterMode : bool {
        NEAREST = false,
        LINEAR = true,
    };

    enum class MipmapMode : uint8_t {
        NONE,
        NEAREST,
        LINEAR,
    };

    enum class WrapMode : uint8_t {
        REPEAT,
        MIRROR_REPEAT,
        CLAMP_TO_EDGE,
        CLAMP_TO_BORDER,
        MIRROR_CLAMP_TO_EDGE
    };

    bool generateMipmaps = true;

    FilterMode magFilter = FilterMode::NEAREST;
    FilterMode minFilter = FilterMode::NEAREST;
    MipmapMode mipmapMode = MipmapMode::LINEAR;

    WrapMode addressU = WrapMode::REPEAT;
    WrapMode addressV = WrapMode::REPEAT;
    WrapMode addressW = WrapMode::REPEAT;

    float aniostropy = 1.0f; // 1.0f = off, > 1.0f = enabled up to GPU max
    float lodBias = .0f;
    float minLoad = .0f;
    float maxLoad = 1000.0f;

    float maxAniostropy = 1.0f;
    float maxLodBias = .0f;
    bool supportAniostropy = false;

    struct OpenGL {
        GLint baseLevel = 0;
        GLint maxLevel = 1000;
        GLfloat borderColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        GLenum compareMode = GL_NONE;
        GLenum compareFunc = GL_LEQUAL;
    };

    struct Vulkan {
        VkBool32 compareEnable = VK_FALSE;
        VkCompareOp compareOp = VK_COMPARE_OP_ALWAYS;
        VkBorderColor borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
        VkBool32 unnormalizedCoordinates = VK_FALSE;
    };

    union Setting {
        OpenGL gl{};
        Vulkan vk;
    };

    // Which member of `backend` is live: the project's renderer
    // (ProjectManager::GetRenderer) when the level was loaded or edited.
    RendererBackend backendType = RendererBackend::OPENGL;
    Setting backend{};

    // Makes `type`'s member live, at its defaults, if it was not already.
    void UseBackend(const RendererBackend type) {
        if (backendType == type) return;
        backendType = type;
        if (type == RendererBackend::VULKAN) backend.vk = Vulkan{};
        else backend.gl = OpenGL{};
    }
};

// What a level filters textures for, each with its own setting.
enum class TextureUse : uint8_t {
    Walls,
    Flats,   // floors and ceilings
    Sprites, // with particles, stains and UI images
    Models,

    COUNT
};

constexpr size_t TEXTURE_USE_COUNT = static_cast<size_t>(TextureUse::COUNT);

struct TextureFilterSetting {
    RendererTextureSettings preset = PIXEL_ART_SHIMMERY;
    std::optional<CustomRendererSettings> custom;
};

inline constexpr int MAX_LIGHT_STEPS = 16; // RendererSettings::lightSteps
inline constexpr int MIN_SHADOW_RESOLUTION = 128; // RendererSettings::shadowResolution
inline constexpr int MAX_SHADOW_RESOLUTION = 2048;

enum class ShadowEdges : std::uint8_t {
    SOFT = 0,
    HARD = 1 // blocky, each block one pixel of the shadow map
};

struct RendererSettings {
    std::array<TextureFilterSetting, TEXTURE_USE_COUNT> textureFilters; // by TextureUse

    [[nodiscard]] TextureFilterSetting& Filter(const TextureUse use) { return textureFilters[static_cast<size_t>(use)]; }
    [[nodiscard]] const TextureFilterSetting& Filter(const TextureUse use) const { return textureFilters[static_cast<size_t>(use)]; }

    // Fake contrast, in sector light units (0-255): walls running along Z
    // are lit this much brighter than their sector, walls along X this much
    // darker, and angled walls blend smoothly in between. 0 turns it off.
    float wallContrast = 16.0f;

    // Surfaces darken with distance from the camera. Full light up to Start,
    // fading to Darkest (a multiplier, 1 turns the fade off) at End. World units.
    float distanceLightStart = 256.0f;
    float distanceLightEnd = 1536.0f;
    float distanceLightDarkest = 0.18f;

    // How much walls darken toward their edges (fake contact shadow), as a
    // fraction of their light at the very edge. 0 turns it off.
    float wallEdgeShading = 0.28f;

    // Splits Lights' fade into this many visible bands, for a look closer to
    // Doom's. 0 = smooth.
    int lightSteps = 0;

    // Lights with castShadows. The resolution is a Spot light's, in pixels
    // each way; a Point light has half of it in each of its six directions.
    ShadowEdges shadowEdges = ShadowEdges::SOFT;
    int shadowResolution = 1024;

    // How many Particle Emitter particles and stains can exist at once. Over
    // the cap, the oldest are removed to make room.
    int maxParticles = 2048;
    int maxStains = 256;

    // How many gateways deep a view goes: 1 shows through a gateway but not
    // through a gateway seen in it. Openings past it are drawn black.
    // Sounds are heard through chains of gateways up to the same depth.
    int gatewayDepth = 2;

    // Off: walls, or flats (floors and ceilings), are drawn from behind too.
    // The Scene view goes by its own toggle instead
    // (IRenderer::SetEditorBackfaceCulling), and Models by
    // ComponentModel::culling.
    bool wallBackfaceCulling = true;
    bool flatBackfaceCulling = true;
};

// What one of a level's texture settings asks the GPU for: the preset, or
// Custom's fields. Both renderers sample walls, floors, sprites (the atlas)
// and models from this. The atlas is always clamped and has no hardware
// mips, because its shader tiles each texture and picks its mips itself: the
// wraps, border colour and anisotropy are for models only.
struct TextureSampling {
    using Custom = CustomRendererSettings;

    bool mipmaps = false;    // make (OpenGL) and use the smaller copies
    bool magLinear = false;
    bool minLinear = false;
    Custom::MipmapMode mipmapMode = Custom::MipmapMode::NONE; // NONE whenever !mipmaps
    float anisotropy = 1.0f; // 1 = off; each renderer clamps to its GPU's limit
    float lodBias = 0.0f;
    float minLod = 0.0f;
    float maxLod = 1000.0f;
    Custom::WrapMode wrapU = Custom::WrapMode::REPEAT;
    Custom::WrapMode wrapV = Custom::WrapMode::REPEAT;
    std::array<float, 4> borderColor{0.0f, 0.0f, 0.0f, 0.0f}; // OpenGL
    VkBorderColor vkBorderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK; // Vulkan, float colours only
    int baseLevel = 0;       // OpenGL only
    int maxLevel = 1000;     // OpenGL only

    bool operator==(const TextureSampling&) const = default;
};

inline TextureSampling ResolveTextureSampling(const TextureFilterSetting& setting) {
    using Custom = CustomRendererSettings;
    TextureSampling sampling;

    switch (setting.preset) {
        case PIXEL_ART_LESS_MOIRE:
            sampling.mipmaps = true;
            sampling.mipmapMode = Custom::MipmapMode::NEAREST;
            break;
        case PIXEL_ART_SMOOTH_DISTANCE:
        case RETRO:
            sampling.mipmaps = true;
            sampling.mipmapMode = Custom::MipmapMode::LINEAR;
            break;
        case REALISTIC_NORMAL:
        case LOW_RES:
            sampling.mipmaps = true;
            sampling.magLinear = true;
            sampling.minLinear = true;
            sampling.mipmapMode = Custom::MipmapMode::LINEAR;
            break;
        case CUSTOM: {
            const Custom custom = setting.custom.value_or(Custom{});
            sampling.mipmaps = custom.generateMipmaps && custom.mipmapMode != Custom::MipmapMode::NONE;
            sampling.magLinear = custom.magFilter == Custom::FilterMode::LINEAR;
            sampling.minLinear = custom.minFilter == Custom::FilterMode::LINEAR;
            sampling.mipmapMode = sampling.mipmaps ? custom.mipmapMode : Custom::MipmapMode::NONE;
            sampling.anisotropy = std::max(custom.aniostropy, 1.0f);
            sampling.lodBias = custom.lodBias;
            sampling.minLod = std::max(custom.minLoad, 0.0f);
            sampling.maxLod = std::max(custom.maxLoad, sampling.minLod);
            sampling.wrapU = custom.addressU;
            sampling.wrapV = custom.addressV;
            if (custom.backendType == RendererBackend::VULKAN) {
                // Integer border colours don't suit the RGBA8 textures: their float twins.
                switch (custom.backend.vk.borderColor) {
                    case VK_BORDER_COLOR_INT_OPAQUE_BLACK:
                    case VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK:
                        sampling.vkBorderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
                        sampling.borderColor = {0.0f, 0.0f, 0.0f, 1.0f};
                        break;
                    case VK_BORDER_COLOR_INT_OPAQUE_WHITE:
                    case VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE:
                        sampling.vkBorderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
                        sampling.borderColor = {1.0f, 1.0f, 1.0f, 1.0f};
                        break;
                    default:
                        break;
                }
            }
            else {
                const Custom::OpenGL& gl = custom.backend.gl;
                for (int i = 0; i < 4; ++i) sampling.borderColor[i] = gl.borderColor[i];
                sampling.baseLevel = std::max(gl.baseLevel, 0);
                sampling.maxLevel = std::max(gl.maxLevel, sampling.baseLevel);
            }
            break;
        }
        case PIXEL_ART_SHIMMERY:
        default:
            break;
    }

    return sampling;
}

inline TextureSampling ResolveTextureSampling(const RendererSettings& settings, const TextureUse use) {
    return ResolveTextureSampling(settings.Filter(use));
}

constexpr int MAX_GATEWAY_DEPTH = 8;

constexpr float MAX_WALL_CONTRAST = 64.0f;

// Smallest gap allowed between a sector floor and its ceiling.
constexpr float MIN_ROOM_HEIGHT = 0.0f;

// One entity's Snap to Wall (Headers/Editor/WallSnap.hpp). Editor-only: saved
// in the level file's metadata, which the game never reads.
struct WallSnapData {
    static constexpr float DEFAULT_GAP = 0.05f;

    ID wallID = INVALID_ID;
    float side = 1.0f; // +1 or -1: which side of the wall
    float gap = DEFAULT_GAP;
};

// How many selection groups the editors have. The editor's shortcut table,
// built into the game too, has a row per group.
constexpr int EDITOR_SELECTION_GROUP_COUNT = 10;

// Editor-only, like WallSnapData: saved in the level file's metadata. The
// game has these types and Level's fields below too, so both executables
// share one Level layout (and one set of compiled runtime objects), but it
// never reads or writes them.

// Ctrl+Alt+digit stores the selection here, Alt+digit brings it back.
// Shared by the 2D and runtime editors.
struct EditorSelectionGroup {
    std::vector<ID> walls;
    std::vector<ID> sectors;
    std::vector<ID> linedefs;
    std::vector<ID> entities;

    [[nodiscard]] bool Empty() const {
        return walls.empty() && sectors.empty() && linedefs.empty() && entities.empty();
    }
};


// A note left in the level: on a wall, sector, linedef or entity, or a pin
// standing on its own at `position`.
enum class EditorCommentTarget : uint8_t { PIN, WALL, SECTOR, LINEDEF, ENTITY };

struct EditorComment {
    ID id = INVALID_ID;
    EditorCommentTarget target = EditorCommentTarget::PIN;
    ID targetID = INVALID_ID; // unused for pins
    Vector2 position = {0.0f, 0.0f}; // pins only: map X and Z
    std::string text;
};

// The 2D editor's grid: rotated by `angle` degrees about `origin`. Snapping
// and the grid dots both follow it.
struct EditorGridTransform {
    Vector2 origin = {0.0f, 0.0f};
    float angle = 0.0f;

    [[nodiscard]] bool IsDefault() const { return origin.x == 0.0f && origin.y == 0.0f && angle == 0.0f; }
};

// A texture repeated over the whole 2D canvas, under the map. Its tiles
// start at the map's origin and move with the view; `scale` is the map units
// one texture pixel covers.
struct EditorBackgroundImage {
    std::string texture;
    float scale = 1.0f;
    float opacity = 0.5f;
    bool visible = true;
};

struct Level {
    LevelID id = 0;
    std::string name;

    std::vector<Entity> entities;

    ID nextEntityID = 1;

    std::vector<Wall> walls;
    std::vector<Sector> sectors;
    std::vector<Linedef> linedefs;

    // These are needed so that walls/sectors dont get their IDs mixed up from deletion
    std::unordered_map<ID, int> sectorIDToIndex;
    std::unordered_map<ID, int> wallIDToIndex;
    std::unordered_map<ID, int> linedefIDToIndex;

    ID nextSectorID = 0;
    ID nextWallID = 0;
    ID nextLinedefID = 0;

    std::vector<Texture> textures;
    std::vector<Sound> sounds;

    ListenerSettings listenerSettings;
    WorldSettings worldSettings;
    RendererSettings rendererSettings;
    SkySettings sky;

    ComponentStorage<ComponentTransform> transforms;
    ComponentStorage<ComponentSprite> sprites;
    ComponentStorage<ComponentAudioSource> audioSources;
    ScriptComponentStorage scripts;
    ComponentStorage<ComponentPlayerController> playerControllers;
    ComponentStorage<ComponentCamera> cameras;
    ColliderStorage colliders;
    ComponentStorage<ComponentRigidbody> rigidbodies;
    ComponentStorage<ComponentModel> models;
    ComponentStorage<ComponentFlipbook> flipbooks;
    ComponentStorage<ComponentPathfinder> pathfinders;
    ComponentStorage<ComponentMonsterAI> monsterAIs;
    ComponentStorage<ComponentParticleEmitter> particleEmitters;
    ComponentStorage<ComponentModelAnimation> modelAnimations;
    ComponentStorage<ComponentLight> lights;

    ComponentStorage<ComponentUITransform> ui_transforms;
    ComponentStorage<ComponentUISprite> ui_sprites;
    ComponentStorage<ComponentUIText> ui_texts;
    ComponentStorage<ComponentUIButton> ui_buttons;
    ComponentStorage<ComponentUIToggle> ui_toggles;

    // Runtime only: the screen (or the UI panel's preview) the UI Transforms
    // were last resolved for, in pixels. Zero before that.
    Vector2 uiScreenSize = {0.0f, 0.0f};

    // Editor-only; unused in the game (see EditorSelectionGroup above).
    Vector2 editorCamPos = {0.0f, 0.0f};
    Vector3 runtimeCamPos = {0.0f, 0.0f, 0.0f};
    Vector2 runtimeCamRot = {.0f, .0f};

    // Snapped entities, by entity ID.
    std::unordered_map<ID, WallSnapData> wallSnaps;

    // The editor's Snap to Floor toggle (MapQueries::ApplyEditorFloorSnaps):
    // every entity snaps unless it is listed here, so new entities and
    // entities of levels saved before the toggle start snapped.
    std::unordered_set<ID> floorSnapOff;

    std::array<EditorSelectionGroup, EDITOR_SELECTION_GROUP_COUNT> selectionGroups;

    std::vector<EditorComment> comments;
    ID nextCommentID = 1;

    EditorGridTransform gridTransform;
    EditorBackgroundImage backgroundImage;
    Entity* GetEntity(ID entityID);
    const Entity* GetEntity(ID entityID) const;

    // Runtime only: the LevelEpoch this level's walls, sectors and linedefs
    // came in with.
    std::uint32_t geometryEpoch = 0;

    // Runtime only: the UI layouts Lua hid (UI.SetLayoutVisible). Their
    // entities aren't drawn and their buttons don't respond.
    std::vector<std::uint64_t> hiddenUILayouts;

    // For script handles made at LevelEpoch `epoch`. An entity that came
    // into the level after that isn't the one the handle meant (it is from
    // an earlier level and wasn't carried): nullptr, with a warning the
    // first time. Same for walls, sectors and linedefs, which are all new
    // after a switch.
    Entity* GetEntityForHandle(ID entityID, std::uint32_t epoch);
    [[nodiscard]] bool IsEntityHandleCurrent(ID entityID, std::uint32_t epoch) const;
    [[nodiscard]] bool IsGeometryHandleCurrent(std::uint32_t epoch, const char* kind, ID id) const;

    // A UI entity of a layout hidden with UI.SetLayoutVisible.
    [[nodiscard]] bool IsUIHidden(ID entityID) const;

    ID CreateEntity(bool uiEntity);
    ID CreateEntity(Entity& entity);
    void DestroyEntity(ID entityID);
    void DestroyEntity(const Entity& entity);

    // Only one camera and one player controller are active in the whole
    // level at a time, counting each component (an entity can have several).
    // These tick the given one on and untick every other, including its
    // siblings. Unticking the active one is a plain isActive = false, which
    // leaves none active.
    void ActivateCamera(const ComponentCamera& camera);
    void ActivatePlayerController(const ComponentPlayerController& controller);

    // Sets the entity's enabled and copies it to its components' ownerEnabled
    // right away (colliders move in or out of physics).
    void SetEntityEnabled(Entity& entity, bool enabled);

    // Copies entity.enabled to its components' ownerEnabled.
    void ApplyEntityEnabled(Entity& entity);

    // Once a frame: applies every entity whose enabled was written directly
    // since the last apply, and re-applies the disabled ones so components
    // added to them since stay off.
    void SyncEntityEnabledStates();

    // Applies every entity, for a level that was just loaded or copied.
    void ApplyAllEntityEnabled();

    // ---- Entity parenting -------------------------------------------------
    // Enabled and every parent up the chain enabled. A disabled parent
    // takes its children out of the game too (their own flag is kept).
    [[nodiscard]] bool IsEntityActive(const Entity& entity) const;
    [[nodiscard]] bool IsEntityActive(ID entityID) const;

    // True if `ancestor` is `entityID` itself or anywhere up its parent chain.
    [[nodiscard]] bool IsEntityAncestor(ID ancestor, ID entityID) const;

    // Whether `parentID` may be `childID`'s parent: both world entities (a
    // Transform each) or both UI entities (a UI Transform each), not itself
    // or one of its own descendants. INVALID_ID (no parent) is always allowed.
    [[nodiscard]] bool CanParentEntity(ID childID, ID parentID) const;

    // Makes `parentID` the parent of `childID` (INVALID_ID unparents). With
    // keepWorld the child stays where it is; without it its current
    // position, rotation and scale become its values relative to the
    // parent. A UI child's position always counts from its parent, so
    // keepWorld works out a new one. False (nothing changed) if
    // CanParentEntity says no.
    bool SetEntityParent(ID childID, ID parentID, bool keepWorld = true);

    // Direct children, in entity order.
    [[nodiscard]] std::vector<ID> GetEntityChildren(ID entityID) const;
    // Children, their children and so on, parents before their children.
    [[nodiscard]] std::vector<ID> GetEntityDescendants(ID entityID) const;
    // `entityIDs` plus all their descendants, each once, in that order.
    [[nodiscard]] std::vector<ID> WithEntityDescendants(const std::vector<ID>& entityIDs) const;
    // `entityIDs` minus those with an ancestor in the list.
    [[nodiscard]] std::vector<ID> TopmostEntities(const std::vector<ID>& entityIDs) const;

    // DestroyEntity for it and all its descendants.
    void DestroyEntityAndChildren(ID entityID);

    // CreateEntity(copy) for `originalID` and its descendants: the copy has
    // the original's parent, the children's copies are the copy's children
    // and sit where the originals do. Returns the copies, the top one first.
    std::vector<ID> CopyEntityWithChildren(ID originalID);

    // Moves every child with its parent, once a frame and live in the
    // editor. A child moved since the last update keeps the move:
    // `keepMovedChildren` (the editor) keeps it where it was put even if the
    // parent moved too (a multi-selection moved, an undo); without it (the
    // game) the parent's move this frame is added on top, so a script's
    // move and the parent's both count. A child with an active dynamic
    // Rigidbody doesn't follow: physics moves it.
    void UpdateEntityParenting(bool keepMovedChildren);

    // Brings one entity (and its parents first) up to date, as
    // UpdateEntityParenting(false) would: for scripts reading or writing a
    // child's Transform mid-frame.
    void SyncEntityToParent(ID entityID);

    // True when some entity had a parent at the last UpdateEntityParenting
    // or SetEntityParent, so SyncEntityToParent can be skipped cheaply.
    bool anyEntityParented = false;

    // The entity's position/rotation/scale relative to its parent (its
    // world values without one). Setting writes the world transform at once.
    struct LocalTransform {
        Vector3 position = {0.0f, 0.0f, 0.0f};
        Quaternion rotation = Quaternion::Identity();
        Vector3 scale = {1.0f, 1.0f, 1.0f};
    };
    [[nodiscard]] LocalTransform GetEntityLocalTransform(ID entityID) const;
    void SetEntityLocalTransform(ID entityID, const LocalTransform& local);
    // Puts every descendant where it belongs relative to its parent, as last
    // measured: for an entity just spawned with its children and then placed.
    // Unlike UpdateEntityParenting this moves children with a Rigidbody too.
    void PlaceEntityDescendants(ID entityID);

    Sector* GetSector(ID sectorID);
    const Sector* GetSector(ID sectorID) const;

    Linedef* GetLinedef(ID linedefID);
    const Linedef* GetLinedef(ID linedefID) const;

    // True if `ancestor` is `sectorID` itself or anywhere up its parent chain.
    bool IsSectorAncestor(ID ancestor, ID sectorID) const;

    // Makes `newParentID` the parent of `childID` and updates both parents'
    // `children`. INVALID_ID as the new parent unparents the sector.
    // Returns false (and changes nothing) if either ID doesn't exist or the
    // change would create a cycle.
    bool SetSectorParent(ID childID, ID newParentID);

    // Refills every sector's `children` from the parentID fields. Call after
    // anything that replaces sectors wholesale (load, topology rebuild, undo).
    // A parentID pointing at a missing sector, or closing a cycle, is reset
    // to INVALID_ID.
    void RebuildSectorChildren();

    // Passes a change made to sector `sectorID` on to all of its descendants.
    // `floorsBefore`/`lightBefore` are the sector's values before the change,
    // its current values are the after. Numeric values (heights, slope
    // strength, colors, texture offset/scale, light) move by the same amount
    // the parent's did, so a child keeps its offset from the parent: parent
    // floor 10 -> 20 takes a child at 5 to 15. Values with no "amount"
    // (texture, slope direction, flips) are copied when the parent's changed.
    // Floor N maps to the child's floor N; per-floor values are skipped when
    // the parent's floor count changed. Descendants listed in `skip` are
    // left alone together with their subtrees - used by multi-edit, where
    // each selected sector already got its own value and passes its own
    // change down.
    void PropagateSectorChanges(ID sectorID, const std::vector<SectorFloor>& floorsBefore,
                                const Vector3& lightBefore, const std::vector<ID>& skip = {});

    // Advances every moving floor/ceiling (SectorFloor::UpdateMovement) and
    // every light fade (Sector::UpdateLightFade) by `deltaTime`, and passes
    // the change on to the sector's children, same as a value written from
    // Lua.
    void UpdateSectorMovement(float deltaTime);

    // Advances the surface clock by `deltaTime` and puts every wall piece's,
    // floor's and ceiling's frame and scroll where it says
    // (SurfaceTexture::Sync), so surfaces with the same frames stay together.
    void UpdateSurfaceAnimations(float deltaTime);

    // The surface clock back to 0 and every surface on its first frame with
    // no scroll, for each Play and level load.
    void RestartSurfaceAnimations();

    // Seconds the surface animations have run: the one timeline every wall
    // and flat animation follows. Runtime only, never saved.
    double surfaceClock = 0.0;

    // Every floor/ceiling move that ended since EventSystem last took them
    // (Sector Move Finished). Runtime only.
    std::vector<SectorMoveEnd> sectorMoveEnds;

    // Stops the floor and/or ceiling move of one of the sector's floors where
    // it is, recording each running one as a STOPPED end.
    void StopSectorMoves(ID sectorID, int floorIndex, bool floor, bool ceiling);

    struct SectorValuesSnapshot {
        ID id = INVALID_ID;
        std::vector<SectorFloor> floors;
        Vector3 light{};
    };

    // For code that edits sectors in many places at once (the editor
    // inspectors): snapshot before, run the edits, then call
    // PropagateSnapshottedSectorChanges. Only sectors with children are
    // snapshotted, since nothing else has anything to pass on. Every sector
    // whose values changed since the snapshot passes its own change down;
    // a changed sector inside another changed sector's subtree is skipped by
    // that walk, since it was edited directly and passes its own change on.
    [[nodiscard]] std::vector<SectorValuesSnapshot> SnapshotParentSectorValues() const;
    void PropagateSnapshottedSectorChanges(const std::vector<SectorValuesSnapshot>& before);

    // Level variable names can't clash with each other or with a global
    // variable, so the event menu never shows the same name twice.
    [[nodiscard]] bool IsEventVariableNameTaken(const std::string& name) const {
        return worldSettings.eventVariableIdsByName.contains(name) || GlobalEventVariables::Find(name).has_value();
    }

    // Fails (nullopt) on an empty or taken name.
    std::optional<EventVariableID> CreateEventVariable(const std::string& name, const float value = 0.0f) {
        auto& w = worldSettings;
        if (name.empty() || IsEventVariableNameTaken(name)) return std::nullopt;
        if (w.nextEventVariableID >= FIRST_RESERVED_EVENT_VARIABLE) return std::nullopt;

        const EventVariableID id = w.nextEventVariableID++;
        w.eventVariables[id] = value;
        w.eventVariableNames[id] = name;
        w.eventVariableIdsByName[name] = id;
        return id;
    }

    bool RenameEventVariable(const EventVariableID id, const std::string& newName) {
        auto& w = worldSettings;
        auto it = w.eventVariableNames.find(id);
        if (it == w.eventVariableNames.end() || newName.empty()) return false;
        if (it->second == newName) return true;
        if (IsEventVariableNameTaken(newName)) return false;

        w.eventVariableIdsByName.erase(it->second);
        it->second = newName;
        w.eventVariableIdsByName[newName] = id;
        return true; // conditions keep working: they reference the id, not the name
    }

    void DeleteEventVariable(const EventVariableID id) {
        auto& w = worldSettings;
        if (auto it = w.eventVariableNames.find(id); it != w.eventVariableNames.end()) {
            w.eventVariableIdsByName.erase(it->second);
            w.eventVariableNames.erase(it);
        }
        w.eventVariables.erase(id);
    }

    // Level or global, picked by the ID's scope bit. nullopt for a variable
    // that no longer exists (show it as missing; it reads as 0).
    [[nodiscard]] std::optional<std::string> GetEventVariableName(const EventVariableID id) const {
        if (IsGlobalEventVariable(id)) return GlobalEventVariables::GetName(id);

        const auto it = worldSettings.eventVariableNames.find(id);
        if (it == worldSettings.eventVariableNames.end()) return std::nullopt;
        return it->second;
    }

    // By name, level first (names never clash, so the order doesn't matter).
    [[nodiscard]] std::optional<EventVariableID> FindEventVariable(const std::string& name) const {
        if (const auto it = worldSettings.eventVariableIdsByName.find(name); it != worldSettings.eventVariableIdsByName.end())
            return it->second;
        return GlobalEventVariables::Find(name);
    }

    // The live value, in this level's table or the global one. nullptr for a
    // variable that doesn't exist.
    [[nodiscard]] float* GetEventVariableValue(const EventVariableID id) {
        auto& values = IsGlobalEventVariable(id) ? GlobalEventVariables::Values() : worldSettings.eventVariables;
        const auto it = values.find(id);
        return it != values.end() ? &it->second : nullptr;
    }

    // What a UI Text shows: its text, or with a variable, prefix + the
    // variable's value + suffix (a missing variable reads as 0).
    [[nodiscard]] std::string ShownUIText(const ComponentUIText& text) const {
        if (text.variable == 0) return text.text;

        const auto& values = IsGlobalEventVariable(text.variable) ? GlobalEventVariables::Values() : worldSettings.eventVariables;
        const auto it = values.find(text.variable);
        return text.prefix + FormatEventNumber(it != values.end() ? it->second : 0.0f) + text.suffix;
    }

    // How much of a UI Sprite with a fill is drawn, 0..1: its Fill Amount, or
    // its variable's value / the max (a missing variable reads as 0).
    [[nodiscard]] float ShownFillAmount(const ComponentUISprite& sprite) const {
        const auto valueOf = [this](const EventVariableID id) {
            const auto& values = IsGlobalEventVariable(id) ? GlobalEventVariables::Values() : worldSettings.eventVariables;
            const auto it = values.find(id);
            return it != values.end() ? it->second : 0.0f;
        };

        float amount = sprite.fillAmount;
        if (sprite.fillVariable != 0) {
            const float max = sprite.fillMaxVariable != 0 ? valueOf(sprite.fillMaxVariable) : sprite.fillMax;
            amount = max > 0.0f ? valueOf(sprite.fillVariable) / max : 0.0f;
        }
        return amount > 0.0f ? std::min(amount, 1.0f) : 0.0f; // NaN: 0
    }

    // `objectState` / `instigatorState`: what Object State and Instigator
    // State read (EventSystem::ObjectState finds them).
    [[nodiscard]] bool CheckCondition(const Condition& condition, const float objectState = 0.0f,
                                      const float instigatorState = 0.0f) const {
        return condition.Check(worldSettings.eventVariables, GlobalEventVariables::Values(), objectState, instigatorState);
    }

private:
    // id -> index into `entities`, for GetEntity. See VectorIndexCache.
    VectorIndexCache<ID> entityIndexCache;
};

#endif // TILKY_ENGINE_LEVEL_H