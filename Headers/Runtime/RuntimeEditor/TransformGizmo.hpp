#ifndef TILKY_ENGINE_TRANSFORMGIZMO_HPP
#define TILKY_ENGINE_TRANSFORMGIZMO_HPP

#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector3.hpp"

#include <algorithm>
#include <cmath>

struct ComponentTransform;
struct ImDrawList;

// The runtime editor's Unity-style transform gizmo, drawn on the entity being
// edited. The move tool has an arrow per world axis and a square per plane
// between two axes; the rotate tool has a ring per local axis; the scale
// tool has a box-tipped line per local axis and a centre box that scales all
// three together, each scaling by how far it is dragged (twice as far out =
// twice the scale). Handles are
// coloured by axis (a plane by the axis it is perpendicular to) with the Map
// Editor's gizmo colours, and drawn over the 3D view with ImGui. Moves and
// scales snap to the Map Editor grid and rotations to 15 degrees unless
// `snap` is false.
namespace TransformGizmo {
    enum class Tool {
        Move,
        Rotate,
        Scale
    };

    // The smallest scale an unsnapped scale drag leaves.
    inline constexpr float MIN_SCALE = 0.01f;

    // A Transform scale value a scale drag leaves: on the grid (at least one
    // step) when snapping, otherwise just kept above zero. Shared with the 2D
    // map's scale handles.
    [[nodiscard]] inline float FinishScale(const float value, const bool snapToGrid, const float gridSize) {
        if (snapToGrid) return std::max(std::round(value / gridSize) * gridSize, gridSize);
        return std::max(value, MIN_SCALE);
    }

    // The camera and viewport the gizmo is seen through - the same basis the
    // runtime editor builds its mouse rays from.
    struct View {
        Vector3 eye;
        Vector3 forward; // unit
        Vector3 left;    // unit, horizontal
        Vector3 up;      // unit
        float tanHalfFov = 1.0f;
        Vector2 viewportSize;
        // Where the view's top-left corner is in the window (the Scene
        // panel's image); screen points and `mouse` are window coordinates.
        Vector2 viewportOrigin;
    };

    // Starts a drag when `mouse` (window pixels) is over a handle. Returns
    // whether it did.
    bool BeginDrag(const View& view, Tool tool, const ComponentTransform& transform, Vector2 mouse);

    // Applies the drag in progress for the current mouse position. Returns
    // true when the transform changed.
    bool UpdateDrag(const View& view, ComponentTransform& transform, Vector2 mouse, bool snap);

    void EndDrag();
    [[nodiscard]] bool IsDragging();

    // Projects a world point to window pixels. False when it is behind the camera.
    bool ProjectPoint(const View& view, const Vector3& point, Vector2& screen);

    // Draws onto `drawList` (the Scene panel's), so call it inside an ImGui
    // frame. With `showHover`, the handle under `mouse` is highlighted; the
    // one being dragged always is.
    void Draw(ImDrawList* drawList, const View& view, Tool tool, const ComponentTransform& transform, Vector2 mouse, bool showHover);
}

#endif //TILKY_ENGINE_TRANSFORMGIZMO_HPP
