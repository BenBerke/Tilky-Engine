#pragma once

#include <functional>
#include "../../Headers/Editor/Editor.hpp"
#include "../../Headers/Editor/AssetBrowser/AssetBrowser.hpp"

#include "Headers/Objects/Wall.hpp"
#include "Headers/Objects/Sector.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Objects/ComponentRegistry.hpp"
#include "Headers/Map/LevelManager.hpp"
#include "Headers/Editor/MapEditor/WallSnap.hpp"
#include "Headers/Editor/AssetBrowser/EditorTextureCache.hpp"
#include "Headers/Runtime/RuntimeEditor/TransformGizmo.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include <SDL3/SDL_render.h>
#include <SDL3/SDL_video.h>
namespace Editor2D {
    struct Frame;
}

class IRenderer;

namespace ImGuiDrawFunctions { struct MakeDoorRequest; struct MakeDoorTextures; }

namespace MapEditorInternal {
    inline constexpr float UI_FONT_SIZE = 34.0f;
    inline constexpr float LABEL_FONT_SIZE = 15.0f;

    // The 2D map canvas's size: the Map panel's (the window's until it was
    // first drawn). Canvas ("screen") coordinates start at the canvas's
    // top-left corner. The UI panel's is uiPanelSize.
    extern int screenWidth;
    extern int screenHeight;

    // The Map panel, a dockable window the map canvas is drawn into, as last
    // drawn (MapEditorUI.cpp). Origin is in window coordinates; size 0 x 0
    // until first drawn.
    extern Vector2 mapPanelOrigin;
    extern Vector2 mapPanelSize;
    // The mouse is on the Map panel's canvas with nothing of ImGui's in the
    // way (or a press that started there is still held): what the map
    // editor's clicks, wheel and hover need.
    extern bool mapMouseFree;
    // The Map panel's ImGui window ID (0 before first drawn).
    extern ImGuiID mapPanelWindowID;

    // The mouse in canvas coordinates: the window position minus the Map
    // panel's origin. What WorldToScreen/ScreenToWorld work in.
    [[nodiscard]] Vector2 MapMousePosition();

    // The mouse in ImGui's positions. Panels can be pulled out of the
    // editor window (multi-viewports), so ImGui positions are desktop
    // positions, not the window's: anything compared with a panel's rect or
    // drawn on it uses this, never InputManager::GetMousePosition().
    [[nodiscard]] Vector2 EditorMousePosition();

    // The OS window an ImGui window (a panel) is in - the editor's, or its
    // own once pulled out - and the mouse in that OS window's coordinates,
    // for cursor locks and warps.
    [[nodiscard]] SDL_Window* PanelSdlWindow(ImGuiID windowID);
    [[nodiscard]] Vector2 MouseInPanelWindow(ImGuiID windowID);

    // The editor's canvas panels: the 2D map, the runtime editor's 3D view
    // (Scene) and the UI editor's canvas.
    enum class EditorPanel {
        Map,
        Scene,
        UI
    };

    // The panel the keys go to: the last one the mouse was over (Map at
    // first). The other panels' shortcuts and fly keys are off.
    extern EditorPanel keyboardPanel;

    // Gives `panel` the keys and focuses its window (its tab comes to the
    // front if it shares a dock node), on the next ImGui frame. The Runtime
    // Editor button focuses Scene. A maximized UI panel goes back to its
    // place when another panel is focused.
    void FocusEditorPanel(EditorPanel panel);

    inline constexpr const char* UI_PANEL_WINDOW_NAME = "###UIEditorPanel";

    // Opens the UI panel if it is closed and focuses it.
    void ShowUIPanel();

    // Opens the Editor panel if hidden and brings its tab to the front of
    // its dock node, without taking keyboard focus or the keys from the
    // Map / Scene panel.
    void ShowEditorPanel();
    void ShowInspector();

    // Run once per ImGui frame, after NewFrame (Editor.cpp): moves the keys
    // to the panel under the mouse and applies a FocusEditorPanel request.
    void UpdateKeyboardPanel(bool sceneRunning);

    // The ImGui window ID of the runtime editor's Scene panel.
    [[nodiscard]] ImGuiID ScenePanelWindowID();

    // The main dock space's ID, as last drawn (0 before).
    extern ImGuiID mainDockSpaceID;

    // The runtime editor (3D view) session runs while the 2D editor does
    // (Editor.cpp). Loading or replacing the level stops it before and
    // starts it again after, for the new level. Both do nothing while the
    // editor isn't running.
    void StopRuntimeView();
    void StartRuntimeView();

    extern float editorZoom;
    extern double GRID_SIZE; // the user's grid/snap spacing (Grid & Snapping panel). Ignored on the 2D map while gridScalesWithZoom is on; read SnapGridSize() there.
    constexpr float MIN_EDITOR_ZOOM = std::numeric_limits<float>::min();
    constexpr float MAX_EDITOR_ZOOM = std::numeric_limits<float>::max();
    constexpr double MIN_GRID_SIZE = std::numeric_limits<float>::min();
    constexpr double MAX_GRID_SIZE = 2048.0;
    constexpr double DEFAULT_GRID_SIZE = 16.0;

    // User Setting "Grid Scales With Zoom" (UDB's dynamic grid). On: the 2D
    // map grid (drawn and snapped) is ZoomGridSize(), worked out from
    // editorZoom alone; GRID_SIZE is left untouched and ignored there.
    // Off: the grid is GRID_SIZE at every zoom.
    extern bool gridScalesWithZoom;
    double ZoomGridSize();
    double SnapGridSize(); // what the 2D map draws and snaps to right now

    // An entity's square on the 2D map is entitySquareSize units across at
    // Transform scale 1 (User Settings), never under MIN_ENTITY_SQUARE_WORLD.
    constexpr float DEFAULT_ENTITY_SQUARE_SIZE = 16.0f;
    constexpr float MIN_ENTITY_SQUARE_SIZE = 1.0f;
    constexpr float MAX_ENTITY_SQUARE_SIZE = 256.0f;
    constexpr float MIN_ENTITY_SQUARE_WORLD = 1.0f;

    // Below this world-space size, a drawing tool's shape is considered
    // degenerate (zero-width rectangle, zero-radius circle, a curve
    // whose start/end coincide, etc.) and is refused rather than
    // committed. Shared between the tool logic (MapEditorGeometry.cpp)
    // and the live-preview colouring (MapEditorDrawing.cpp) so the
    // preview's valid/invalid tint always matches what a click would do.
    constexpr float MIN_DRAW_SHAPE_DIMENSION = 0.25f;

    // Hard ceiling on how many step sectors the Staircase tool will ever
    // generate in one commit - guards against a tiny Step Length (or a
    // directly-typed huge Step Count) turning one rectangle drag into
    // thousands of sliver sectors. BuildStaircasePlan rejects with a
    // localised error instead of generating past this.
    constexpr int MAX_STAIRCASE_STEPS = 500;

    // MODE_GEOMETRY took over the slot (and the default) MODE_DOT used
    // to hold: dots are no longer a user-facing object type, and editing
    // the wall graph replaced placing them. Sector selection, editing and
    // creation stay entirely in MODE_SECTOR - MODE_GEOMETRY never edits a
    // sector directly, it edits walls and lets the existing topology pass
    // re-derive the sectors around them.
    enum Mode {
        MODE_GEOMETRY,
        MODE_SECTOR,
        MODE_ENTITY,

        MODE_COUNT
    };

    // Sector Mode's geometry-building tools. DRAWTOOL_FREEHAND covers the
    // pre-existing point-by-point chain (including its manualSectorMode
    // sub-toggle, which is unchanged); the rest are additive.
    enum DrawTool {
        DRAWTOOL_FREEHAND,
        DRAWTOOL_RECTANGLE,
        DRAWTOOL_POLYGON,
        DRAWTOOL_CIRCLE,
        DRAWTOOL_CURVE,
        DRAWTOOL_STAIRCASE,

        DRAWTOOL_COUNT
    };

    // Staircase tool: which inputs determine the step count/height. See
    // BuildStaircasePlan (MapEditorGeometry.cpp) for the exact formulas.
    enum StaircaseCalculationMode {
        STAIRCASE_CALC_STEP_HEIGHT,   // step height + step length -> step count from the rectangle
        STAIRCASE_CALC_TARGET_HEIGHT, // target floor height + step length -> step count, then back-solve step height
        STAIRCASE_CALC_STEP_COUNT,    // step count + step height -> step length from the rectangle

        STAIRCASE_CALC_COUNT
    };

    // Which world axis the staircase progresses along. Horizontal uses the
    // drawn rectangle's width (world X); Vertical uses its height, which is
    // world Z (see the Vector2 world-space convention noted on
    // StaircaseStepSpan below).
    enum StaircaseDirection {
        STAIRCASE_DIR_HORIZONTAL,
        STAIRCASE_DIR_VERTICAL,

        STAIRCASE_DIR_COUNT
    };

    // Which point the Curve tool is currently waiting for.
    enum CurveStage {
        CURVE_STAGE_START,
        CURVE_STAGE_END,
        CURVE_STAGE_CONTROL,
    };

    // A Dot is a free-floating, off-grid-capable editor reference point
    // with a stable ID. It is editor-session data (kept in
    // MapEditorInternal, NOT in Level/LevelSerialization), used as a snap
    // target for sector chains.
    //
    // Dots are INTERNAL ONLY now that Dot Mode has become MODE_GEOMETRY:
    // nothing creates, selects, deletes or lists them from the UI any
    // more. The container and its lifecycle are kept because three live
    // readers still consult it - ResolveSnapPoint (snap candidates),
    // IsPointOnExistingGeometry (did a chain click land on existing
    // geometry) and FindExistingCorner (manual-sector corner picking) -
    // so removing it is a deliberate, separate change to those three,
    // not part of dropping the mode.
    struct Dot {
        ID id = INVALID_ID;
        Vector2 position{};
    };

    // Snapshot of the sector-creation parameters from the Editor menu, taken
    // the instant a chain starts
    struct PendingSectorParams {
        std::string wallTopTexture;
        std::string wallBottomTexture;

        std::vector<SectorFloor> floors = {
            {
                {0.0f, {}},
                {40.0f, {}}
            }
        };

        Vector3 lightValue = {255.0f, 255.0f, 255.0f};
        Vector4 wallColor = {1.0f, 1.0f, 1.0f, 1.0f};
    };

    // Whole-operation undo snapshot for ApplyDrawnGeometry - it can create
    // and split many walls and sectors in one call, so a single
    // UNDO_GEOMETRY step carries exactly one of these rather than
    // pushing a separate undo step per internal wall split. Captured
    // before the call is attempted; only kept (pushed onto undoSteps)
    // if the call actually succeeds.
    struct GeometrySnapshot {
        std::vector<Wall> walls;
        std::vector<Sector> sectors;
        std::vector<Linedef> linedefs;
        ID nextWallID = 0;
        ID nextSectorID = 0;
        ID nextLinedefID = 0;

        ID selectedSectorID = INVALID_ID;
        ID selectedWallID = INVALID_ID;
        std::vector<ID> selectedWalls;
        ID selectedLinedefID = INVALID_ID;
        std::vector<ID> selectedLinedefs;
        bool editingSector = false;
        bool editingWall = false;
        bool editingLinedef = false;
    };

    // One generated step of an in-progress or committed staircase. Corners
    // are a closed quad in the same a/b/c/d winding the Rectangle tool
    // uses (see HandleRectangleClick) - the Vector2 world-space
    // convention throughout the Map Editor is (world X, world Z), matching
    // how DrawEntities()/HandleEditorInput() feed transform.x/transform.z
    // into WorldToScreen, so this needs no separate axis mapping.
    struct StaircaseStepSpan {
        Vector2 corners[4];
        float floorHeight = 0.0f;
        float ceilHeight = 0.0f;
        int index = 0; // 0 = bottom/starting step, increasing toward the top
    };

    // Everything BuildStaircasePlan derives from two corners and the
    // current Staircase panel settings: validated, divided into steps,
    // ready either to preview or to commit. The live preview
    // (MapEditorDrawing.cpp), the settings-panel readout
    // (MapEditorUI.cpp) and the commit path (HandleStaircaseClick) all
    // consume the exact same plan, so none of them can disagree about
    // what a given rectangle produces.
    struct StaircasePlan {
        bool valid = false;
        std::string error; // localised; meaningful only when !valid

        // Non-blocking notices - the plan is still valid/creatable.
        bool headroomWarning = false;      // Raise Ceiling is off and >=1 step has <= 0 headroom
        bool targetSingleSectorNote = false; // Target Height mode collapsed to one step (no rise possible)

        std::vector<StaircaseStepSpan> steps;

        int stepCount = 0;
        float effectiveStepHeight = 0.0f;
        float effectiveStepLength = 0.0f;
        float startingFloorHeight = 0.0f;
        float finalFloorHeight = 0.0f;
    };

    // Set by ApplyDrawnGeometry whenever it rejects an edit (cleared on
    // success); MapEditorUI.cpp surfaces it as a toast once per rejection.
    extern std::string lastGeometryError;

    // The window the editors draw in: the renderer's, shared with Play and
    // the runtime editor (RuntimeSession::GetRenderer()).
    extern SDL_Window* window;
    // Draws the map and UI editor canvases (DrawEditor2D) in that window.
    extern IRenderer* canvasRenderer;

    extern ImFont* scriptEditorFont;

    // Font Awesome 6 Solid, for the toolbar's icon buttons. nullptr if the
    // font file is missing; the toolbar falls back to short text then.
    extern ImFont* editorIconFont;

    // --

    extern Vector2 cameraPos;

    // Internal snap anchors - see the Dot struct above for why these
    // outlived Dot Mode. Nothing user-facing reads or writes them.
    extern std::vector<Dot> dots;
    extern ID nextDotID;
    extern std::unordered_map<ID, int> dotIDToIndex;

    // Sector creation chain
    extern std::vector<Vector2> sectorBeingCreated;
    extern PendingSectorParams pendingSectorParams;

    extern bool editingSector;
    extern ID selectedSectorID; // stable ID, NOT a vector index

    extern bool editingEntity;
    extern Entity selectedEntity;

    extern std::string currentMap;

    extern Mode currentMode;

    // What the 2D canvas fills sectors with. Its key cycles through these in
    // order. Sprite textures show in every mode but Off.
    enum class TextureViewMode {
        Off,
        Floor,         // the lowest floor's texture
        Ceiling,       // that floor's ceiling texture
        Brightness,    // the sector's light colour
        FloorHeight,   // heat map of the lowest floor's height
        CeilingHeight, // heat map of that floor's ceiling height
        RoomHeight,    // heat map of ceiling minus floor; too low for the player is red
        Count
    };

    [[nodiscard]] inline bool IsTextureViewShowingTextures(const TextureViewMode mode) {
        return mode == TextureViewMode::Floor || mode == TextureViewMode::Ceiling;
    }

    // The legend of a height view mode, in the canvas's bottom-left corner,
    // into the Map panel's draw list.
    void DrawViewModeLegend(ImDrawList* drawList);

    extern TextureViewMode textureViewMode;

    extern int currentFloor;

    extern bool quit;
    extern bool play;
    extern bool shutdown;

    // Entities Ctrl+C copied, primary first. Ctrl+V copies whichever of
    // them still exist, so it reflects edits made after copying.
    extern std::vector<ID> entityClipboard;

    //-- Sector to be created variables
    extern std::string wallTopTexture;
    extern std::string wallBottomTexture;
    extern std::string ceilTexture;
    extern std::string floorTexture;

    extern float floorHeight;
    extern float ceilHeight;

    extern Vector3 lightValue;

    extern Vector4 wallColor;
    extern Vector4 ceilColor;
    extern Vector4 floorColor;

    extern bool manualSectorMode;
    extern std::vector<Vector2> manualSectorDots;

