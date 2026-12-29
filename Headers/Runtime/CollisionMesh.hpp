#ifndef TILKY_ENGINE_COLLISIONMESH_HPP
#define TILKY_ENGINE_COLLISIONMESH_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "Headers/Math/Vector/Vector3.hpp"
#include "Headers/Objects/Types.hpp"

enum class ModelCulling : std::uint8_t;
struct ComponentCollider;
struct ComponentModel;
struct ComponentTransform;
struct Level;

// A model's triangles as collision uses them: the shape of a Mesh collider
// (COLLIDERTYPE_MESH). In the model's own space, where it fits a 1-unit box
// (see ModelLoader), at rest: animations don't move it. Shared by every
// collider that uses the same model.
struct CollisionMesh {
    struct Triangle {
        Vector3 a, b, c;
    };

    struct Edge {
        Vector3 a, b;
    };

    // A box around some triangles. Its children are the next node and
    // `right`; a leaf has `count` triangles from `first` instead.
    struct Node {
        Vector3 min, max;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
        std::uint32_t right = 0;
    };

    std::vector<Triangle> triangles; // in the nodes' order
    std::vector<Node> nodes;         // the first is the whole mesh
    std::vector<Edge> edges;         // its outline: no lines across flat faces
    std::size_t fullCount = 0;       // triangles before simplifying

    // ModelRig::normalization: how the file's own units were fitted in the box.
    float fitScale = 1.0f;
    Vector3 fitOffset;

    // Fills in nodes and edges from the triangles. Flat ones are dropped.
    void Build();
};

// What the queries need to know about a Mesh collider where it is now.
// Only good while the collider and its mesh are.
struct MeshPlacement {
    const CollisionMesh* mesh = nullptr; // nullptr = nothing to collide with

    // From the mesh's space to the world, and back.
    Vector3 columns[3];
    Vector3 origin;
    Vector3 inverseRows[3];

    // The upright box around it in the world.
    Vector3 min, max;

    [[nodiscard]] Vector3 ToWorld(const Vector3& point) const;
    [[nodiscard]] Vector3 ToLocal(const Vector3& point) const;
};

namespace CollisionMeshes {
    // Gives every Mesh collider its mesh: its own Collision Model, or else
    // its entity's first Model, simplified as much as it asks. `wait` reads files that aren't read yet;
    // otherwise they are read in the background, and the collider stays
    // empty until then. Cheap when nothing changed.
    void Resolve(Level& level, bool wait);

    // Files that changed or couldn't be read are read again by the next
    // Resolve. Called when a level starts.
    void ForgetChanged();

    // The model file a Mesh collider takes its shape from, empty = none.
    [[nodiscard]] const std::string& FileOf(const Level& level, const ComponentCollider& collider);

    enum class Status { Loading, Ready, Failed };

    // For the inspector. `error` says why it failed.
    [[nodiscard]] Status StatusOf(const std::string& fileName, std::string* error = nullptr);

    [[nodiscard]] MeshPlacement Place(const ComponentTransform& transform, const ComponentCollider& collider);

    // The same for a Model, collider or not, for rays that meet what's drawn.
    // It has no mesh yet, and its box is the one the model is fitted in: test
    // that first, as ReadShape may have to read the file.
    [[nodiscard]] MeshPlacement PlaceModel(const ComponentTransform& transform, const ComponentModel& model);

    // Gives it the Model's exact shape, at rest. False when the file can't be
    // read or, without `wait`, hasn't been yet.
    bool ReadShape(MeshPlacement& placement, const ComponentModel& model, bool wait);

    // An upright body: a capsule standing on `base`, or a box centred on it
    // in X and Z. PhysicsSystem's bodies, without the rest.
    struct Shape {
        Vector3 base;
        float height = 0.0f;
        float radius = 0.0f; // capsule only
        float halfX = 0.0f;  // box only
        float halfZ = 0.0f;
        bool isBox = false;
    };

    struct Contact {
        Vector3 normal; // the way out for the body, unit length
        Vector3 point;  // on the mesh
        float depth = 0.0f; // below 0: this far from touching
        float faceY = 0.0f; // how level the triangle is: 1 a floor or ceiling, 0 a wall
    };

    // Everywhere the body touches the mesh, or is less than `margin` from
    // it: at most one per triangle, the deepest first.
    void FindContacts(const MeshPlacement& mesh, const Shape& body, float margin, std::vector<Contact>& contacts);

    // The deepest of them, if it touches.
    [[nodiscard]] bool FindDeepest(const MeshPlacement& mesh, const Shape& body, Contact& contact);

    // Inside a closed mesh.
    [[nodiscard]] bool Contains(const MeshPlacement& mesh, const Vector3& point);

    // Touching it or inside it.
    [[nodiscard]] bool Overlaps(const MeshPlacement& mesh, const Shape& body);

    struct RayResult {
        float distance = 0.0f;
        Vector3 normal; // facing the ray, unit length
    };

    // `direction` must be unit length. Both sides of a triangle count.
    [[nodiscard]] std::optional<RayResult> Raycast(const MeshPlacement& mesh, const Vector3& origin, const Vector3& direction, float length);

    // Passes through the triangles that `culling` keeps the renderer from drawing.
    [[nodiscard]] std::optional<RayResult> Raycast(const MeshPlacement& mesh, const Vector3& origin, const Vector3& direction, float length,
                                                   ModelCulling culling);

    // The top of the step the body runs into at `contact`: the highest
    // ground just behind it that is no steeper than `minNormalY`, above the
    // body's bottom by at most `stepSize`.
    [[nodiscard]] std::optional<float> FindStepTop(const MeshPlacement& mesh, const Shape& body, const Contact& contact,
                                                   float stepSize, float minNormalY);

    // Where the mesh cuts the upright plane through a ray seen from above:
    // from (distance, height) to (distance, height), `from` the nearer.
    struct SlicePiece {
        float fromDistance = 0.0f, fromHeight = 0.0f;
        float toDistance = 0.0f, toHeight = 0.0f;
    };

    void Slice(const MeshPlacement& mesh, const Vector3& origin, const Vector3& flatDirection, float length, std::vector<SlicePiece>& pieces);

    // Whether a solid Mesh collider is between the two points. The entities
    // `ignoredA` and `ignoredB` don't count.
    [[nodiscard]] bool BlocksLine(const Level& level, const Vector3& from, const Vector3& to, ID ignoredA, ID ignoredB);

    // Every solid Mesh collider that reaches into the box, except
    // `ignoredEntity`'s.
    void Gather(const Level& level, const Vector3& min, const Vector3& max, ID ignoredEntity, std::vector<MeshPlacement>& placements);
}

#endif //TILKY_ENGINE_COLLISIONMESH_HPP