    // =========================================================================
    //  Sector Mode — drawing tools (Rectangle / Polygon / Circle / Curve)
    // =========================================================================
    // currentDrawTool selects which of these is active; only one tool's
    // state is ever "in progress" at a time (SetActiveDrawTool/
    // CancelActiveDrawing keep the others reset). All of them ultimately
    // commit through the existing ApplyDrawnGeometry pipeline, the same
    // as the freehand chain above.
    extern DrawTool currentDrawTool;

    // Grid & vertex snapping toggles, read by ResolveSnapPoint.
    extern bool gridSnapEnabled;
    extern bool vertexSnapEnabled;

    // Rectangle tool: two opposite corners.
    extern bool rectangleHasFirstCorner;
    extern Vector2 rectangleFirstCorner;

    // Regular Polygon tool: centre + a radius/rotation handle point.
    constexpr int MAX_POLYGON_SIDES = 64; // upper bound for the [ / ] shortcuts and the UI slider
    extern bool polygonHasCenter;
    extern Vector2 polygonCenter;
    extern int polygonSideCount; // >= 3, <= MAX_POLYGON_SIDES

    // Circle / Ellipse tool: centre + a corner handle point (radiusX/radiusY
    // are derived from it, so a plain click-drag naturally makes an ellipse
    // and holding the constrain modifier makes a circle).
    extern bool circleHasCenter;
    extern Vector2 circleCenter;
    extern int circleSegments; // >= 3

    // Curve tool: start -> end -> control point (quadratic Bezier),
    // approximated with curveSubdivisions straight wall segments.
    extern CurveStage curveStage;
    extern Vector2 curveStart;
    extern Vector2 curveEnd;
    extern int curveSubdivisions; // >= 1

    // Staircase tool: two opposite corners (same click interaction as
    // Rectangle), plus the settings panel's persistent state. All of the
    // settings below deliberately survive SetActiveDrawTool/
    // CancelActiveDrawing switching away and back - only
    // staircaseHasFirstCorner/staircaseFirstCorner (the in-progress
    // rectangle) are tool-in-progress state that gets reset.
    extern bool staircaseHasFirstCorner;
    extern Vector2 staircaseFirstCorner;

    extern StaircaseCalculationMode staircaseCalcMode;
    extern StaircaseDirection staircaseDirection;
    extern bool staircaseRaiseCeiling;

    // Which end of the drawn rectangle is the bottom of the stairs -
    // false keeps the drag-direction default (see BuildStaircasePlan),
    // true flips it. Toggled by a single LALT/RALT press (edge-triggered
    // in HandleEditorInput, MapEditorInput.cpp - all key state reads live
    // there, never in the geometry/preview/UI code that just reads this
    // flag) or directly via the settings panel checkbox.
    extern bool staircaseReverseRise;

    extern float staircaseStepHeight;        // Step Height & Step Count modes
    extern float staircaseStepLength;        // Step Height & Target Height modes
    extern float staircaseTargetFloorHeight; // Target Height mode
    extern int staircaseStepCount;           // Step Count mode, >= 1

    // =========================================================================
    //  Geometry / Wall Edit Mode — selection state
    // =========================================================================
    // Invariants, maintained by SelectWall/ToggleWallSelection/
    // ExtendWallSelectionTo/ClearWallSelection (and by DeleteWall, which
    // drops deleted IDs out of them). Anything that selects a wall should
    // go through those rather than assigning here, so the three stay
    // consistent:
    //
    //   selectedWalls  - the whole selection, possibly empty.
    //   selectedWallID - the "primary" wall, the one the inspector shows.
    //                    Either INVALID_ID or a member of selectedWalls.
    //   editingWall    - whether the wall inspector is open. True exactly
    //                    when selectedWallID != INVALID_ID.
    extern bool editingWall;
    extern ID selectedWallID;

    // The canvas hover, recomputed every frame by HandleEditorInput(): at
    // most one of hoveredWallID, hoveredLinedefID, hoveredEntityID and
    // hoveredSectorID is set - the object of the current mode's kind under
    // the cursor. All INVALID_ID whenever ImGui has the mouse.
    // Read-only elsewhere, for the hover highlights.
    extern ID hoveredWallID;
    extern ID hoveredEntityID;
    extern ID hoveredSectorID;

    // The wall under the cursor while Snap to Wall waits for one, for its
    // highlight. INVALID_ID otherwise.
    extern ID wallSnapHoveredWallID;

    // The sector under the cursor while Make Teleporter waits for one, for
    // its highlight. INVALID_ID otherwise.
    extern ID teleporterPickHoveredSectorID;

    // The object under the cursor while an object field waits for a pick
    // (objectPick), for its highlight. INVALID_ID otherwise.
    extern ID objectPickHoveredID;

    // True from the mouse-down that starts a wall body/endpoint drag
    // until that drag is committed.
    extern bool draggingWallGeometry;

    // Linedef Mode: a checkbox inside Geometry Mode. While it is on only
    // linedefs can be drawn, picked and edited; walls can't be. Toggled
    // with the Geometry Mode key while already in Geometry Mode.
    extern bool linedefMode;

    // Same invariants as the wall selection above, maintained by
    // SelectLinedef/ToggleLinedefSelection/ExtendLinedefSelectionTo/
    // ClearLinedefSelection.
    extern std::vector<ID> selectedLinedefs;
    extern ID selectedLinedefID;
    extern bool editingLinedef;

    // Linedef under the cursor, for the hover highlight - see hoveredWallID.
    extern ID hoveredLinedefID;

    // True from the mouse-down that starts a linedef body/endpoint drag
    // until that drag is committed.
    extern bool draggingLinedefGeometry;

    // A linedef whose start has been placed and whose end hasn't yet.
    extern bool drawingLinedef;
    extern Vector2 linedefDrawStart;

    // Shared Asset Browser instance, rooted at the project's Assets folder.
    // Defined in MapEditorUI.cpp so both it and ImGuiDrawFunctions.cpp (via
    // this header) can reach the one shared browser and its pending
    // double-click-to-assign selection.
    extern AssetBrowser assetBrowser;
    extern bool assetBrowserInitialized;

    // =========================================================================
    //  UI Editor — shared state
    // =========================================================================
    // Added alongside the UIEditorUI.cpp / UIEditorDraw.cpp / UIEditorInput.cpp
    // implementation. Mirrors the existing conventions above: selection is a
    // bare stable ID (like selectedSectorID/selectedWallID, NOT
    // a cached Entity copy — resolve via LevelManager::CurrentLevel().GetEntity()
    // right before use), and view/overlay state is plain extern data owned by
    // EditorState.cpp.
    //
    // The UI canvas is drawn by UIEditorDraw() into the renderer's UI panel
    // target and shown in the UI panel, a dockable window like the Map panel.
    // Two sizes matter and they are not the same thing:
    //   uiPreviewSize - the game screen the UI is laid out for, in canvas
    //                   pixels. Picked in the panel; the panel's size never
    //                   changes the layout.
    //   uiPanelSize   - the panel, in pixels: what "screen" means for the UI
    //                   canvas. uiCanvasPan/uiCanvasZoom map one to the other.

    constexpr float MIN_UI_CANVAS_ZOOM = 0.02f;
    constexpr float MAX_UI_CANVAS_ZOOM = 8.00f;

    constexpr int MIN_UI_PREVIEW_SIZE = 64;
    constexpr int MAX_UI_PREVIEW_SIZE = 7680;
    extern Vector2 uiPreviewSize; // whole numbers
    // Clamped, and the view goes back to showing the whole screen.
    void SetUIPreviewSize(int width, int height);

    // The UI panel as last drawn, as mapPanelOrigin and the rest are for the
    // Map. uiPanelShown: its tab was in front, so its canvas needs drawing.
    extern Vector2 uiPanelOrigin;
    extern Vector2 uiPanelSize;
    extern bool uiPanelShown;
    extern bool uiMouseFree;
    extern ImGuiID uiPanelWindowID;

    // Over the whole editor window instead of docked.
    extern bool uiPanelMaximized;

    // The mouse on the UI canvas, in panel pixels: what UICanvasToScreen /
    // ScreenToUICanvas work in.
    [[nodiscard]] Vector2 UIMousePosition();

    constexpr float MIN_CAM_SPEED = 0.001f;
    constexpr float MAX_CAM_SPEED = 5.0f;
    constexpr float MIN_STEP_SIZE = 1.0f;
    constexpr float MAX_STEP_SIZE = 750.0f;

    constexpr float DEFAULT_RUNTIME_CAMERA_FOV = 90.0f;
    constexpr float MIN_RUNTIME_CAMERA_FOV = 30.0f;
    constexpr float MAX_RUNTIME_CAMERA_FOV = 120.0f;
    constexpr int DEFAULT_MIDDLE_SCROLL_GRACE_MS = 200;
    constexpr int MIN_MIDDLE_SCROLL_GRACE_MS = 0;
    constexpr int MAX_MIDDLE_SCROLL_GRACE_MS = 1000;

    constexpr float DEFAULT_TEXTURE_FIELD_SIZE = 64.0f;
    constexpr float MIN_TEXTURE_FIELD_SIZE = 32.0f;

    constexpr float DEFAULT_EVENT_LINK_THICKNESS = 2.0f;
    constexpr float MIN_EVENT_LINK_THICKNESS = 1.0f;
    constexpr float MAX_EVENT_LINK_THICKNESS = 10.0f;

    constexpr float DEFAULT_COLLIDER_OUTLINE_THICKNESS = 3.0f;
    constexpr float MIN_COLLIDER_OUTLINE_THICKNESS = 1.0f;
    constexpr float MAX_COLLIDER_OUTLINE_THICKNESS = 10.0f;

    constexpr float DEFAULT_LINEDEF_THICKNESS = 2.0f;
    constexpr float MIN_LINEDEF_THICKNESS = 1.0f;
    constexpr float MAX_LINEDEF_THICKNESS = 10.0f;

    constexpr int DEFAULT_LINEDEF_ENDPOINT_SIZE = 3;
    constexpr int MIN_LINEDEF_ENDPOINT_SIZE = 1;
    constexpr int MAX_LINEDEF_ENDPOINT_SIZE = 15;

    constexpr float DEFAULT_WALL_TICK_LENGTH = 8.0f;
    constexpr float MIN_WALL_TICK_LENGTH = 0.0f; // 0 hides the ticks
    constexpr float MAX_WALL_TICK_LENGTH = 30.0f;

    constexpr float DEFAULT_WALL_TICK_THICKNESS = 2.0f;
    constexpr float MIN_WALL_TICK_THICKNESS = 1.0f;
    constexpr float MAX_WALL_TICK_THICKNESS = 10.0f;
    constexpr float MAX_TEXTURE_FIELD_SIZE = 512.0f;

    // Selection within the UI Editor. Independent of selectedEntity/editingEntity
    // above, which belong to the Map Editor's MODE_ENTITY and are left untouched.
    extern ID selectedUIEntityID;
    extern ID hoveredUIEntityID; // recomputed each frame in HandleUIEditorInput(); read-only elsewhere, for hover highlighting.

    // Every selected UI entity, the primary (selectedUIEntityID, the one the
    // inspector and the gizmo are on) included. HandleUIEditorInput() keeps
    // the two in step: setting selectedUIEntityID from anywhere else makes it
    // the whole selection, and INVALID_ID clears it.
    extern std::vector<ID> selectedUIEntities;

    [[nodiscard]] bool IsUIEntitySelected(ID id);
    // Makes `id` the only selected UI entity (INVALID_ID clears the selection).
    void SelectUIEntity(ID id);
    // Adds `id` as the new primary, or removes it if it's already selected.
    void ToggleUIEntitySelection(ID id);

    // Snapping while moving and resizing on the UI canvas. Screen edges and
    // centre always, the grid and safe area while their overlays are shown,
    // other elements when uiSnapToElements is on.
    extern bool uiSnapEnabled;
    extern bool uiSnapToElements;

    // The canvas grid overlay's spacing and the safe area overlay's margin,
    // which snapping uses too.
    constexpr int DEFAULT_UI_GRID_STEP = 32;
    constexpr int MIN_UI_GRID_STEP = 2;
    constexpr int MAX_UI_GRID_STEP = 512;
    extern int uiGridStep; // a user setting
    constexpr float UI_SAFE_AREA_FRACTION = 0.05f;

    // ---- UI canvas gizmo (UIEditorInput.cpp, drawn by UIEditorDraw.cpp) ----
    enum UIGizmoPart {
        UI_GIZMO_NONE,
        UI_GIZMO_MOVE_X,
        UI_GIZMO_MOVE_Y,
        UI_GIZMO_MOVE_FREE,
        UI_GIZMO_ROTATE,
        // The 8 resize handles, in UI_RESIZE_HANDLE_DIRECTIONS order.
        UI_GIZMO_RESIZE_FIRST,
        UI_GIZMO_RESIZE_LAST = UI_GIZMO_RESIZE_FIRST + 7,
        UI_GIZMO_BODY
    };

    // Each resize handle's side of the element, -1/0/1 per local axis.
    inline constexpr int UI_RESIZE_HANDLE_DIRECTIONS[8][2] = {
        {-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}
    };

    // Screen-space layout of the primary selection's gizmo.
    struct UIGizmoLayout {
        Vector2 corners[4];        // TL, TR, BR, BL of the rotated rect
        Vector2 center;
        Vector2 xTip, yTip;        // move arrows, from `center`
        Vector2 rotateHandle;
        Vector2 rotateStem;        // middle of the top edge
        Vector2 resizeHandles[8];
        bool resizeShown[8];       // false on stretched axes and for edges too short to grab
        bool moveSquareOnTop;      // a small element's move square beats its resize handles
    };

    [[nodiscard]] bool GetUIGizmoLayout(UIGizmoLayout* layout);
    // The part being dragged, else the one under the mouse.
    [[nodiscard]] UIGizmoPart GetHighlightedUIGizmoPart();

    // A snap the current drag landed on, drawn as a guide across the canvas.
    struct UISnapGuide {
        bool vertical;     // a line of constant canvas x
        float canvasValue;
    };

    [[nodiscard]] const std::vector<UISnapGuide>& GetUISnapGuides();

    // The box selection being dragged, in screen space.
    [[nodiscard]] bool GetUIBoxSelection(Vector2* startScreen, Vector2* endScreen);

    // What the current drag shows next to the cursor ("X, Y", "W x H",
    // "45.0 deg"); empty when not dragging.
    [[nodiscard]] const std::string& GetUIDragReadout();

    // Selection actions of the UI editor (UIEditorInput.cpp). Each pushes one
    // undo step when it changed anything.
    enum UIAlignment {
        UI_ALIGN_LEFT,
        UI_ALIGN_CENTER_X,
        UI_ALIGN_RIGHT,
        UI_ALIGN_TOP,
        UI_ALIGN_CENTER_Y,
        UI_ALIGN_BOTTOM
    };

    // One element: against the screen. Several: against their combined bounds.
    void AlignSelectedUIEntities(UIAlignment alignment);
    // Spaces the selection's centres evenly between its two outermost ones
    // (needs 3 or more).
    void DistributeSelectedUIEntities(bool horizontally);
    // Centres the canvas on the selection and zooms to fit it; with nothing
    // selected, shows the whole screen (uiCanvasFit).
    void FrameUISelection();
    // Around the middle of the panel.
    void ZoomUICanvas(float factor);
    void DeleteSelectedUIEntities();
    void DuplicateSelectedUIEntities();

    // The UI clipboard: the selection with its children, for the edited UI or
    // another one (another layout, another level). It holds copies, so the
    // originals can go.
    void CopySelectedUIEntities();
    void CutSelectedUIEntities();
    [[nodiscard]] bool CanPasteUIEntities();
    // Where they were copied from, a little further with every paste into the
    // same UI, or centred on `canvasPoint`.
    void PasteUIEntities(std::optional<Vector2> canvasPoint = std::nullopt);
    // The level the clipboard was copied from is gone: what the copies point
    // at outside themselves means nothing in the next one.
    void ForgetUIClipboardOrigin();

    // Puts the selection under a new, empty UI entity as big as it is.
    void GroupSelectedUIEntities();
    // The children of each selected plain group (nothing but a UI Transform)
    // go to its parent, and the group goes.
    void UngroupSelectedUIEntities();
    [[nodiscard]] bool CanUngroupUIEntities();

    // The selection's images and texts, children included, draw above
    // (or below) everything else in the edited UI. Their order among
    // themselves stays.
    void MoveSelectedUIEntitiesInDrawOrder(bool toFront);

    // True once per right click on the canvas, with where it was (canvas
    // space) and whether it was on an element (which is now selected).
    [[nodiscard]] bool ConsumeUICanvasContextMenuRequest(Vector2* canvasPoint, bool* onElement);

    // Canvas pan/zoom. uiCanvasPan is the canvas-space point currently at
    // the centre of the panel (mirrors cameraPos's role exactly).
    extern Vector2 uiCanvasPan;
    extern float uiCanvasZoom;

    // On: the whole screen stays in view, centred, whatever the panel's size.
    // Zooming, panning or framing a selection turns it off.
    extern bool uiCanvasFit;

    // Canvas overlay toggles, set from the UI panel's View menu.
    extern bool showUIGrid;
    extern bool showUICenterLines;
    extern bool showUISafeArea;

    extern std::vector<ID> selectedEntities;
    extern std::vector<ID> selectedSectors;
    extern std::vector<ID> selectedWalls;

    // User settings colors (0-255)
    extern Vector3 normalEntityColor;
    extern Vector3 highlightedEntityColor;
    extern Vector3 spriteEntityColor;
    extern Vector3 disabledEntityColor;

    extern Vector3 normalWallColor;
    extern Vector3 portalWallColor;
    extern Vector3 highlightedWallColor;

    // The tick out of every wall's middle on the 2D map: colour for
    // one-sided and portal walls, length and width in pixels.
    extern Vector3 wallTickColor;
    extern Vector3 portalWallTickColor;
    extern float wallTickLength;
    extern float wallTickThickness;

    // Linedefs: the line in pixels, and the square at each end (size =
    // its width and height in pixels).
    extern Vector3 linedefColor;
    extern float linedefThickness;
    extern Vector3 linedefEndpointColor;
    extern int linedefEndpointSize;

    extern Vector3 hoveredSectorColor;
    extern Vector3 highlightedSectorColor;

    extern Vector3 snapIndicatorColor;

    // The event -> dispatch lines drawn for the selected object, in the map
    // editor and the runtime editor (see EventLinks). Thickness in pixels.
    extern Vector3 eventLinkColor;
    extern float eventLinkThickness;

    // Collider outlines on the 2D map, drawn over the entity squares.
    extern bool showColliderOutlines;
    extern Vector3 colliderOutlineColor;
    extern Vector3 triggerOutlineColor;
    extern Vector4 sceneCameraIconColor; // 0..1 RGBA, the Scene fly-camera icon on the map
    extern float colliderOutlineThickness;
    extern float entitySquareSize;

    extern Vector3 kValidLineColor;
    extern Vector3 kInvalidLineColor;
    extern Vector3 kAnchorColor;
    extern Vector4 kValidFillColor;
    extern Vector4 kInvalidFillColor;

    extern Vector3 normalHandleColor;
    extern Vector3 highlightedHandleColor;
    extern Vector3 handleOutlineColor;

    // Gizmo axis colours, shared by the Map Editor's 2D move gizmo and the
    // runtime editor's move/rotate gizmos. A plane handle uses the colour of
    // the axis it is perpendicular to, so the 2D free-drag square (the XZ
    // plane) is gizmoYColor.
    extern Vector3 gizmoXColor;
    extern Vector3 gizmoYColor;
    extern Vector3 gizmoZColor;

    // Sets the Map Editor's unsaved-changes flag, for edits made outside it
    // (the runtime editor). Defined in MapEditorUI.cpp.
    void MarkUnsavedChanges();

    extern Vector3 themeTextColor;
    extern Vector4 gridColor;

    extern Vector3 backgroundColor;
    inline constexpr Vector4 DEFAULT_GRID_COLOR = {1.0f, 1.0f, 1.0f, 0.5f};
    inline constexpr Vector3 DEFAULT_BACKGROUND_COLOR = {45, 45, 45};
    // The two above as drawn: while they are the defaults, a UI design may
    // bring its own.
    Vector4 CanvasGridColor();
    Vector3 CanvasBackgroundColor();

    extern float cameraSpeed;
    extern float cameraStepSize;

    // Field of view of the runtime editor's fly camera, in degrees.
    extern float runtimeCameraFov;

    // Backface culling in the runtime editor's view (its "..." menu): walls,
    // floors and ceilings seen from behind are neither drawn nor picked.
    // The game always culls them.
    extern bool runtimeBackfaceCulling;

    // How long after the middle button (camera look) is let go the runtime
    // editor still ignores the scroll wheel, in milliseconds. 0: only while held.
    extern int middleScrollGraceMs;

    // The Hold to Pan key (Space by default) is panning the 2D map this
    // frame, like a middle-drag. Set by Editor.cpp before the map's input.
    extern bool mapKeyPanning;

    // On: the runtime editor opens where its camera was last left. Off: it
    // opens at the 2D editor's mouse position instead.
    extern bool rememberCameraPosition;

    // Preview size of the inspector's wall and sector texture fields, in pixels.
    extern float textureFieldSize;

    extern bool hierarchyVisible;
    extern bool editorPanelVisible;
    extern bool worldSettingsVisible;
    extern bool assetBrowserVisible;
    extern bool uiPanelVisible;

    // The History, Tag Explorer and Comments windows, which serve the Map
    // and the 3D view (its toolbar buttons open them too).
    extern bool historyVisible;
    extern bool tagExplorerVisible;
    extern bool commentsVisible;

    // Which entity markers the runtime editor draws. Its toolbar button and
    // key cycle through these in order.
    enum class EntityMarkerMode {
        Always,      // through walls too
        VisibleOnly, // hidden behind level geometry
        Wireframe,
        Off,
        Count
    };

    extern EntityMarkerMode entityMarkerMode;

    // How the 2D editor draws its grid. Only changes the look, never snapping.
    enum class GridStyle {
        Dots,
        Lines,
        Count
    };

    extern GridStyle gridStyle;

    // Component foldouts the user collapsed in the entity / UI inspectors,
    // by Prefab::ComponentKey. Every other type starts open.
    extern std::set<std::string> collapsedComponentTypes;

    // Inspector and Editor panel sections whose open state differs from
    // their default, by the key given to ImGuiDrawFunctions::FoldoutSection.
    extern std::map<std::string, bool> foldoutStates;

    // How opaque a wall or entity hidden by a panel filter is drawn.
    extern int filteredAlpha;

    // Canvas-space (0,0 = top-left of the previewed game screen, which is
    // uiPreviewSize big, matching how UI_vs.glsl's uPosition/uScreenSize work
    // at runtime) <-> the UI panel's pixels, through the current uiCanvasPan/
    // uiCanvasZoom and uiPanelSize.
    // Defined in UIEditorUI.cpp.
    [[nodiscard]] Vector2 UICanvasToScreen(const Vector2& canvasPos);
    [[nodiscard]] Vector2 ScreenToUICanvas(const Vector2& screenPos);

    [[nodiscard]] bool SamePoint(const Vector2& a, const Vector2& b);
    [[nodiscard]] bool WithinRadius(const Vector2& a, const Vector2& b, float radius);
    // Half the width (x) and depth (y) of an entity's square on the 2D map:
    // entitySquareSize times its Transform's scale.x by scale.z (never under
    // MIN_ENTITY_SQUARE_WORLD). Sprites and colliders don't change it: the
    // collider outlines show those. Drawing and every kind of picking use this.
    [[nodiscard]] Vector2 EntityHalfSize(const Level& level, ID entityID);

    [[nodiscard]] Entity* EntityAt(const Vector2& mouseClick);
    [[nodiscard]] bool HasLineBetween(const Vector2& a, const Vector2& b);

    // Automatically strips a trailing duplicate-of-front vertex if one is
    // ever present (defensive; the new chain flow never adds one). Used by the preview renderer.
    std::vector<Vector2> GetSectorVerticesWithoutClosingDuplicate();
    bool IsSectorClosed(const std::vector<Vector2>& vertices);
    void AddSectorSelectionPoint(const Vector2& point);

    // Sector chain workflow
    void TrySectorChainClick(const Vector2& resolvedPoint);
    void FinishSectorSelection();
    void CancelSectorChain();

    // =========================================================================
    //  Sector Mode — drawing tool workflow
    // =========================================================================

    // Switches the active drawing tool, safely cancelling/discarding any
    // geometry the previously active tool (including the freehand chain
    // and manual-corner selection) had in progress.
    void SetActiveDrawTool(DrawTool tool);

    // Cancels whatever the currently active tool has in progress
    // (freehand chain, manual corner picks, rectangle's first corner,
    // polygon/circle centre, curve's start/end/control) without
    // changing the active tool or mode. Safe to call unconditionally -
    // a no-op if nothing is in progress. Also called automatically on
    // mode switches and level loads.
    void CancelActiveDrawing();

    // True if any drawing tool currently has an incomplete shape in
    // progress (freehand chain non-empty, manual mode active, or a
    // rectangle/polygon/circle/curve has a point placed). Used to keep
    // right-click's "cancel the in-progress shape" and "select/inspect
    // whatever is under the cursor" behaviours from both firing off the
    // same click.
    [[nodiscard]] bool IsDrawingInProgress();

    // Sector Mode's single left-click entry point: routes a raw (not
    // yet snapped) world-space click to whichever tool is active. Each
    // tool resolves its own snapping/constraining internally via the
    // Resolve*/Build* functions below, the same ones the live preview
    // uses, so a click always commits exactly what was last previewed.
    void HandleSectorDrawClick(const Vector2& rawMouseWorld);

    // Backspace: undoes the most recently placed *preview* point for
    // whichever tool/stage is active (one freehand chain point, or one
    // placement stage of rectangle/polygon/circle/curve). No-op if
    // nothing is in progress.
    void UndoLastDrawPoint();

    // Enter: commits the current live preview for whichever tool is
    // active, if it currently describes a valid shape. For the
    // freehand chain specifically this closes the chain early (like
    // clicking back on the start point) rather than adding a point.
    void ConfirmActiveDrawing();

    // True while the angle/proportion "constrain" modifier (Shift) is
    // held - shared by every tool that offers one. Meaning is
    // tool-specific: 45-degree steps for the freehand chain and curve
    // chord, a forced square for the rectangle, 15-degree rotation
    // steps for the regular polygon, and equal radii (a true circle)
    // for the circle/ellipse tool.
    [[nodiscard]] bool IsConstrainModifierHeld();

    // Snaps `target`'s direction from `reference` to the nearest
    // multiple of `stepRadians`, preserving distance.
    [[nodiscard]] Vector2 ConstrainToAngleStep(const Vector2& reference, const Vector2& target, float stepRadians);

    // Each of these resolves the exact point a click would use *right
    // now* for its tool/stage - grid/vertex snapped via
    // ResolveSnapPoint, then constrained on top if the modifier is
    // held. Live preview rendering (MapEditorDrawing.cpp) and the click
    // handlers (MapEditorGeometry.cpp) both call these so committed
    // geometry always matches what was last shown on screen.
    [[nodiscard]] bool SnapToPendingChainPoint(const Vector2& mouseWorld, Vector2* outPoint);
    [[nodiscard]] Vector2 ResolveFreehandPoint(const Vector2& mouseWorld);
    [[nodiscard]] Vector2 ResolveRectangleCorner(const Vector2& mouseWorld); // valid once rectangleHasFirstCorner
    [[nodiscard]] Vector2 ResolvePolygonHandle(const Vector2& mouseWorld);  // valid once polygonHasCenter
    [[nodiscard]] Vector2 ResolveCircleHandle(const Vector2& mouseWorld);   // valid once circleHasCenter
    [[nodiscard]] Vector2 ResolveCurveEnd(const Vector2& mouseWorld);       // valid during CURVE_STAGE_END
    [[nodiscard]] Vector2 ResolveStaircaseCorner(const Vector2& mouseWorld); // valid once staircaseHasFirstCorner

    // True for the two calculation modes that take a user-specified Step
    // Length (Step Height and Target Height) - Step Count mode derives its
    // step length from the rectangle instead. Shared between the panel
    // (which field to show), ResolveStaircaseCorner (whether Shift's
    // whole-step constraint applies) and BuildStaircasePlan.
    [[nodiscard]] bool StaircaseModeUsesStepLength(StaircaseCalculationMode mode);

    // Point generators for the three parametric tools. Never snapped
    // vertex-by-vertex (only the control points that define them are) -
    // snapping every generated point would turn a circle into a jagged
    // mess. Winding is consistently counter-clockwise (matching world
    // space, +Y up) for all three, regardless of which corner/handle
    // the user placed first.
    [[nodiscard]] std::vector<Vector2> BuildRegularPolygon(const Vector2& center, const Vector2& handle, int sideCount);
    [[nodiscard]] std::vector<Vector2> BuildEllipse(const Vector2& center, float radiusX, float radiusY, int segments);
    [[nodiscard]] std::vector<Vector2> BuildQuadraticCurve(const Vector2& start, const Vector2& control, const Vector2& end, int subdivisions);

    // Derives the full staircase layout (validated, divided into steps,
    // with per-step floor/ceiling heights) from two rectangle corners and
    // the current Staircase panel settings. Pure - touches no editor
    // state, so it's safe to call every frame for the live preview and
    // the settings-panel readout as well as at commit time. `plan.valid`
    // is false (with `plan.error` set to a localised message) whenever
    // the rectangle or the current settings can't produce geometry.
    [[nodiscard]] StaircasePlan BuildStaircasePlan(const Vector2& firstCorner, const Vector2& secondCorner);

    // Commits an already-`valid` StaircasePlan as one undoable operation:
    // one MapTopology::ApplyDrawnGeometry call per step (so adjacent steps
    // reuse/split each other's shared boundary wall the same way any two
    // adjacently-drawn sectors would), captured under a single
    // GeometrySnapshot/UNDO_GEOMETRY step rather than one per
    // step. If any step is rejected partway through, every step already
    // applied this call is rolled back and the level is left exactly as
    // it was before the call. Does not select the new sectors.
    // Returns false (and sets lastGeometryError) on rejection or
    // if `plan` isn't valid.
    bool CommitStaircasePlan(const StaircasePlan& plan);

    // Lightweight geometry validation shared between the drawing-tool
    // commit path and live-preview colouring. DedupeConsecutivePoints
    // strips consecutive (near-)duplicate points; ClosedLoopSelfIntersects
    // expects a de-duplicated, NOT re-closed ring (no repeated first
    // point) and checks for crossing edges "where practical" (proper
    // crossings only - touching/collinear edges are not flagged).
    [[nodiscard]] std::vector<Vector2> DedupeConsecutivePoints(const std::vector<Vector2>& points);
    [[nodiscard]] bool ClosedLoopSelfIntersects(const std::vector<Vector2>& uniqueRingPoints);

    // Display helpers for the Drawing Tools panel and the on-screen
    // status overlay.
    [[nodiscard]] std::string GetActiveDrawToolName();
    [[nodiscard]] std::string GetActiveDrawToolMeasurementText();

    // Inserts `drawnPoints` into the current level's wall graph and
    // rebuilds every sector touched by the edit (see MapTopology.hpp for
    // the underlying, editor-independent algorithm). `drawnPoints` is an
    // open polyline - repeat the first point at the end to close a loop
    // back on itself. Returns false and leaves the level untouched if
    // the edit is rejected (see lastGeometryError for why); on success,
    // pushes one UNDO_GEOMETRY undo step (the new sectors are not
    // selected).
    bool ApplyDrawnGeometry(const std::vector<Vector2>& drawnPoints, const PendingSectorParams& params);

    // Restores level walls/sectors/ID counters and the affected
    // selection from a GeometrySnapshot, then rebuilds runtime links.
    // Used by the UNDO_GEOMETRY case of the undo handler.
    void RestoreGeometrySnapshot(const GeometrySnapshot& snapshot);

    Vector2 ScreenToWorld(const Vector2& screenPos, const Vector2& cameraPos);
    Vector2 WorldToScreen(const Vector2& worldPos, const Vector2& cameraPos);
    Vector2 SnapToGrid(const Vector2& worldPos);

    // ---- Grid tools (MapEditorGeometry.cpp) -------------------------------
    // The grid is turned by the level's gridTransform.angle about its
    // origin. Grid space is the grid's own axes, in map units.
    [[nodiscard]] Vector2 WorldToGrid(const Vector2& worldPos);
    [[nodiscard]] Vector2 GridToWorld(const Vector2& gridPos);

    // Moves the grid's origin to the wall corner near the cursor, or to the
    // cursor itself when there is none. False when it was there already.
    bool SetGridOriginAtCursor(const Vector2& mouseWorld);

    // Turns the grid to run along the wall, with its origin on the wall's
    // start. False for a missing or zero-length wall.
    bool AlignGridToWall(ID wallID);

    void ResetGridTransform();

    // Snapping nearest of {dots, wall starts, wall ends} within
    // radius, else grid snap.
    Vector2 ResolveSnapPoint(const Vector2& mouseWorld);

    // ResolveSnapPoint, minus whatever is currently being dragged:
    // `ignoredPoints` drops those exact endpoints/dots from the point
    // candidates, `ignoredWallIDs` drops those walls from the "closest
    // point along a wall's interior" fallback. Without both, a dragged
    // endpoint snaps onto its own old position (or onto the wall it
    // belongs to) and can never actually move.
    [[nodiscard]] Vector2 ResolveSnapPointExcluding(const Vector2& mouseWorld,
                                                    const std::vector<Vector2>& ignoredPoints,
                                                    const std::vector<ID>& ignoredWallIDs);

    [[nodiscard]] bool IsPointInsidePolygon(const std::vector<Vector2>& polygon, const Vector2& point);

    // The grid spacing BuildGrid() draws: SnapGridSize() as a float.
    float GetActiveGridSize();

    // The whole map editor canvas - sectors, walls, linedefs, entities,
    // previews, gizmo, grid... - drawn by canvasRenderer from the frame
    // BuildMapEditorFrame() makes (MapEditorDrawing.cpp).
    void DrawMapCanvas();

    // =========================================================================
    //  Entity Mode move / scale gizmo
    // =========================================================================
    // Two arrows (X to the right, Z pointing toward +Z, which is screen-down)
    // and a square (the XZ plane) between them, drawn on the primary selected entity. An
    // arrow moves the whole selection along its axis only, the square moves
    // it freely; both snap to the grid unless Ctrl is held. Dragging the
    // entity body itself stays the unsnapped free drag.
    //
    // With the Scale tool (entityGizmoTool, shared with the Scene panel) the
    // same places hold box-tipped scale handles instead: X and Z scale that
    // axis of the Transform by how far the cursor is from the entity against
    // where it grabbed, the square scales all three axes together. Every
    // selected entity is scaled by the same factor, about its own origin.

    enum EntityGizmoPart {
        GIZMO_NONE,
        GIZMO_X,
        GIZMO_Z,
        GIZMO_FREE,
        GIZMO_SCALE_X,
        GIZMO_SCALE_Z,
        GIZMO_SCALE_UNIFORM
    };

    [[nodiscard]] inline bool IsScaleGizmoPart(const EntityGizmoPart part) {
        return part == GIZMO_SCALE_X || part == GIZMO_SCALE_Z || part == GIZMO_SCALE_UNIFORM;
    }

    // Move, Rotate or Scale: the Scene panel's toolbar and 1/2/3 keys pick
    // it, and the 2D map's entity gizmo follows (Rotate shows the move
    // gizmo there). Defined in EditorState.cpp.
    extern TransformGizmo::Tool entityGizmoTool;

    // Screen-space shape of the gizmo, in pixels. The parts start just
    // outside the entity's box so clicking the body still free-drags it.
    struct EntityGizmoLayout {
        Vector2 xStart, xTip;
        Vector2 zStart, zTip;
        SDL_FRect square;
    };

    // False when there is nothing to draw: not in Entity Mode, nothing
    // selected, or the primary has no transform. Defined in MapEditorInput.cpp.
    bool GetEntityGizmoLayout(EntityGizmoLayout* layout);

    // The part under `mouseScreen`, square first, then the closer arrow.
    EntityGizmoPart PickEntityGizmoPart(const Vector2& mouseScreen);

    // The part being dragged right now, GIZMO_NONE between drags.
    EntityGizmoPart GetActiveEntityGizmoPart();

    // A scale-handle hold: scales the selection for the cursor at `mouseWorld`.
    void UpdateCanvasScaleDrag(Level& level, const Vector2& mouseWorld);

    // The Scene panel's fly-camera icon on the map (MapEditorInput.cpp):
    // its screen centre and unit screen forward. False while the Scene view
    // isn't running. Shared by the drawing and the picking.
    bool GetSceneCameraIconLayout(Vector2* center, Vector2* forward);
    // The icon's body (camera glyph, not the arrow) is under `mouseScreen`.
    bool PickSceneCameraIcon(const Vector2& mouseScreen);
    // A left-drag of the icon is moving the fly-camera.
    bool IsDraggingSceneCamera();

    // Where the box selection being dragged started (world), if one is.
    // Defined in MapEditorInput.cpp, next to the box selection.
    bool GetSelectionBoxStart(Vector2* startWorld);

    // The map editor canvas as a frame for the renderer (MapEditorFrame.cpp).
    // Leaves out the parts drawn with ImGui (DrawViewModeLegend, DrawCommentIcons).
    void BuildMapEditorFrame(Editor2D::Frame& frame);

    void HandleEditorInput(bool mouseBlockedByImGui, bool keyboardBlockedByImgui);
    // Save and editor-switch shortcuts. Defined in MapEditorUI.cpp, next to
    // the toolbar buttons that do the same.
    void HandleEditorShortcuts(bool keyboardBlockedByImgui);

    void DrawEditorUI();

    // The UI editor canvas, drawn by canvasRenderer (UiEditorDraw.cpp).
    void UIEditorDraw();
    // The UI editor canvas as a frame for the renderer (UIEditorFrame.cpp).
    void BuildUIEditorFrame(Editor2D::Frame& frame);
    // The UI panel: its toolbar, canvas, context menu and asset drops.
    // `defaultDockID`: where it goes the first time it is ever shown.
    void DrawUIPanel(ImGuiID defaultDockID);
    // The edited UI's entities, as a section of the Hierarchy panel.
    // `matches` is the panel's search filter, `filtering` whether it has text.
    void DrawUIHierarchySection(const std::function<bool(const std::string&)>& matches, bool filtering);
    // The selected UI entity, drawn into the editor's one Inspector window.
    void DrawUISelectionInspector(const std::string& windowTitle);
    // Before another level replaces the open one: entity IDs start over.
    void ForgetLevelUISelection();

    // The main menu bar (Project, settings windows) and the exports it
    // starts; draw it before anything that sizes itself to the viewport's
    // work area.
    void DrawEditorMenuBar();

    // Stops a quit while a game export runs and asks what to do instead.
    // Returns true if the quit was held back.
    bool HoldQuitForGameExport();
    // Last resort at engine exit: stops any export still running and waits
    // for its thread.
    void StopGameExportForExit();

    // The UI panel's undo / redo (Ctrl+Z / Ctrl+Y there): the shared
    // history, ending any drag first.
    void UIEditorUndo();
    void UIEditorRedo();

    // Save / Save & Play as the toolbar does them, with the saved notification.
    void SaveLevel();
    void SaveAndPlay();
    // Save & Quit / Shutdown / Cancel when the window's close button is
    // pressed. Called every editor frame.
    void DrawCloseRequestModal();

    // The UI panel's keys that aren't the canvas's own: back to the Map,
    // Save & Play, maximize. Defined in UIEditorUI.cpp.
    void HandleUIEditorShortcuts(bool keyboardBlockedByImgui);
    // A texture dropped on the canvas goes to the wall, sector or sprite
    // under the cursor in the current mode (a sector's floor or ceiling by
    // the texture view mode, Off counting as floor). False if nothing took it.
    bool DropTextureOnCanvas(const std::string& texture, const Vector2& mouseWorld);

    // A .lua dropped on the map: the script is added to the sector under the
    // cursor (the innermost one), or to every selected sector when it's one
    // of them. One undo step. False if there's no sector there.
    bool DropScriptOnCanvas(const std::string& script, const Vector2& mouseWorld);

    // Adds `script` to each of the sectors (see AddScriptToSector) as one
    // undo step. Returns how many got it. The Scene view's drop uses it too.
    int AddScriptToSectors(Level& level, const std::vector<ID>& sectorIDs, const std::string& script);

    // Adds `script` (a reference in Assets) to the sector as a new script,
    // with its public fields read. The sector inspector's drop uses it as is
    // (its edit tracker records the undo step).
    void AddScriptToSector(Sector& sector, const std::string& script);
    // The Asset Browser's AssignHandler for the map editor: a texture goes to
    // every selected wall, sector or sprite in the current mode, like a drop
    // on a selected item. Other kinds are ignored. False if nothing took it.
    bool AssignAssetToCanvasSelection(AssetKind kind, const std::string& reference);
    void HandleUIEditorInput(bool mouseBlockedByImGui, bool keyboardBlockedByImgui);

    // ---- UI layouts in the UI editor (UIEditorUI.cpp) ---------------------
    // Which UI layout (UILayouts) the UI editor edits; 0 = the level's own UI.
    extern std::uint64_t uiEditedLayout;

    // The edited layout, or nullptr while the level's own UI is edited. A
    // layout that can't be loaded goes back to the level's UI.
    Level* UIEditedLayout();

    // Switches what the UI editor edits (0 = the level's UI), dropping the
    // UI selection. Leaves the editor state alone.
    void SetUIEditedLayout(std::uint64_t layoutID);

    // The Asset Browser's double click on a .uilayout: the UI editor, on it.
    void OpenUILayoutInEditor(std::uint64_t layoutID);

    // While one lives, LevelManager::CurrentLevel() is the edited layout (no
    // change for the level's own UI), so the UI editor's code - drawing,
    // input, the inspector, undo steps - works on it.
    class UIEditedLevelScope {
    public:
        UIEditedLevelScope();
        UIEditedLevelScope(const UIEditedLevelScope&) = delete;
        UIEditedLevelScope& operator=(const UIEditedLevelScope&) = delete;
    private:
        std::optional<LevelManager::ScopedCurrentLevel> scope;
    };

    // The level open in the editor, even inside a LevelManager::ScopedCurrentLevel.
    Level& EditorLevel();

    void ChangeMode();

    bool Save(const std::string& saveTo);

    // Copies the current level on this thread and writes it on a background
    // one. False when it couldn't start (empty name, a save already running).
    bool StartAutoSave(const std::string& saveTo);
    enum class AutoSaveStatus { Idle, Running, Saved, Failed };
    // Main thread, each frame. Saved / Failed once, when the save finishes.
    AutoSaveStatus PollAutoSave();

    float DistancePointToSegmentSq(const Vector2& point, const Vector2& a, const Vector2& b);
    int GetWallAtPoint(const Vector2& worldPoint);

    // Dot lifecycle. Internal only - nothing user-facing creates or
    // deletes dots any more (see the Dot struct above).
    void AddDot(const Vector2& position);
    void DeleteDot(ID dotID);

    // Sector deletion with full ID-safety cleanup. Normally the space goes
    // back to whatever surrounded the sector. With leaveVoid (Ctrl+Delete)
    // it stays a hole instead: the walls stay, facing a void (see
    // Wall::frontVoid), and the topology keeps it empty from then on.
    void DeleteSector(ID sectorID, bool leaveVoid = false);

    // Also drops `wallID` out of the Geometry Mode selection, and runs
    // the post-edit topology rebuild rather than a bare relink.
    void DeleteWall(ID wallID);

    void HandleEntityModeLeftClick(const Vector2& point);

    // =========================================================================
    //  Geometry / Wall Edit Mode
    // =========================================================================
    // Wall picking, selection and editing for MODE_GEOMETRY. Everything
    // here works on walls (and, through shared endpoints, on the wall
    // graph); sectors are never edited directly. RebuildGeometryAfterEdit()
    // hands the changed wall graph back to MapTopology and lets it
    // re-derive them, which is what keeps sector loops/holes/triangles
    // correct after a wall is moved, reshaped or deleted.

    // Both radii are in *pixels* and are converted using the current
    // editorZoom at pick time, so picking is exactly as easy zoomed all
    // the way in as it is zoomed out. The endpoint radius is the larger
    // of the two: when the cursor is near both a handle and the wall
    // body, the handle wins.
    constexpr float WALL_PICK_RADIUS_PIXELS = 10.0f;
    constexpr float WALL_ENDPOINT_PICK_RADIUS_PIXELS = 12.0f;

    // Wall under `mouseWorld` within the screen-space tolerance, or
    // INVALID_ID. Nearest wall wins when several are in range.
    [[nodiscard]] ID PickWallAt(const Vector2& mouseWorld);

    // Endpoint handle under `mouseWorld`, searching *only* the currently
    // selected walls - handles are drawn for those and nothing else, so
    // an unselected wall must never have an invisible grab zone.
    // `outIsStart` distinguishes wall.start from wall.end.
    [[nodiscard]] bool PickSelectedWallEndpointAt(const Vector2& mouseWorld, ID* outWallID, bool* outIsStart);

    // The supported ways to change the wall selection (see the invariants
    // next to selectedWalls above). SelectWall replaces the selection and
    // opens the inspector; ExtendWallSelectionTo mirrors the hierarchy's
    // Shift behaviour, taking every wall whose ID lies between the
    // primary and `wallID`.
    void SelectWall(ID wallID);
    void ToggleWallSelection(ID wallID);
    void ExtendWallSelectionTo(ID wallID);
    void ClearWallSelection();

    // The same four operations for the other two object types, defined in
    // MapEditorInput.cpp next to the wall ones. Before these existed only
    // walls had them, and the sector/entity hierarchy rows assigned
    // selectedSectorID / selectedEntity / selectedSectors / selectedEntities
    // by hand while the canvas never touched the plural lists at all - so
    // the same gesture produced different selection state depending on where
    // you clicked. Everything that selects a sector or an entity now goes
    // through these.
    //
    // Invariants match the wall block above:
    //   selectedSectors / selectedEntities - the whole selection.
    //   selectedSectorID / selectedEntity  - the primary: the object the
    //     inspector shows, and the one every multi-edit is diffed from.
    //     Either unset or a member of the corresponding list.
    //
    // Unlike SelectWall these deliberately do NOT open the inspector.
    // Whether editingSector/editingEntity gets set is the caller's call: the
    // hierarchy opens it on click, a canvas left-click does not. That rule
    // already existed for entities ("left click only selects/places/moves -
    // it must never open the inspector"); sectors now match it.
    void SelectSector(ID sectorID);
    void ToggleSectorSelection(ID sectorID);
    void ExtendSectorSelectionTo(ID sectorID);
    void ClearSectorSelection();

    void SelectEntity(ID entityID);
    void ToggleEntitySelection(ID entityID);
    void ExtendEntitySelectionTo(ID entityID);
    void ClearEntitySelection();

    // Moves every wall endpoint - and every sector boundary vertex -
    // sitting exactly on `from` to `to`. Moving the walls alone is not
    // enough: a sector's `vertices`/`innerLoops` are its own copy of that
    // boundary, so leaving them behind would strand the floor where the
    // wall used to be. Exact coordinate comparison is deliberate and
    // matches the rest of the editor (see IsPointOnExistingGeometry):
    // walls and the sectors built from them store the identical value,
    // they are never two independently computed floats.
    //
    // Sectors touched this way keep their ID, floors, textures, light,
    // colours and entity list - only the moved points and the triangles
    // derived from them change.
    void MoveSharedEndpoint(const Vector2& from, const Vector2& to);

    // One frame of an in-progress drag. `originalWalls`/`originalSectors`
    // are the lists captured when the drag started, and `movingPoints` the
    // endpoint positions (from that same capture) that follow the cursor.
    // Everything is rewritten from the capture each frame rather than
    // nudged by a per-frame delta, so a long drag can't accumulate float
    // drift and a shared corner can't half-follow the cursor.
    //
    // Sectors are edited in place, for the same reason MoveSharedEndpoint
    // does: re-deriving them from the moved walls would hand back
    // brand-new Sector objects and lose everything that isn't geometry.
    void ApplyGeometryDragOffset(const std::vector<Wall>& originalWalls,
                                 const std::vector<Sector>& originalSectors,
                                 const std::vector<Vector2>& movingPoints,
                                 const Vector2& delta);

    // The same, with any change of position: `offset` gives where each
    // moving point (as captured) goes. Rotation uses it.
    void ApplyGeometryPointMap(const std::vector<Wall>& originalWalls,
                               const std::vector<Sector>& originalSectors,
                               const std::vector<Vector2>& movingPoints,
                               const std::function<Vector2(const Vector2&)>& offset);

    // The two post-edit rebuilds. Which one an edit needs depends on
    // whether it changed the *shape* of the level or its *topology*:
    //
    //  - RebuildGeometryAfterMove: for edits that only moved existing
    //    points. The sector layer is still correct, so it is kept exactly
    //    as it is (IDs, floors, textures, light, entities all intact) -
    //    this only re-triangulates and relinks. Use it for wall and
    //    endpoint drags and for coordinate edits in the inspector.
    //
    //  - RebuildGeometryAfterEdit: for edits that changed which faces
    //    exist - a deleted wall can open a sector's boundary, and no
    //    amount of moving points fixes that. Hands the wall graph back to
    //    MapTopology to re-derive the sector layer, falling back to a
    //    plain relink if it can't reconcile the level (the same contract
    //    DeleteSector relies on). This one CAN lose per-sector properties,
    //    because the sectors it produces are newly built.
    //
    // Both are once-per-completed-edit calls, never per frame of a drag.
    void RebuildGeometryAfterMove();
    void RebuildGeometryAfterEdit();

    // End of a Geometry Mode drag. Usually just RebuildGeometryAfterMove,
    // but a drag that dropped geometry onto other walls - a point onto
    // another wall's corner or side, a wall across or along another one -
    // changed the topology, so the walls are planarized and the sectors
    // re-derived (RebuildGeometryAfterEdit) to give every wall the right
    // front/back sector. `movedPoints` are where the dragged points ended
    // up; `draggedWallIDs` every wall that had one of them as an endpoint.
    void RebuildGeometryAfterWallDrag(const std::vector<Vector2>& movedPoints,
                                      const std::vector<ID>& draggedWallIDs);

    // Undo support for geometry edits: capture before touching anything,
    // push only once the edit has actually changed something. `labelKey`
    // (en.json) and `count` name the step in the History window.
    [[nodiscard]] GeometrySnapshot CaptureGeometryUndoSnapshot();
    void PushGeometryUndoSnapshot(GeometrySnapshot snapshot, const char* labelKey, int count = 0);

    // The sector inspector's Make Door, as one undo step: a new event tag
    // "Door <sector name>" (numbered when taken), a Receive Ray event
    // (Interact rays from entities tagged Player) on every wall of the
    // sector with another sector behind it, and a Door dispatch on the
    // sector for `floorIndex`, all linked by that tag. One-sided walls (the
    // track) get their Top texture anchored to the World. `textures` (null: none) retextures the door: its
    // two-sided walls, one-sided walls (the track), and that floor's ceiling
    // and floor; an empty one leaves that part alone. Returns the tag's
    // name, empty when the sector is gone.
    std::string MakeDoor(Level& level, ID sectorID, int floorIndex, float lip, float wait,
                         const ImGuiDrawFunctions::MakeDoorTextures* textures = nullptr);

    // Sector presets (SectorPreset.hpp), each as one undo step. Applies the
    // preset to the sectors (`floor`: SectorPreset::kWholeSector, or that
    // floor of each, skipping sectors without it), replacing the parts it
    // holds and linking them. Returns how many took it (0 when the preset
    // can't be loaded).
    int ApplySectorPreset(Level& level, const std::vector<ID>& sectorIDs, const std::string& reference, int floor);

    // The sectors a preset dropped on `sectorID` goes to: the whole sector
    // selection when it holds that sector, otherwise just that one.
    std::vector<ID> SectorPresetDropTargets(ID sectorID);

    // Where a dropped preset goes: floor `floor` (the one under the cursor,
    // the bottom one on the 2D map) when it only holds what a floor can
    // take, else the whole sector.
    int SectorPresetDropFloor(const std::string& reference, int floor);

    // A preset action the sector inspector asked for (MakeDoorRequest's
    // preset fields) on `sectorID`. Apply goes to the whole selection.
    void RunSectorPresetAction(Level& level, ID sectorID, const ImGuiDrawFunctions::MakeDoorRequest& request);

    // The sector inspector's Make Teleporter, as one undo step: a new event
    // tag "Teleporter <sector name>" (numbered when taken), an Entity
    // Grounded event (entities tagged Player) on the sector and a Teleport
    // Entities Inside dispatch (Player, on `floorIndex`) to the centre of
    // `destinationID`'s first floor, linked by that tag. Returns the tag's
    // name, empty when either sector is gone or they're the same.
    std::string MakeTeleporter(Level& level, ID sectorID, int floorIndex, ID destinationID);

    // The sector inspector's Make Lift popup, kept between uses.
    struct MakeLiftSettings {
        enum Motion : uint8_t {
            DOWN_WAIT_UP = 0,   // Lift dispatch
            UP_WAIT_DOWN = 1,   // Lift dispatch
            BACK_AND_FORTH = 2, // Lift dispatch (Perpetual): started, never stopped by a trigger
            DOWN_STAY = 3,      // Move To Height, lowest neighbour floor + lip (or fixed)
            UP_STAY = 4         // Move To Height, highest neighbour floor + lip (or fixed)
        };

        Motion motion = DOWN_WAIT_UP;

        // What sets it off; all on the lift itself, Player only.
        bool useWalls = true; // Receive Ray (Interact) on each of its walls
        bool stepOn = true;   // Entity Enter on the sector
        bool onStart = false; // On Start on the sector

        PayloadDispatchSectorLift::LowMode lowMode = PayloadDispatchSectorLift::LOWEST_NEIGHBOR_FLOOR;
        float lowLip = 0.0f;
        float lowHeight = 0.0f;
        PayloadDispatchSectorLift::HighMode highMode = PayloadDispatchSectorLift::HIGHEST_NEIGHBOR_FLOOR;
        float highLip = 0.0f;
        float highHeight = 0.0f;

        float speed = 40.0f;
        float wait = 3.0f;
        PayloadDispatchSectorDoor::Retrigger retrigger = PayloadDispatchSectorDoor::RESTART;

        bool onceOnly = false; // each trigger event fires once (Max Triggers 1)

        bool locked = false; // lifts that come back only
        TagId requiredTag = 0;

        [[nodiscard]] bool UsesLiftDispatch() const { return motion <= BACK_AND_FORTH; }
        [[nodiscard]] bool GoesDown() const { return motion == DOWN_WAIT_UP || motion == BACK_AND_FORTH || motion == DOWN_STAY; }
        [[nodiscard]] bool GoesUp() const { return motion == UP_WAIT_DOWN || motion == BACK_AND_FORTH || motion == UP_STAY; }
    };
    extern MakeLiftSettings makeLiftSettings;

    // The sector inspector's Make Lift, as one undo step: a new event tag
    // "Lift <sector name>" (numbered when taken), the triggers `settings`
    // picks (on the sector and its walls, entities tagged Player) and a Lift
    // or Move To Height dispatch on the sector for `floorIndex`, all linked
    // by that tag. Returns the tag's name, empty when the sector is gone.
    std::string MakeLift(Level& level, ID sectorID, int floorIndex, const MakeLiftSettings& settings);

    // Make Teleporter waits for a click on the destination sector in the 2D
    // map (any mode). Empty when it isn't waiting.
    struct TeleporterPick {
        ID sectorID = INVALID_ID;
        int floorIndex = 0;
    };
    extern std::optional<TeleporterPick> teleporterPick;

    // Starts waiting, with a hint on screen.
    void BeginTeleporterPick(ID sectorID, int floorIndex);

    // Run before HandleEditorInput. True while it uses the mouse this frame
    // (the click that picks, until it's released): the canvas then treats
    // the mouse as taken. Escape cancels.
    bool HandleTeleporterPick(bool mouseBlockedByImGui, bool keyboardBlockedByImgui);

    // Links `wallID`'s gateway to `targetID` (INVALID_ID removes it) as one
    // undo step. Two-way makes the target link back; a link back the old
    // target had goes when the link changes or two-way is turned off. True
    // when something changed.
    bool SetGatewayLink(Level& level, ID wallID, ID targetID, bool twoWay);

    // ---- Pick for object fields --------------------------------------
    // Every inspector field that names a level object (an entity, wall,
    // sector or linedef: event targets, script variables, component
    // fields, a gateway's target, a parent sector) has a Pick button. It
    // waits for a click on such an object in the 2D map (any mode) or a
    // right-click on it in the Scene view; Escape, the button again, or
    // the field going away cancels. The picked ID goes back to the field
    // the next time it is drawn (TakeObjectPickResult), so it is applied
    // like a dropdown pick and lands in the inspector's undo step.
    enum class ObjectPickKind { ENTITY, WALL, SECTOR, LINEDEF };

    struct ObjectPick {
        ObjectPickKind kind = ObjectPickKind::ENTITY;
        unsigned int field = 0; // the field's ImGuiID
        // Whether an object may go in the field (not the field's own
        // object, no sector cycle, ...). Empty takes anything.
        std::function<bool(ID)> accept;
        const char* rejectKey = nullptr; // warning when accept says no
        int lastSeenFrame = 0;           // the field was last drawn then
    };
    extern std::optional<ObjectPick> objectPick;

    void BeginObjectPick(ObjectPickKind kind, unsigned int field, std::function<bool(ID)> accept = {},
                         const char* rejectKey = nullptr);

    // Ends a waiting pick with "cancelled" on screen. Nothing when none is.
    void CancelObjectPick();

    // A click on `id` (INVALID_ID: nothing of the kind there) while a pick
    // waits, from the 2D map or the Scene view. True when the pick ended;
    // false with a warning on screen, still waiting.
    bool TryFinishObjectPick(ID id);

    // Whether `field` is the one waiting. Called by the field every frame
    // it is drawn, which keeps the pick alive.
    [[nodiscard]] bool IsObjectPickWaitingFor(unsigned int field);

    // The object picked for `field`, once.
    [[nodiscard]] std::optional<ID> TakeObjectPickResult(unsigned int field);

    // As HandleTeleporterPick.
    bool HandleObjectPick(bool mouseBlockedByImGui, bool keyboardBlockedByImgui);

    // Deletes every wall in the current selection as one undoable
    // operation, with a single topology rebuild at the end.
    void DeleteSelectedWalls();

    // ---- Geometry Mode panel actions (MapEditorGeometry.cpp) ------------
    // Each one is a single undoable operation (a geometry snapshot, pushed
    // only when something changed). Splitting and merging edit the sector
    // outlines in place, like a drag, so sector properties all survive.

    // Splits the wall at `point` (projected onto it). The new half gets a
    // texture offset that keeps the texture continuous. False when the
    // point is too close to either end.
    bool SplitWallAt(ID wallID, const Vector2& point);

    // Splits every selected wall at its midpoint; returns how many split.
    int SplitSelectedWallsAtMidpoint();

    // Joins selected walls that meet end to end in a straight line, have
    // the same sectors on each side and share their corner with no other
    // wall. The first wall of each pair keeps its properties. Returns how
    // many joins were made.
    int MergeSelectedWalls();

    // Geometry Mode's wall clipboard. Copying takes the selected walls with
    // everything on them, plus the properties of every sector whose whole
    // outline is selected (its holes' walls don't count). Returns how many
    // walls were copied.
    int CopySelectedWalls();
    [[nodiscard]] bool WallClipboardEmpty();

    // Pastes the copied walls with the top-left corner of their bounding box
    // at `topLeft`, as one undo step, and selects them. Each copied sector's
    // copy takes its properties. References between copied walls and sectors
    // (events, gateways, parents, script fields) point at the copies; other
    // references are kept, or cleared when pasting into another level.
    // Returns how many walls the paste left (0: nothing pasted).
    int PasteWallClipboard(const Vector2& topLeft);

    // Geometry Mode's Rotate field. The selected walls' corners turn about
    // the centre of their bounding box, `degrees` in total for this
    // selection (the field's value; 0 again once the selection changes or
    // the walls are changed some other way). Corners shared with unselected
    // walls take those along, like a drag, and entities in rooms that turn
    // whole go with them. Live: SetGeometryRotation every change, then
    // EndGeometryRotation once (one undo step, joining onto walls it now
    // touches like the end of a drag).
    [[nodiscard]] float GeometryRotationAngle();
    void SetGeometryRotation(float degrees);
    void EndGeometryRotation();
    // Turns the selection by `degrees` more, as one step (the ±90 buttons).
    void RotateSelectedWallsBy(float degrees);

    // The entities a drag of these points carries (MapEditorInput.cpp).
    struct EntityTransformUndo;
    [[nodiscard]] EntityTransformUndo FindDragCarriedEntities(const Level& level, const std::vector<Vector2>& movingPoints);

    // Toast for a panel action: `doneKey` (with the count) when it did
    // something, `nothingKey` when it didn't.
    void NotifyActionResult(int count, const char* doneKey, const char* nothingKey);

    struct WallBatchValues {
        bool applyTopTexture = false;
        bool applyBottomTexture = false;
        bool applyColor = false;

        std::string topTexture;
        std::string bottomTexture;
        Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f};
    };

    // Writes the ticked values to every selected wall; returns how many.
    int ApplyToSelectedWalls(const WallBatchValues& values);

    // Starting at the primary selected wall, walks through the connected
    // selected walls and sets each one's horizontal offset (and its Flip X,
    // when the wall runs the other way) so the texture continues across
    // the corners. Vertical offsets are copied from the primary. Top and
    // bottom are aligned separately. Returns how many walls were changed.
    int AlignSelectedWallTextures();

    // The same along one axis: X continues the texture across the corners,
    // Y copies the primary's vertical offset.
    int AlignSelectedWallTexturesX();
    int AlignSelectedWallTexturesY();

    // `startWallID` and every wall reached from it through shared corners
    // whose `slot` texture is the same as its - a spread that stops where
    // the texture changes. Empty when the start has no texture there.
    [[nodiscard]] std::vector<ID> ConnectedWallsWithTexture(const Level& level, ID startWallID, WallSurfaceSlot slot);

    // Aligns `slot`'s texture along ConnectedWallsWithTexture from the
    // start wall, no selection needed. One undo step; returns how many walls
    // took part.
    int AutoAlignWallTextures(ID startWallID, WallSurfaceSlot slot, bool alignX, bool alignY);

    // Zeroes the top and bottom texture offsets of the selected walls.
    int ResetSelectedWallOffsets();

    // Sets each selected wall's vertical texture scale so the texture fits
    // the tallest visible piece of that slot exactly once, and its vertical
    // offset to 0. Returns how many walls were changed.
    int FitSelectedWallTexturesToHeight();

    // ---- Linedef Mode (MapEditorGeometry.cpp) ---------------------------
    // The linedef versions of the wall picking, selection and editing
    // above. Linedefs never touch the wall graph or the sectors, so there
    // is no shared-endpoint move and no topology rebuild: every edit just
    // changes the linedef and pushes a geometry undo step.

    // Turns Linedef Mode on or off. Cancels a half-drawn linedef and drops
    // the selection of whichever kind stops being editable.
    void SetLinedefMode(bool enabled);

    // Same tolerances as the wall versions. The endpoint search only looks
    // at selected linedefs, whose handles are the only ones drawn.
    [[nodiscard]] ID PickLinedefAt(const Vector2& mouseWorld);
    [[nodiscard]] bool PickSelectedLinedefEndpointAt(const Vector2& mouseWorld, ID* outLinedefID, bool* outIsStart);

    // The end of an unselected linedef under `mouseWorld`, where a click
    // starts a new linedef. Only on lines long enough on screen to keep a
    // middle to click (to select or drag them) between the two end zones.
    [[nodiscard]] bool PickUnselectedLinedefEndpointAt(const Vector2& mouseWorld, Vector2* outPoint);

    // Like the wall ones, SelectLinedef opens the inspector.
    void SelectLinedef(ID linedefID);
    void ToggleLinedefSelection(ID linedefID);
    void ExtendLinedefSelectionTo(ID linedefID);
    void ClearLinedefSelection();

    // ResolveSnapPoint, with the endpoints of every linedef (minus
    // `ignoredLinedefIDs`) as extra point candidates.
    [[nodiscard]] Vector2 ResolveLinedefSnapPoint(const Vector2& mouseWorld, const std::vector<ID>& ignoredLinedefIDs);

    // Adds a linedef from `start` to `end` as one undo step and selects it.
    // False (nothing added) when the two points are the same.
    bool AddLinedef(const Vector2& start, const Vector2& end);

    // Deletes every selected linedef as one undo step.
    void DeleteSelectedLinedefs();

    // The Delete key: every selected entity, sector, wall and linedef, each
    // kind as its own undo step. Used by the 2D and runtime editors.
    // leaveVoid: selected sectors leave a hole (DeleteSector's leaveVoid);
    // everything else is deleted the same either way.
    void DeleteSelection(Level& level, bool leaveVoid = false);

    // Splits the linedef at `point` (projected onto it). The new half is a
    // copy of the old one with a new ID. False when the point is too close
    // to either end.
    bool SplitLinedefAt(ID linedefID, const Vector2& point);

    // Splits every selected linedef at its midpoint; returns how many split.
    int SplitSelectedLinedefsAtMidpoint();

    // Swaps the start and end of every selected linedef, which turns its
    // front (the side with the tick) around. One undo step; returns how many.
    int FlipSelectedLinedefs();

    // ---- Canvas filters (MapEditorGeometry.cpp) -------------------------
    // Filtered-out walls and entities are drawn dimmed and can't be picked.
    // They only apply in their own mode and reset when the editor restarts.
    extern bool showSolidWalls;
    extern bool showPortalWalls;
    [[nodiscard]] bool WallPassesFilter(const Wall& wall);

    // Component types (CMP_*) and tags whose entities are filtered out.
    extern std::vector<int> hiddenEntityComponentTypes;
    extern std::vector<uint16_t> hiddenEntityTags;
    [[nodiscard]] bool EntityPassesFilter(const Entity& entity);

    // ---- Entity Mode placement (MapEditorGeometry.cpp) ------------------
    // What E places: empty for a new empty entity, otherwise a prefab's
    // asset reference ("Prefabs/Goblin.prefab").
    extern std::string entityPaletteSelection;
    extern bool placeOnFloor;

    // Geometry Mode: dragging walls that move a whole sector also moves the
    // entities standing in it.
    extern bool dragCarriesEntities;

    // Paint selection: while its key is held, or with the toolbar's brush
    // on, dragging adds what the brush passes over to the selection (Ctrl,
    // or the right button with the brush, takes it away instead). What it
    // selects follows the mode: walls or linedefs, sectors, entities.
    extern bool paintSelectTool;
    extern float paintSelectRadius; // screen pixels
    constexpr float MIN_PAINT_SELECT_RADIUS = 1.0f;
    constexpr float MAX_PAINT_SELECT_RADIUS = 128.0f;

    // The brush is in use this frame: its key held or the tool on, with the
    // cursor on the canvas.
    [[nodiscard]] bool IsPaintSelectActive(bool mouseBlockedByImGui);

    // The comment icons on the canvas, with their text on hover, into the
    // Map panel's draw list (MapEditorDrawing.cpp).
    void DrawCommentIcons(ImDrawList* drawList);
    extern bool placeRandomYaw;
    extern std::string placeDefaultTag;

    // ---- Key bindings (EditorState.cpp) ---------------------------------
    // Every single-key shortcut and held modifier of both editors. Each
    // has two sets of three keys (KEYBIND_SLOTS: set A is slots 0-2, set B
    // slots 3-5), either of which triggers it: hold the first two, press
    // the last. SDL_SCANCODE_UNKNOWN is an empty slot; empty held keys are
    // left out, so a plain key is None, None, key. Two-key shortcuts
    // (Ctrl+Z, Shift+C, ...) are EditorCombo below. Only Escape (cancel)
    // stays fixed.
    //
    // Adding one: an enum value here and a row in KEY_BIND_INFO - the User
    // Settings window, save and load all loop over the table.
    enum EditorKeyBind {
        // Camera
        KEYBIND_PAN_UP,
        KEYBIND_PAN_DOWN,
        KEYBIND_PAN_LEFT,
        KEYBIND_PAN_RIGHT,
        KEYBIND_STEP_UP,
        KEYBIND_STEP_DOWN,
        KEYBIND_STEP_LEFT,
        KEYBIND_STEP_RIGHT,
        KEYBIND_ZOOM_IN,
        KEYBIND_ZOOM_OUT,
        KEYBIND_FOCUS_SELECTION,
        KEYBIND_FRAME_MAP,
        KEYBIND_PAN_HOLD,

        // Modes
        KEYBIND_CYCLE_MODE,
        KEYBIND_GEOMETRY_MODE,
        KEYBIND_ENTITY_MODE,
        KEYBIND_SECTOR_MODE,
        KEYBIND_TOGGLE_UI_EDITOR,
        KEYBIND_SHOW_EDITOR_PANEL, // brings the Editor panel's tab to the front; works over any panel
        KEYBIND_SHOW_INSPECTOR,    // the same for the Inspector panel
        KEYBIND_TOGGLE_TEXTURE_VIEW,
        KEYBIND_SAVE_AND_PLAY,

        // Editing
        KEYBIND_PLACE_ENTITY,
        KEYBIND_DELETE,
        KEYBIND_FLIP_LINEDEF,
        KEYBIND_POINT_AT_CURSOR,
        KEYBIND_RAISE_FLOOR_TO_NEIGHBOUR,
        KEYBIND_LOWER_FLOOR_TO_NEIGHBOUR,
        KEYBIND_RAISE_CEILING_TO_NEIGHBOUR,
        KEYBIND_LOWER_CEILING_TO_NEIGHBOUR,
        KEYBIND_MATCH_BRIGHTNESS,

        // Drawing (Sector Mode)
        KEYBIND_FINISH_SHAPE,
        KEYBIND_UNDO_POINT,
        KEYBIND_FEWER_SIDES,
        KEYBIND_MORE_SIDES,
        KEYBIND_FLIP_STAIRCASE,
        KEYBIND_TOOL_FREEHAND,
        KEYBIND_TOOL_RECTANGLE,
        KEYBIND_TOOL_POLYGON,
        KEYBIND_TOOL_CIRCLE,
        KEYBIND_TOOL_CURVE,
        KEYBIND_TOOL_STAIRCASE,

        // Held modifiers
        KEYBIND_DISABLE_SNAP,
        KEYBIND_MULTI_SELECT,
        KEYBIND_RANGE_SELECT,
        KEYBIND_CONSTRAIN_ANGLE,
        KEYBIND_SPLIT_WALL,
        KEYBIND_PAINT_SELECT,     // held while dragging
        KEYBIND_PICK_MENU,        // held with right click: list what's under the cursor

        // Held with a selection group shortcut: store the selection in it
        // (both editors).
        KEYBIND_ASSIGN_GROUP_MODIFIER,

        // Grid
        KEYBIND_TOGGLE_GRID_SNAP,
        KEYBIND_GRID_SMALLER,
        KEYBIND_GRID_LARGER,
        KEYBIND_GRID_ORIGIN_HERE,
        KEYBIND_ALIGN_GRID_TO_WALL,
        KEYBIND_RESET_GRID,

        // Runtime editor: camera
        KEYBIND_RT_FLY_FORWARD,
        KEYBIND_RT_FLY_BACK,
        KEYBIND_RT_FLY_LEFT,
        KEYBIND_RT_FLY_RIGHT,
        KEYBIND_RT_FLY_UP,
        KEYBIND_RT_FLY_DOWN,
        KEYBIND_RT_SPEED_UP,
        KEYBIND_RT_SPEED_DOWN,
        KEYBIND_RT_RESET_SPEED,
        KEYBIND_RT_GRAVITY_MODE,

        // Runtime editor: editing
        KEYBIND_RT_MOVE_TOOL,
        KEYBIND_RT_ROTATE_TOOL,
        KEYBIND_RT_SCALE_TOOL,
        KEYBIND_RT_DISABLE_SNAP,
        KEYBIND_RT_ADD_TO_SELECTION,
        KEYBIND_RT_TEXTURE_X_ONLY,
        KEYBIND_RT_TEXTURE_Y_ONLY,
        KEYBIND_RT_NUDGE_TEXTURE_UP,    // texture offset y + 1
        KEYBIND_RT_NUDGE_TEXTURE_DOWN,
        KEYBIND_RT_NUDGE_TEXTURE_LEFT,  // texture offset x - 1
        KEYBIND_RT_NUDGE_TEXTURE_RIGHT,
        KEYBIND_RT_BIG_TEXTURE_NUDGE,   // held with a nudge key
        KEYBIND_RT_TEXEL_DRAG,          // held while dragging a texture
        KEYBIND_RT_PREVIOUS_TEXTURE,
        KEYBIND_RT_NEXT_TEXTURE,
        KEYBIND_RT_FULLBRIGHT,
        KEYBIND_RT_FOCUS_SELECTION,
        KEYBIND_RT_TOGGLE_ENTITY_MARKERS,
        KEYBIND_RT_PLACE_ENTITY,
        KEYBIND_RT_POINT_AT_CURSOR,
        KEYBIND_RT_RAISE_TO_NEIGHBOUR,
        KEYBIND_RT_LOWER_TO_NEIGHBOUR,
        KEYBIND_RT_MATCH_BRIGHTNESS,
        KEYBIND_RT_SLOPE_BETWEEN_NEIGHBOURS,
        KEYBIND_RT_SELECT_BY_TEXTURE, // held with right click
        KEYBIND_RT_SELECT_CONNECTED,  // held with right click: connected, same texture
        KEYBIND_RT_CONNECTED_BY_HEIGHT, // held with the one above: same height instead
        KEYBIND_RT_FINE_SCROLL,       // held while scrolling
        KEYBIND_RT_BRIGHTNESS_SCROLL, // held while scrolling over a floor/ceiling
        KEYBIND_RT_SAVE_AND_PLAY,
        KEYBIND_RT_DELETE,

        // UI editor
        KEYBIND_UI_NUDGE_UP,
        KEYBIND_UI_NUDGE_DOWN,
        KEYBIND_UI_NUDGE_LEFT,
        KEYBIND_UI_NUDGE_RIGHT,
        KEYBIND_UI_BIG_NUDGE,       // held with a nudge key
        KEYBIND_UI_DELETE,
        KEYBIND_UI_FOCUS_SELECTION,
        KEYBIND_UI_ZOOM_IN,
        KEYBIND_UI_ZOOM_OUT,
        KEYBIND_UI_TOGGLE_SNAP,
        KEYBIND_UI_DISABLE_SNAP,    // held while dragging
        KEYBIND_UI_ADD_TO_SELECTION, // held while clicking or box selecting
        KEYBIND_UI_KEEP_ASPECT,     // held while resizing
        KEYBIND_UI_MAXIMIZE,

        // Every editor.
        KEYBIND_RENAME,             // the selected object, in the Hierarchy

        KEYBIND_COUNT
    };

    constexpr int KEYBIND_SET_KEYS = 3; // two held, then the one pressed
    constexpr int KEYBIND_SLOTS = 2 * KEYBIND_SET_KEYS;
    constexpr int KEYBIND_DEFAULT_KEYS = 2; // the default last key of set A and of set B

    // Which editor a binding belongs to. A combo only takes its key away
    // from the single-key bindings of its own editor (see GetKeyBind).
    enum KeyBindScope {
        KEYSCOPE_MAP,     // 2D level editor
        KEYSCOPE_RUNTIME, // runtime editor
        KEYSCOPE_UI       // UI editor
    };

    struct EditorKeyBindInfo {
        const char* saveName;   // its key in UserSettings.bson
        const char* labelKey;   // en.json
        const char* groupKey;   // en.json; rows sharing one are drawn under one heading
        KeyBindScope scope;
        SDL_Scancode defaults[KEYBIND_DEFAULT_KEYS]; // no default has held keys
    };

    extern const EditorKeyBindInfo KEY_BIND_INFO[KEYBIND_COUNT];

    // The default of one of a binding's KEYBIND_SLOTS: its default key in
    // each set's last slot, empty held slots.
    [[nodiscard]] SDL_Scancode KeyBindDefault(int bind, int slot);

    // Runtime editor step sizes, set from its toolbar's Steps menu and saved
    // with the user settings. The fine ones replace the normal ones while
    // the fine scroll key is held.
    enum RuntimeStep {
        RT_STEP_HEIGHT,
        RT_STEP_FINE_HEIGHT,
        RT_STEP_TEXTURE_SCALE,
        RT_STEP_FINE_TEXTURE_SCALE,
        RT_STEP_BRIGHTNESS,
        RT_STEP_FINE_BRIGHTNESS,
        RT_STEP_TEXTURE_DRAG, // texture units per pixel of left-drag

        RT_STEP_COUNT
    };

    struct RuntimeStepInfo {
        const char* saveName;
        const char* labelKey; // en.json
        float defaultValue;
        float min;
        float max;
        const char* format;
    };

    extern const RuntimeStepInfo RUNTIME_STEP_INFO[RT_STEP_COUNT];
    extern float runtimeSteps[RT_STEP_COUNT];

    // Runtime editor gravity mode: while on, the camera sits eyeHeight above
    // the floor under it, like a play-mode camera. Saved with the user
    // settings.
    constexpr float DEFAULT_RUNTIME_EYE_HEIGHT = 41.0f; // ComponentPlayerController's default
    constexpr float MIN_RUNTIME_EYE_HEIGHT = 0.0f;
    constexpr float MAX_RUNTIME_EYE_HEIGHT = 256.0f;
    extern bool runtimeGravityMode;
    extern float runtimeEyeHeight;
    extern SDL_Scancode keyBindings[KEYBIND_COUNT][KEYBIND_SLOTS];

    // 0 turns auto save off.
    extern double autoSaveInSeconds;
    extern bool hasUnsavedChanges;

    // Pressed this frame / held, on any of its slots. A key some combo of
    // the same editor is using right now - its first key is held - doesn't
    // count, so Ctrl+A doesn't also pan left.
    [[nodiscard]] bool GetKeyBindDown(EditorKeyBind bind);
    [[nodiscard]] bool GetKeyBind(EditorKeyBind bind);

    // Shortcuts of up to three keys: hold the first two, press the third.
    // Each has two sets of three keys (COMBO_SLOTS: set A is slots 0-2, set
    // B slots 3-5), either of which triggers it. Empty held keys are left
    // out (Ctrl+Z is Ctrl, none, Z); a set with an empty last key is off.
    enum EditorCombo {
        // 2D editor
        COMBO_UNDO,
        COMBO_REDO,
        COMBO_COPY_ENTITIES,
        COMBO_PASTE_ENTITIES,
        COMBO_SELECT_ALL,
        COMBO_DUPLICATE,
        COMBO_SAVE,
        COMBO_COPY_SECTOR_EVENTS,  // Sector Mode: events and dispatches
        COMBO_PASTE_SECTOR_EVENTS,
        COMBO_DELETE_LEAVE_VOID,   // Delete, but selected sectors leave a hole
        COMBO_ADD_COMMENT,
        COMBO_TOGGLE_SNAP_TO_FLOOR, // selected entities
        COMBO_MERGE_WALLS,          // Geometry Mode: selected walls
        COMBO_COPY_WALLS,           // Geometry Mode: selected walls (+ whole sectors)
        COMBO_PASTE_WALLS,

        // Runtime editor
        COMBO_RT_UNDO,
        COMBO_RT_REDO,
        COMBO_RT_COPY_TEXTURE,
        COMBO_RT_COPY_TEXTURE_PLACEMENT,
        COMBO_RT_PASTE_TEXTURE,
        COMBO_RT_PASTE_TEXTURE_PLACEMENT,
        COMBO_RT_COPY_PROPERTIES,
        COMBO_RT_PASTE_PROPERTIES,
        COMBO_RT_RESET_PLACEMENT,
        COMBO_RT_ALIGN_TEXTURES,
        COMBO_RT_FIT_TEXTURES,
        COMBO_RT_ALIGN_TEXTURES_X,
        COMBO_RT_ALIGN_TEXTURES_Y,
        COMBO_RT_FLOOD_FILL_TEXTURE,
        COMBO_RT_FLIP_TEXTURE_X,
        COMBO_RT_FLIP_TEXTURE_Y,
        COMBO_RT_ADD_COMMENT,
        COMBO_RT_TOGGLE_SNAP_TO_FLOOR,

        // Part pastes from the shared part clipboard (PartClipboard), both
        // the 2D and the runtime editor.
        COMBO_PASTE_HEIGHT,
        COMBO_PASTE_SLOPE,
        COMBO_PASTE_BRIGHTNESS,
        COMBO_PASTE_TINT,
        COMBO_PASTE_PLACEMENT,
        COMBO_PASTE_OFFSET,
        COMBO_PASTE_SCALE,
        COMBO_PASTE_TAGS,

        // Selection groups, both the 2D and the runtime editor. Held with
        // the assign key, they store the selection instead.
        COMBO_SELECT_GROUP_1,
        COMBO_SELECT_GROUP_LAST = COMBO_SELECT_GROUP_1 + EDITOR_SELECTION_GROUP_COUNT - 1,

        // Every editor.
        COMBO_COMMAND_PALETTE,

        // UI editor
        COMBO_UI_UNDO,
        COMBO_UI_REDO,
        COMBO_UI_DUPLICATE,
        COMBO_UI_SELECT_ALL,
        COMBO_UI_COPY,
        COMBO_UI_CUT,
        COMBO_UI_PASTE,
        COMBO_UI_GROUP,

        COMBO_COUNT
    };

    constexpr int COMBO_SET_KEYS = 3; // two held, then the one pressed
    constexpr int COMBO_SLOTS = 2 * COMBO_SET_KEYS;

    struct EditorComboInfo {
        const char* saveName;
        const char* labelKey;
        const char* groupKey;
        KeyBindScope scope;
        SDL_Scancode defaults[COMBO_SLOTS];
    };

    extern const EditorComboInfo COMBO_INFO[COMBO_COUNT];
    extern SDL_Scancode comboBindings[COMBO_COUNT][COMBO_SLOTS];

    // A set's held keys held and its last key pressed this frame. When a
    // longer combo of the same editor with the same last key fires too
    // (Ctrl+Shift+Z over Ctrl+Z), only the longer one does.
    [[nodiscard]] bool GetComboDown(EditorCombo combo);

    // The asset browser calls this every frame it has keyboard focus: its
    // Ctrl+C/X/V/D are for its files, so no combo reacts to them.
    void AssetBrowserHasKeyboard();
    // It had it this frame or the last.
    [[nodiscard]] bool DoesAssetBrowserHaveKeyboard();

    // The command palette runs an action by pressing it: the next
    // GetKeyBindDown / GetComboDown asking for it is true once, as if its
    // keys had been pressed, whatever they are (none included). A press
    // nothing asks for within a couple of seconds - it belongs to an editor
    // that never opened - is dropped.
    void PressKeyBind(EditorKeyBind bind);
    void PressCombo(EditorCombo combo);

    // The name of the key a binding is on: its primary, else its alternate,
    // else "None".
    [[nodiscard]] std::string KeyBindName(EditorKeyBind bind);

    // "Left Ctrl+Z": the first set that has a second key, else "None".
    [[nodiscard]] std::string ComboName(EditorCombo combo);

    // `text` with every "{key:<saveName>}" replaced by that binding's
    // KeyBindName (or a combo's ComboName), so hints and tooltips name the
    // keys the user actually bound. Unknown names are left as they are.
    [[nodiscard]] std::string FormatKeyBinds(const std::string& text);

    // The key slot the User Settings window is waiting on a key press for,
    // nullptr when none. While set, the editor's shortcuts are off so the
    // key being bound doesn't also fire.
    extern SDL_Scancode* keyBindBeingListened;

    // ImGui frame a component inspector last drew the key it is listening
    // on. The editor stops listening once that button stops being drawn.
    extern int componentKeyBindDrawnFrame;

    // True when `key` is one of the User Settings window's key slots.
    [[nodiscard]] bool IsUserSettingsKeySlot(const SDL_Scancode* key);

    // Floor height of the sector at `point`, or 0 outside every sector.
    [[nodiscard]] float FloorHeightAt(const Vector2& point);

    // The Entity Mode palette, for the map editor's panel and the runtime
    // editor's toolbar menu (MapEditorUI.cpp).
    void DrawEntityPalette(const char* hintKey);

    // Places the palette's selection at `point`, applying the placement
    // settings, and selects it. INVALID_ID if it couldn't be placed.
    ID PlacePaletteEntityAt(const Vector2& point);

    // The palette's selection at `position` with the random yaw and default
    // tag settings applied. No undo step and no selection - the caller's
    // editor records those. INVALID_ID if it couldn't be made.
    ID CreatePaletteEntity(Level& level, const Vector3& position);

    // A new entity named after the model file, with one Model component
    // showing `modelReference` (relative to Assets, extension included), at
    // the origin. No undo step and no selection - the caller's editor records
    // those. INVALID_ID if it couldn't be made.
    ID CreateModelEntity(Level& level, const std::string& modelReference);

    // ---- Entity Mode selection actions (MapEditorGeometry.cpp) ----------
    // Each pushes one UNDO_ENTITY_POSITIONS step when it moved anything.
    enum EntityAlignment {
        ALIGN_MIN_X,
        ALIGN_CENTER_X,
        ALIGN_MAX_X,
        ALIGN_MIN_Z,
        ALIGN_CENTER_Z,
        ALIGN_MAX_Z,
    };

    // Against the selection's bounds. Returns how many entities moved.
    int AlignSelectedEntities(EntityAlignment alignment);

    // Spaces the selection evenly between its two outermost entities on
    // that axis (needs 3 or more). Returns how many entities moved.
    int DistributeSelectedEntities(bool alongX);

    int SnapSelectedEntitiesToGrid();
    int DropSelectedEntitiesToFloor();

    // Turns each entity about world up to face map point `target` (X, Z),
    // or away from it. Entities snapped to a wall keep facing away from it.
    // One undo step; returns how many turned. Used by both editors.
    int PointEntitiesAt(Level& level, const std::vector<ID>& entityIDs, const Vector2& target, bool away);

    // Snap to Floor (Level::floorSnapOff) for each entity: all take the
    // primary's new state (the first entity's when the primary isn't listed). Turning it on
    // snaps them now. One undo step; returns how many changed, and
    // *turnedOn the new state. Used by the inspector and both editors.
    int ToggleEntitySnapToFloor(Level& level, const std::vector<ID>& entityIDs, ID primaryID, bool* turnedOn = nullptr);

    // ---- Sector height and light tools (MapEditorGeometry.cpp) ------------
    // A floor or ceiling of one of a sector's floor intervals.
    struct FlatTarget {
        ID sectorID = INVALID_ID;
        int floorIndex = 0;
        bool ceiling = false;
    };

    // Moves each floor or ceiling to the next height up (or down) among the
    // same surfaces of the sectors across its two-sided walls, or with
    // `extreme` to the highest (lowest) of them, kept inside its interval.
    // Entities standing on a moved floor ride along. One undo step; returns
    // how many moved.
    int MoveFlatsToNeighbourHeight(Level& level, const std::vector<FlatTarget>& targets, bool raise, bool extreme);

    // A neighbour's height along one edge of a sector's bounding box: the
    // same kind of surface (floor or ceiling) of the sector across a
    // two-sided wall lying on that edge, at the wall's middle. `edge` names
    // the edge the way slopes do: PLUS_X is the max X edge, MINUS_X the min
    // X one, PLUS_Z / MINUS_Z the same along Z. Of a neighbour's floor
    // intervals, the one nearest this surface's height counts.
    struct EdgeNeighbourHeight {
        SlopeDirection edge = PLUS_X;
        float height = 0.0f;
    };

    [[nodiscard]] std::vector<EdgeNeighbourHeight> NeighbourEdgeHeights(const Level& level, const Sector& sector, int floorIndex, bool ceiling);

    // Slopes each floor or ceiling so it runs from the neighbours' height on
    // one side of it to the neighbours' height on the opposite side - a step
    // becomes a ramp. Uses the axis with neighbours on both sides, the one
    // with the bigger rise when both have them; surfaces without opposite
    // neighbours are left alone. One undo step; returns how many changed.
    int SlopeBetweenNeighbours(Level& level, const std::vector<FlatTarget>& targets);

    // Gives each sector the light (colour and level) of `sourceSectorID`.
    // One undo step; returns how many changed.
    int MatchSectorBrightness(Level& level, const std::vector<ID>& sectorIDs, ID sourceSectorID);

    // ---- Part clipboard (MapEditorGeometry.cpp) ----------------------------
    // Every copy in either editor (texture, texture + placement, Scene
    // properties, Sector Mode Alt+C) also takes these parts from the wall,
    // floor or ceiling it copied from, and each part has a paste of its own.
    // One clipboard for both editors. A copy replaces all of it: a part the
    // source doesn't have (a wall has no height) isn't there to paste.
    struct PartClipboard {
        bool hasHeight = false;
        float height = 0.0f;

        bool hasSlope = false;
        SlopeDirection slopeDirection = PLUS_X;
        float slopeStrength = 0.0f;

        bool hasLight = false; // the sector's brightness
        Vector3 light = {};

        bool hasTint = false; // a flat's colour, or a wall's
        Vector4 tint = {};

        bool hasPlacement = false; // offset, scale, flip and scroll of the first frame
        TextureFrame placement;

        bool hasTags = false; // a floor's tags, or a wall's
        std::vector<TagId> tagIds;
    };

    extern PartClipboard partClipboard;

    void CopyPartsFromFlat(const Sector& sector, int floorIndex, bool ceiling);
    // `slot`: the piece the placement comes from; none takes the first
    // piece with a texture.
    void CopyPartsFromWall(const Wall& wall, std::optional<WallSurfaceSlot> slot);

    enum class PastePart { Height, Slope, Brightness, Tint, Placement, Offset, Scale, Tags };

    // A wall to paste onto: one piece, or with no slot all it shows (top,
    // bottom, and middle when it has one).
    struct WallPartTarget {
        ID wallID = INVALID_ID;
        std::optional<WallSurfaceSlot> slot;
    };

    // Pastes `part` onto the walls and flats that take it (height, slope and
    // brightness only go onto flats; brightness once per sector). Heights
    // stay inside their floor interval and carry what stands on a floor.
    // One undo step. Returns how many changed, or -1 when the clipboard has
    // no such part. Shows a toast either way.
    int PastePartOnto(Level& level, PastePart part, const std::vector<WallPartTarget>& walls, const std::vector<FlatTarget>& flats);

    // Each part paste's combo.
    inline constexpr std::pair<EditorCombo, PastePart> PART_PASTE_COMBOS[] = {
        {COMBO_PASTE_HEIGHT, PastePart::Height},
        {COMBO_PASTE_SLOPE, PastePart::Slope},
        {COMBO_PASTE_BRIGHTNESS, PastePart::Brightness},
        {COMBO_PASTE_TINT, PastePart::Tint},
        {COMBO_PASTE_PLACEMENT, PastePart::Placement},
        {COMBO_PASTE_OFFSET, PastePart::Offset},
        {COMBO_PASTE_SCALE, PastePart::Scale},
        {COMBO_PASTE_TAGS, PastePart::Tags},
    };

    // One .prefab per selected entity in Assets/Prefabs, named after the
    // entity; each entity becomes a linked instance of its new prefab.
    // Returns how many were made; `errorMessage` gets the last failure.
    int CreatePrefabsFromSelectedEntities(std::string* errorMessage);

    // Saves one entity (world or UI) as a new .prefab in `folder` (an
    // absolute path inside Assets), named after it like the above, and links
    // the entity to it. Returns the new file's path, empty on failure.
    std::filesystem::path CreatePrefabFromEntity(ID entityID, const std::filesystem::path& folder, std::string* errorMessage);

    // Makes the entity palette rescan Assets for prefabs on its next draw.
    void RescanEntityPalette();

    struct EntityTransformUndo {
        std::vector<std::pair<ID, Vector3>> positions;
    };

    // ---- Undo history ----------------------------------------------------
    // Every map editor undo step restores one kind of state. Undoing a step
    // swaps the current state of that kind into it, so the same step, moved
    // to redoSteps, redoes it.
    enum UndoKind {
        UNDO_GEOMETRY,           // walls and sectors
        UNDO_ENTITY_POSITIONS,   // some entities' positions
        UNDO_ENTITIES,           // every entity and component - adds and deletes
        UNDO_ENTITY_COMPONENTS,  // some entities and their components - inspector edits
        UNDO_COMMENTS,           // the level's comments
    };

    struct CommentsSnapshot {
        std::vector<EditorComment> comments;
        ID nextCommentID = 1;
    };

    // Entities remember which sector they're in by its place in the list.
    // SectorIDsInOrder before that order changes, RemapSectorIndices after.
    [[nodiscard]] std::vector<ID> SectorIDsInOrder(const Level& level);
    void RemapSectorIndices(Level& level, const std::vector<ID>& oldOrder);

    struct EntitiesSnapshot {
        std::vector<Entity> entities;
        ID nextEntityID = 1;

#define TILKY_SNAPSHOT_STORAGE(Type, Bit, Storage, LabelKey) decltype(Level::Storage) Storage;
        TILKY_COMPONENTS(TILKY_SNAPSHOT_STORAGE)
#undef TILKY_SNAPSHOT_STORAGE
    };

    // One entity and every component it owns, each type in the entity's
    // own order.
    struct EntityComponentsState {
        Entity entity;

#define TILKY_ENTITY_STATE_STORAGE(Type, Bit, Storage, LabelKey) std::vector<Type> Storage;
        TILKY_COMPONENTS(TILKY_ENTITY_STATE_STORAGE)
#undef TILKY_ENTITY_STATE_STORAGE
    };

    using EntityComponentsSnapshot = std::vector<EntityComponentsState>;

    // Entities that don't exist are left out.
    [[nodiscard]] EntityComponentsSnapshot CaptureEntityComponents(Level& level, const std::vector<ID>& entityIDs);

    // Puts each entity in `snapshot` back as it was and leaves its current
    // state in `snapshot`, so the same call takes it back the other way.
    // Entities that no longer exist are skipped.
    void SwapEntityComponents(Level& level, EntityComponentsSnapshot& snapshot);

    // Adds the states in `from` for entities `into` doesn't have yet.
    void AddMissingEntityComponents(EntityComponentsSnapshot& into, EntityComponentsSnapshot from);

    // Turns the inspector's edits of an entity - its fields, name, tags,
    // added, removed or reordered components - into undo steps. Each frame,
    // BeginInspectorEdit goes before the inspectors draw and EndInspectorEdit
    // right after them, before the edit is passed on to the rest of a
    // multi-selection. One drag or one typing session is one step.
    struct InspectorEditTracker {
        ID entityID = INVALID_ID;
        nlohmann::json before;               // in the save format, to spot changes
        EntityComponentsSnapshot beforeState;

        // The edit in progress already has its step, the last one, if the
        // history hasn't changed since (historyVersion).
        bool stepOpen = false;
        std::uint64_t historyVersion = 0;
    };

    void BeginInspectorEdit(Level& level, InspectorEditTracker& tracker, ID entityID);

    // When the entity changed since BeginInspectorEdit: its state from then,
    // plus `others` (the rest of the selection) as they are now.
    [[nodiscard]] std::optional<EntityComponentsSnapshot> EndInspectorEdit(Level& level, InspectorEditTracker& tracker, const std::vector<ID>& others = {});

    // EndInspectorEdit, recorded in the map editor's history.
    void RecordInspectorEdit(Level& level, InspectorEditTracker& tracker, const std::vector<ID>& others = {});

    // The same for the wall and sector inspectors: Begin before the
    // inspector draws, End right after it, before the edit is passed on to
    // the rest of a selection or a sector's children. One drag or one
    // typing session is one step.
    struct GeometryInspectorEditTracker {
        bool isSector = false;
        ID id = INVALID_ID;
        nlohmann::json before; // in the save format, to spot changes
        std::optional<Wall> wallBefore;
        std::optional<Sector> sectorBefore;

        // As InspectorEditTracker's.
        bool stepOpen = false;
        std::uint64_t historyVersion = 0;
    };

    void BeginWallInspectorEdit(GeometryInspectorEditTracker& tracker, const Wall& wall);
    void BeginSectorInspectorEdit(GeometryInspectorEditTracker& tracker, const Sector& sector);

    // When the wall or sector changed since Begin: every wall and sector as
    // they are now, with that one put back as it was.
    [[nodiscard]] bool EndGeometryInspectorEdit(const Level& level, GeometryInspectorEditTracker& tracker,
                                                std::vector<Wall>* walls, std::vector<Sector>* sectors);

    // EndGeometryInspectorEdit, recorded in the map editor's history. True
    // when it changed something.
    bool RecordGeometryInspectorEdit(const Level& level, GeometryInspectorEditTracker& tracker, const char* labelKey);

    // The same for the linedef inspector. Linedefs aren't saved yet, so the
    // change check compares the linedef itself rather than its save format.
    struct LinedefInspectorEditTracker {
        ID id = INVALID_ID;
        std::optional<Linedef> before;

        // As InspectorEditTracker's.
        bool stepOpen = false;
        std::uint64_t historyVersion = 0;
    };

    void BeginLinedefInspectorEdit(LinedefInspectorEditTracker& tracker, const Linedef& linedef);

    // Pushes (or extends the open) geometry undo step when the linedef
    // changed since Begin. True when it changed something.
    bool RecordLinedefInspectorEdit(const Level& level, LinedefInspectorEditTracker& tracker, const char* labelKey);

    struct UndoStep {
        UndoKind kind = UNDO_GEOMETRY;
        const char* labelKey = ""; // en.json
        int count = 0;             // shown after the label when above 1

        GeometrySnapshot geometry;            // UNDO_GEOMETRY
        EntityTransformUndo positions;        // UNDO_ENTITY_POSITIONS
        EntitiesSnapshot entities;            // UNDO_ENTITIES
        EntityComponentsSnapshot components;  // UNDO_ENTITY_COMPONENTS
        CommentsSnapshot comments;            // UNDO_COMMENTS

        // Set on steps that change wall snaps (any kind): every snap, swapped
        // with WallSnap::All() along with the step's own state.
        std::optional<WallSnap::Snaps> wallSnaps;

        // Set on steps that toggle Snap to Floor: Level::floorSnapOff, swapped
        // the same way.
        std::optional<std::unordered_set<ID>> floorSnapOff;

        // Set on geometry steps that also moved entities (sector drags carry
        // the entities inside, floors carry what stands on them): their
        // positions, swapped along with the step's own state.
        std::optional<EntityTransformUndo> carriedEntities;

        // Set on geometry steps that change entities in other ways too: all
        // of them, swapped along with the step's own state.
        std::optional<EntitiesSnapshot> withEntities;

        // The UI layout the step was made in (the UI editor editing one), 0
        // for the level. Undoing it edits that layout, and shows it.
        std::uint64_t uiLayout = 0;
    };

    constexpr std::size_t MAX_MAP_UNDO_STEPS = 128;

    extern std::vector<UndoStep> undoSteps; // oldest first
    extern std::vector<UndoStep> redoSteps; // the next one to redo last

    // Changes whenever a step is pushed, undone or redone, or the history is
    // cleared.
    extern std::uint64_t undoHistoryVersion;

    // Level loads and new levels start a fresh history.
    void ClearUndoHistory();

    // A new step; clears the redo steps.
    void PushUndoStep(UndoStep step);

    [[nodiscard]] EntitiesSnapshot CaptureEntitiesSnapshot();
    // `wallSnapsBefore`: the snaps before the change, for changes that add or
    // remove snaps too (pasting a snapped entity).
    void PushEntitiesUndo(EntitiesSnapshot before, const char* labelKey, int count = 0,
                          std::optional<WallSnap::Snaps> wallSnapsBefore = std::nullopt);
    // Runs what was picked in an entity inspector's prefab menus, as one undo
    // step. True when there was something: entities may be gone or moved.
    bool RunPrefabActionWithUndo();
    void PushEntityPositionsUndo(EntityTransformUndo before, const char* labelKey, int count = 0);

    [[nodiscard]] CommentsSnapshot CaptureCommentsSnapshot();
    void PushCommentsUndo(CommentsSnapshot before, const char* labelKey);

    // WallSnap::Disable and WallSnap::SetGap for either editor's inspector,
    // with an undo step. Gap changes close together - one drag - are one.
    void DisableWallSnapsWithUndo(const std::vector<ID>& entities);
    void SetWallSnapGapWithUndo(Level& level, const std::vector<ID>& entities, float gap);

    // "Label" or "Label (count)", localised.
    [[nodiscard]] std::string HistoryLabel(const char* labelKey, int count);

    void UndoLastAction();
    void RedoLastAction();

    // Undoes or redoes until `position` steps are done (0: all undone).
    void JumpToUndoPosition(std::size_t position);

    // Selects the wall, sector, linedef or entity, switching to the mode
    // that edits it, opens its inspector and centres the view on it. The
    // level itself (EventOwnerKind::LEVEL) opens World Settings. Used by the
    // Tag Explorer and the Comments panel (MapEditorInput.cpp).
    void SelectAndShowObject(EventOwnerKind kind, ID id);

    // ---- Selection groups (MapEditorInput.cpp) ----------------------------
    // Stores the 2D editor's selection - walls, sectors, linedefs and
    // entities - in group `index` of the level, replacing what it held.
    void AssignSelectionGroup(int index);

    // Selects what group `index` holds (what still exists), switching to the
    // mode that shows it when the current one doesn't. Returns how many
    // objects were selected.
    int SelectSelectionGroup(int index);

    // Ctrl+A: every wall (Geometry Mode), entity (Entity Mode) or sector
    // (Sector Mode) that passes the canvas filter.
    void SelectAllInMode();

    // Ctrl+D: copies of the selected entities, one grid step down and right
    // of the originals, selected in their place.
    void DuplicateSelectedEntities();

    // Copies the clipboard's entities that still exist, each with its
    // children. The primary (the first) lands at `target` (x, z) and the
    // rest keep their offsets from it. Heights are kept, unless
    // `targetHeight` is given: then the primary's feet go to it and the rest
    // keep their height offsets too. One undo step; the copies become the
    // selection and are returned, the primary first.
    std::vector<ID> PasteEntityClipboard(Level& level, const Vector2& target, const char* labelKey,
                                         std::optional<float> targetHeight = std::nullopt);

    // Texture preview / Texture View Mode access point. Textures are
    // identified by name (relative to the Assets folder), not by index.
    // Returns nullptr safely while it loads, or if the file is missing or
    // unavailable - never crashes on a missing texture. See EditorTextureCache.
    const EditorTextureCache::Texture* GetEditorTexture(const std::string& textureFileName);

    // Every thumbnail the shared inspector widgets draw goes through here.
    // The map editor loads in the background (GetEditorTexture); the Runtime
    // Editor points previewTextureProvider at its IRenderer in
    // RuntimeEditor::Start() (and clears it in Shutdown()), which loads at once.
    //
    // Both defined in MapEditorUI.cpp.
    extern ImTextureID (*previewTextureProvider)(const std::string& textureFileName);
    [[nodiscard]] ImTextureID GetPreviewTextureID(const std::string& textureFileName);

    void DrawTextureThumbnailBox(const std::string& textureFileName, float size);
    void DrawTextureThumbnailRow(const std::string& textureFileName);

    // Drag-and-drop / click-to-assign field for referencing a project
    // asset (texture, sound, or script) by name. Draws `label`, the
    // current value (or a placeholder), and a Clear button; for Texture
    // fields with previewSize > 0, also draws an inline thumbnail.
    // Accepts a drop from the Asset Browser, or a click here right after
    // double-clicking a matching asset there. Returns true the frame
    // `value` changes.
    bool DrawAssetField(const char* label, std::string& value, AssetKind kind, float previewSize = 0.0f);

    // A texture field for inspectors: the thumbnail with the file name and
    // Clear beside it rather than below. `drawButtons` adds buttons after Clear.
    bool DrawTextureThumbnailField(std::string& value, float previewSize, const char* tooltip = nullptr,
                                   const std::function<void()>& drawButtons = {});

    // Drag-and-drop of an entity onto the Asset Browser, which makes a
    // prefab of it. Sources are the hierarchy rows and the canvas: a left
    // press that carries on onto a panel (see SubmitCanvasEntityDragSource).
    // Object fields don't take drops; they have a Pick button
    // (BeginObjectPick).
    inline constexpr const char* ENTITY_REF_PAYLOAD = "TILKY_ENTITY_REF";

    struct LevelObjectDragPayload {
        ID id = INVALID_ID;

        // Set when the drag started on the canvas: the entity has been
        // following the cursor since, so a successful drop has to put it
        // back where it was (see RevertCanvasEntityDrag).
        bool fromCanvas = false;
    };

    // Makes the hierarchy row just drawn draggable (onto another row to
    // parent it, an entity also onto the Asset Browser). Used by both the Map
    // Editor's and the UI Editor's hierarchies. Defined in MapEditorUI.cpp.
    void HierarchyRowDragSource(const char* payloadType, ID id, const std::string& label, bool nests);

    // Small rounded count badge drawn SameLine after a hierarchy section
    // header. Defined in MapEditorUI.cpp.
    void DrawCountBadge(int count);

    // The type marker in front of a hierarchy row, in a fixed-width slot so
    // the names line up: `icon` (a Font Awesome glyph) when the icon font
    // loaded, otherwise the bracketed `fallback`. `color` is for the dark
    // theme and is darkened for the light one. Defined in MapEditorUI.cpp.
    void DrawHierarchyTypeIcon(const char* icon, const char* fallback, const ImVec4& color);

    // Square "clear" button for the end of a search field: an X icon when
    // the icon font loaded, otherwise a plain "x". Defined in MapEditorUI.cpp.
    bool ClearSearchButton(const char* id);

    // Hierarchy row text for both editors: "Name  (#id)" once the object
    // is named, "Sector #id" / "Wall #id" until then. Always the stable
    // ID, so it matches the inspector header. Defined in MapEditorUI.cpp.
    std::string SectorHierarchyLabel(const Sector& sector);
    std::string WallHierarchyLabel(const Wall& wall);
    std::string LinedefHierarchyLabel(const Linedef& linedef);

    // Called once per frame from the UI pass. Turns an in-progress canvas
    // entity drag into an ImGui drag source while the cursor is over a
    // panel, so it can be dropped onto the Asset Browser. Defined in
    // MapEditorInput.cpp.
    void SubmitCanvasEntityDragSource();

    // Puts every entity moved by the last canvas drag back where it was
    // when that drag started, and restores the selection the drag's press
    // replaced. Defined in MapEditorInput.cpp.
    void RevertCanvasEntityDrag();

    // The entity the inspector must keep showing while a canvas drag is in
    // progress (the press has already re-selected the dragged entity), or
    // INVALID_ID when the inspector should follow the selection as usual.
    // Defined in MapEditorInput.cpp.
    ID GetCanvasDragPinnedEntity();

    // The single Unity-style selection: clears every selection that isn't
    // of `keep`'s kind (walls, sectors, linedefs, entities) and closes its
    // inspector. Called by the gestures that open an object - right click
    // and hierarchy rows. Defined in MapEditorInput.cpp.
    void ClearSelectionsExcept(EventOwnerKind keep);

    // One object under the cursor. `distance` is from the cursor to an
    // entity's centre or a line, in world units; sectors are areas, so theirs
    // is the largest float.
    struct CanvasPick {
        EventOwnerKind kind = EventOwnerKind::ENTITY;
        ID id = INVALID_ID;
        float distance = 0.0f;
    };

    // What the current mode can select under the cursor, closest first: only
    // entities in Entity Mode, sectors in Sector Mode, walls in Geometry Mode
    // and linedefs in Linedef Mode.
    // Defined in MapEditorInput.cpp.
    [[nodiscard]] std::vector<CanvasPick> CanvasPicksAt(const Vector2& mouseWorld);

    // Right click: opens the first of CanvasPicksAt. Clicking the
    // same spot again steps to the next one, and KEYBIND_PICK_MENU lists them
    // instead. Ctrl adds to / removes from the selection of that kind, without
    // stepping. Nothing under the cursor closes the inspector.
    // Defined in MapEditorInput.cpp.
    void HandleCanvasRightClick(const Vector2& mouseWorld);

    // Called once per frame from the UI pass: the pick menu and the label by
    // the cursor when more than one object is under it.
    void DrawCanvasPickUI();
    
    // Safe to call unconditionally - it no-ops if the drop didn't land on
    // the Asset Browser panel, or if the Map Editor window isn't the one
    // the drop occurred over.
    void HandleAssetBrowserFileDrop(SDL_WindowID windowID, float x, float y, const char* filePath);

    void QueueLevelLoad(const std::string& levelName);
    bool ProcessPendingLevelLoad();

    void UpdateLevels();
    // UpdateLevels(), unless no level file under Assets changed since it last
    // ran. Changes the editor makes itself call UpdateLevels() directly.
    void UpdateLevelsIfChanged();

    void ClearManualSectorSelection();
    void CreateManualSector();

    bool SaveUserSettings();
    bool LoadUserSettings();

    bool SaveProjectSettings();
    bool LoadProjectSettings();
}