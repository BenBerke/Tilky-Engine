#include "Headers/Runtime/CollisionMesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cfloat>
#include <chrono>
#include <filesystem>
#include <future>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>

#include <meshoptimizer.h>
#include <spdlog/spdlog.h>
#include <tracy/Tracy.hpp>

#include "Headers/Math/Constants.hpp"
#include "Headers/Math/Quaternion/QuaternionMath.hpp"
#include "Headers/Math/Vector/Vector3Math.hpp"
#include "Headers/Objects/Level.hpp"
#include "Headers/Runtime/Renderer/ModelCache.hpp"

namespace fs = std::filesystem;
using Vector3Math::Cross;
using Vector3Math::Dot;

namespace {
    constexpr std::uint32_t LEAF_TRIANGLES = 4;

    float Axis(const Vector3& v, const int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

    Vector3 Min(const Vector3& a, const Vector3& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
    Vector3 Max(const Vector3& a, const Vector3& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

    bool BoxesTouch(const Vector3& minA, const Vector3& maxA, const Vector3& minB, const Vector3& maxB) {
        return minA.x <= maxB.x && maxA.x >= minB.x && minA.y <= maxB.y && maxA.y >= minB.y && minA.z <= maxB.z && maxA.z >= minB.z;
    }

    Vector3 Centre(const CollisionMesh::Triangle& triangle) { return (triangle.a + triangle.b + triangle.c) * (1.0f / 3.0f); }

    std::uint32_t BuildNode(CollisionMesh& mesh, const std::uint32_t first, const std::uint32_t count) {
        const auto index = static_cast<std::uint32_t>(mesh.nodes.size());
        mesh.nodes.emplace_back();

        Vector3 low = mesh.triangles[first].a, high = low;
        Vector3 centreLow = Centre(mesh.triangles[first]), centreHigh = centreLow;
        for (std::uint32_t i = first; i < first + count; ++i) {
            const CollisionMesh::Triangle& triangle = mesh.triangles[i];
            low = Min(low, Min(triangle.a, Min(triangle.b, triangle.c)));
            high = Max(high, Max(triangle.a, Max(triangle.b, triangle.c)));
            centreLow = Min(centreLow, Centre(triangle));
            centreHigh = Max(centreHigh, Centre(triangle));
        }
        mesh.nodes[index].min = low;
        mesh.nodes[index].max = high;

        if (count <= LEAF_TRIANGLES) {
            mesh.nodes[index].first = first;
            mesh.nodes[index].count = count;
            return index;
        }

        // Halved along the longest side of the box around their centres.
        const Vector3 size = centreHigh - centreLow;
        const int axis = size.x >= size.y && size.x >= size.z ? 0 : size.y >= size.z ? 1 : 2;
        const std::uint32_t half = count / 2;
        const auto begin = mesh.triangles.begin() + first;
        std::nth_element(begin, begin + half, begin + count, [axis](const CollisionMesh::Triangle& a, const CollisionMesh::Triangle& b) {
            return Axis(a.a, axis) + Axis(a.b, axis) + Axis(a.c, axis) < Axis(b.a, axis) + Axis(b.b, axis) + Axis(b.c, axis);
        });

        BuildNode(mesh, first, half);
        const std::uint32_t right = BuildNode(mesh, first + half, count - half);
        mesh.nodes[index].right = right;
        return index;
    }

    // Calls `visit` with every triangle whose box may touch the given one,
    // both in the mesh's space.
    template <typename Visit>
    void ForEachIn(const CollisionMesh& mesh, const Vector3& low, const Vector3& high, Visit&& visit) {
        if (mesh.nodes.empty()) return;

        // Halving a mesh of 2^32 triangles is 32 deep.
        std::array<std::uint32_t, 64> stack;
        std::size_t size = 0;
        stack[size++] = 0;

        while (size > 0) {
            const std::uint32_t index = stack[--size];
            const CollisionMesh::Node& node = mesh.nodes[index];
            if (!BoxesTouch(low, high, node.min, node.max)) continue;

            if (node.count > 0) {
                for (std::uint32_t i = node.first; i < node.first + node.count; ++i) visit(mesh.triangles[i]);
                continue;
            }
            stack[size++] = node.right;
            stack[size++] = index + 1;
        }
    }

    // The same with a box in the world; the triangles come out in the world.
    template <typename Visit>
    void ForEachNear(const MeshPlacement& placement, const Vector3& low, const Vector3& high, Visit&& visit) {
        if (placement.mesh == nullptr || !BoxesTouch(low, high, placement.min, placement.max)) return;

        const Vector3 centre = placement.ToLocal((low + high) * 0.5f);
        const Vector3 half = (high - low) * 0.5f;
        const auto reach = [&](const Vector3& row) { return std::abs(row.x) * half.x + std::abs(row.y) * half.y + std::abs(row.z) * half.z; };
        const Vector3 extent = {reach(placement.inverseRows[0]), reach(placement.inverseRows[1]), reach(placement.inverseRows[2])};

        ForEachIn(*placement.mesh, centre - extent, centre + extent, [&](const CollisionMesh::Triangle& triangle) {
            visit(CollisionMesh::Triangle{placement.ToWorld(triangle.a), placement.ToWorld(triangle.b), placement.ToWorld(triangle.c)});
        });
    }

    // False for one too thin to face anywhere.
    bool FaceNormal(const CollisionMesh::Triangle& triangle, Vector3& normal) {
        const Vector3 cross = Cross(triangle.b - triangle.a, triangle.c - triangle.a);
        const float lengthSq = Vector3Math::LengthSquared(cross);
        if (!(lengthSq > 1e-16f)) return false;
        normal = cross * (1.0f / std::sqrt(lengthSq));
        return true;
    }

    // The point of the triangle nearest to `p` (Ericson, Real-Time Collision
    // Detection 5.1.5).
    Vector3 ClosestOnTriangle(const Vector3& p, const CollisionMesh::Triangle& t) {
        const Vector3 ab = t.b - t.a, ac = t.c - t.a, ap = p - t.a;
        const float d1 = Dot(ab, ap), d2 = Dot(ac, ap);
        if (d1 <= 0.0f && d2 <= 0.0f) return t.a;

        const Vector3 bp = p - t.b;
        const float d3 = Dot(ab, bp), d4 = Dot(ac, bp);
        if (d3 >= 0.0f && d4 <= d3) return t.b;

        const float vc = d1 * d4 - d3 * d2;
        if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return t.a + ab * (d1 / (d1 - d3));

        const Vector3 cp = p - t.c;
        const float d5 = Dot(ab, cp), d6 = Dot(ac, cp);
        if (d6 >= 0.0f && d5 <= d6) return t.c;

        const float vb = d5 * d2 - d1 * d6;
        if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return t.a + ac * (d2 / (d2 - d6));

        const float va = d3 * d6 - d5 * d4;
        if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f) return t.b + (t.c - t.b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));

        const float scale = 1.0f / (va + vb + vc);
        return t.a + ab * (vb * scale) + ac * (vc * scale);
    }

    // The nearest points of the upright line from (x, low, z) to (x, high, z)
    // and the edge a-b.
    void ClosestUprightEdge(const Vector3& bottom, const float height, const Vector3& a, const Vector3& b, Vector3& onLine, Vector3& onEdge) {
        const Vector3 edge = b - a;
        const Vector3 toBottom = bottom - a;
        const float edgeSq = Dot(edge, edge);
        const float flatSq = edge.x * edge.x + edge.z * edge.z;

        float t = 0.0f; // along the edge
        if (flatSq > 1e-12f) t = std::clamp((toBottom.x * edge.x + toBottom.z * edge.z) / flatSq, 0.0f, 1.0f);
        else if (edgeSq > 1e-12f) t = std::clamp((toBottom.y + height * 0.5f) / edge.y, 0.0f, 1.0f);

        // Clamped to the line's ends, then the edge's point for that height.
        float up = std::clamp(a.y + edge.y * t - bottom.y, 0.0f, height);
        if (edgeSq > 1e-12f) t = std::clamp((Dot(toBottom, edge) + edge.y * up) / edgeSq, 0.0f, 1.0f);
        up = std::clamp(a.y + edge.y * t - bottom.y, 0.0f, height);

        onLine = {bottom.x, bottom.y + up, bottom.z};
        onEdge = a + edge * t;
    }

    bool CapsuleContact(const CollisionMeshes::Shape& body, const CollisionMesh::Triangle& triangle, const Vector3& face, const float margin,
                        CollisionMeshes::Contact& contact) {
        const Vector3 bottom = {body.base.x, body.base.y + body.radius, body.base.z};
        const float height = std::max(0.0f, body.height - body.radius * 2.0f);
        const Vector3 top = {bottom.x, bottom.y + height, bottom.z};

        // Out on the side its middle is on.
        const Vector3 middle = {bottom.x, bottom.y + height * 0.5f, bottom.z};
        const Vector3 out = Dot(middle - triangle.a, face) >= 0.0f ? face : -face;
        const float bottomAway = Dot(bottom - triangle.a, out);
        const float topAway = Dot(top - triangle.a, out);

        // All of it on one side, too far from even the triangle's plane.
        if (std::min(bottomAway, topAway) >= body.radius + margin) return false;

        const auto through = [&](const Vector3& at) {
            contact.normal = out;
            contact.point = at;
            contact.depth = body.radius - std::min(bottomAway, topAway);
        };

        // Its middle line goes through the triangle.
        if ((bottomAway < 0.0f) != (topAway < 0.0f)) {
            const Vector3 at = bottom + (top - bottom) * (bottomAway / (bottomAway - topAway));
            if (Vector3Math::LengthSquared(ClosestOnTriangle(at, triangle) - at) < 1e-8f) {
                through(at);
                return true;
            }
        }

        Vector3 onLine = bottom, onTriangle = ClosestOnTriangle(bottom, triangle);
        float best = Vector3Math::LengthSquared(onLine - onTriangle);

        const auto consider = [&](const Vector3& line, const Vector3& point) {
            const float distanceSq = Vector3Math::LengthSquared(line - point);
            if (distanceSq >= best) return;
            best = distanceSq;
            onLine = line;
            onTriangle = point;
        };

        if (height > 0.0f) {
            consider(top, ClosestOnTriangle(top, triangle));
            const std::pair<const Vector3&, const Vector3&> sides[3] = {{triangle.a, triangle.b}, {triangle.b, triangle.c}, {triangle.c, triangle.a}};
            for (const auto& [a, b] : sides) {
                Vector3 line, point;
                ClosestUprightEdge(bottom, height, a, b, line, point);
                consider(line, point);
            }
        }

        const float distance = std::sqrt(best);
        if (distance >= body.radius + margin) return false;

        if (distance < 1e-4f) {
            through(onTriangle);
            return true;
        }

        contact.normal = (onLine - onTriangle) * (1.0f / distance);
        contact.point = onTriangle;
        contact.depth = body.radius - distance;
        return true;
    }

    // Separated along the box's sides, the triangle's face, or a pair of
    // their edges, whichever is shallowest.
    bool BoxContact(const CollisionMeshes::Shape& body, const CollisionMesh::Triangle& triangle, const Vector3& face, const float margin,
                    CollisionMeshes::Contact& contact) {
        const Vector3 half = {body.halfX, body.height * 0.5f, body.halfZ};
        const Vector3 centre = {body.base.x, body.base.y + half.y, body.base.z};
        const Vector3 corners[3] = {triangle.a - centre, triangle.b - centre, triangle.c - centre};

        float bestDepth = std::numeric_limits<float>::max();
        Vector3 bestNormal;

        // False when there's room between them along `axis` (unit length).
        const auto test = [&](const Vector3& axis, float& depth, Vector3& normal) {
            const float reach = half.x * std::abs(axis.x) + half.y * std::abs(axis.y) + half.z * std::abs(axis.z);
            const float p0 = Dot(corners[0], axis), p1 = Dot(corners[1], axis), p2 = Dot(corners[2], axis);
            const float forwards = std::max({p0, p1, p2}) + reach;  // to clear it moving along the axis
            const float backwards = reach - std::min({p0, p1, p2}); // and against it
            depth = std::min(forwards, backwards);
            normal = forwards <= backwards ? axis : -axis;
            return depth > -margin;
        };

        float faceDepth;
        Vector3 faceNormal;
        if (!test(face, faceDepth, faceNormal)) return false;

        const auto take = [&](const Vector3& axis) {
            float depth;
            Vector3 normal;
            if (!test(axis, depth, normal)) return false;
            if (depth < bestDepth) {
                bestDepth = depth;
                bestNormal = normal;
            }
            return true;
        };

        const Vector3 sides[3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
        for (const Vector3& side : sides)
            if (!take(side)) return false;

        const Vector3 edges[3] = {triangle.b - triangle.a, triangle.c - triangle.b, triangle.a - triangle.c};
        for (const Vector3& side : sides)
            for (const Vector3& edge : edges) {
                const Vector3 axis = Cross(side, edge);
                const float lengthSq = Vector3Math::LengthSquared(axis);
                if (lengthSq < 1e-8f) continue;
                if (!take(axis * (1.0f / std::sqrt(lengthSq)))) return false;
            }

        // The face unless it's clearly deeper: a box sliding over a flat floor
        // would otherwise catch on the edge between two of its triangles.
        constexpr float FACE_PREFERENCE = 1.0f;
        if (faceDepth <= bestDepth + FACE_PREFERENCE) {
            bestDepth = faceDepth;
            bestNormal = faceNormal;
        }

        contact.normal = bestNormal;
        contact.depth = bestDepth;
        contact.point = ClosestOnTriangle(centre, triangle);
        return true;
    }

    // A detailed model has hundreds of tiny triangles against a body, and the
    // deepest one pushing some way stands for all that push about the same
    // way. Sorted, the deepest first, before and after.
    void MergeContacts(std::vector<CollisionMeshes::Contact>& contacts) {
        constexpr float SAME_WAY = 0.97f; // within 14 degrees
        constexpr float SAME_FACE = 0.1f; // a step's side and its top stay apart

        std::size_t kept = 0;
        for (std::size_t i = 0; i < contacts.size(); ++i) {
            const CollisionMeshes::Contact contact = contacts[i];
            const bool merged = std::any_of(contacts.begin(), contacts.begin() + static_cast<std::ptrdiff_t>(kept), [&](const CollisionMeshes::Contact& other) {
                return Dot(contact.normal, other.normal) > SAME_WAY && std::abs(contact.faceY - other.faceY) < SAME_FACE;
            });
            if (!merged) contacts[kept++] = contact;
        }
        contacts.resize(kept);
    }

    // Every contact of a round body that MergeContacts would keep. A detailed
    // model has thousands of triangles within reach of one, so whatever can
    // only push about the same way as a contact it already has, and no
    // deeper, is left out without looking at its triangles.
    void FindRoundContacts(const MeshPlacement& placement, const CollisionMeshes::Shape& body, const float margin,
                           std::vector<CollisionMeshes::Contact>& contacts) {
        const float reach = body.radius + margin;
        const float lowCentre = body.base.y + body.radius;
        const float highCentre = std::max(lowCentre, body.base.y + body.height - body.radius);

        // How far a box in the world is from the body's middle line.
        const auto gapTo = [&](const Vector3& centre, const Vector3& half) {
            const float x = std::max(0.0f, std::abs(centre.x - body.base.x) - half.x);
            const float y = std::max({0.0f, centre.y - half.y - highCentre, lowCentre - centre.y - half.y});
            const float z = std::max(0.0f, std::abs(centre.z - body.base.z) - half.z);
            return std::sqrt(x * x + y * y + z * z);
        };

        // The way out from a point is towards the nearest point of the middle
        // line, and between two points it changes by no more than they are
        // apart: that bounds which way anything in the box can push.
        const auto covered = [&](const Vector3& centre, const Vector3& half, const float gap) {
            const Vector3 out = {body.base.x - centre.x, std::clamp(centre.y, lowCentre, highCentre) - centre.y, body.base.z - centre.z};
            const float distanceSq = Vector3Math::LengthSquared(out);
            const float ballSq = Vector3Math::LengthSquared(half);
            constexpr float SIN_LIMIT = 0.12f; // 7 of the 14 degrees merging allows
            constexpr float COS_LIMIT = 0.9926f;
            if (ballSq > distanceSq * SIN_LIMIT * SIN_LIMIT) return false;

            const float inverse = 1.0f / std::sqrt(distanceSq);
            const float deepest = body.radius - gap;
            return std::ranges::any_of(contacts, [&](const CollisionMeshes::Contact& contact) {
                // One on a gentle face doesn't stand for a step's side.
                return contact.depth >= deepest - 1e-3f && contact.faceY < 0.5f && Dot(contact.normal, out) * inverse > COS_LIMIT;
            });
        };

        const CollisionMesh& mesh = *placement.mesh;
        const auto boxOf = [&](const CollisionMesh::Node& node, Vector3& centre, Vector3& half) {
            const Vector3 h = (node.max - node.min) * 0.5f;
            centre = placement.ToWorld((node.min + node.max) * 0.5f);
            const Vector3 (&c)[3] = placement.columns;
            half = {std::abs(c[0].x) * h.x + std::abs(c[1].x) * h.y + std::abs(c[2].x) * h.z,
                    std::abs(c[0].y) * h.x + std::abs(c[1].y) * h.y + std::abs(c[2].y) * h.z,
                    std::abs(c[0].z) * h.x + std::abs(c[1].z) * h.y + std::abs(c[2].z) * h.z};
        };

        struct Entry {
            std::uint32_t node;
            float gap;
            Vector3 centre, half;
        };
        const auto entryFor = [&](const std::uint32_t index) {
            Entry entry{index, 0.0f, {}, {}};
            boxOf(mesh.nodes[index], entry.centre, entry.half);
            entry.gap = gapTo(entry.centre, entry.half);
            return entry;
        };

        std::array<Entry, 64> stack;
        std::size_t size = 0;
        stack[size++] = entryFor(0);

        while (size > 0) {
            const Entry entry = stack[--size];
            if (entry.gap >= reach || covered(entry.centre, entry.half, entry.gap)) continue;

            const CollisionMesh::Node& node = mesh.nodes[entry.node];
            if (node.count == 0) {
                // The nearer half first: the deeper the first contacts are,
                // the more they rule out.
                const Entry left = entryFor(entry.node + 1), right = entryFor(node.right);
                const bool leftFirst = left.gap <= right.gap;
                stack[size++] = leftFirst ? right : left;
                stack[size++] = leftFirst ? left : right;
                continue;
            }

            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
                const CollisionMesh::Triangle& local = mesh.triangles[i];
                const CollisionMesh::Triangle triangle{placement.ToWorld(local.a), placement.ToWorld(local.b), placement.ToWorld(local.c)};
                const Vector3 low = Min(triangle.a, Min(triangle.b, triangle.c)), high = Max(triangle.a, Max(triangle.b, triangle.c));
                const Vector3 centre = (low + high) * 0.5f, half = (high - low) * 0.5f;
                const float gap = gapTo(centre, half);
                if (gap >= reach || covered(centre, half, gap)) continue;

                Vector3 face;
                CollisionMeshes::Contact contact;
                if (!FaceNormal(triangle, face) || !CapsuleContact(body, triangle, face, margin, contact)) continue;
                contact.faceY = std::abs(face.y);

                // Deeper than one that pushes the same way: takes its place.
                const auto same = std::ranges::find_if(contacts, [&](const CollisionMeshes::Contact& other) {
                    return contact.depth >= other.depth && std::abs(contact.faceY - other.faceY) < 0.1f && Dot(contact.normal, other.normal) > 0.999f;
                });
                if (same != contacts.end()) *same = contact;
                else contacts.push_back(contact);
            }
        }
    }

    // Möller-Trumbore, both sides. The distance along the ray.
    std::optional<float> RayTriangle(const Vector3& origin, const Vector3& direction, const CollisionMesh::Triangle& triangle) {
        const Vector3 ab = triangle.b - triangle.a, ac = triangle.c - triangle.a;
        const Vector3 p = Cross(direction, ac);
        const float determinant = Dot(ab, p);
        if (std::abs(determinant) < 1e-12f) return std::nullopt;

        // A hair over the edges, so nothing gets through between two triangles.
        constexpr float SLACK = 1e-5f;
        const float inverse = 1.0f / determinant;
        const Vector3 s = origin - triangle.a;
        const float u = Dot(s, p) * inverse;
        if (u < -SLACK || u > 1.0f + SLACK) return std::nullopt;
        const Vector3 q = Cross(s, ab);
        const float v = Dot(direction, q) * inverse;
        if (v < -SLACK || u + v > 1.0f + SLACK) return std::nullopt;
        return Dot(ac, q) * inverse;
    }

    bool RayTouchesBox(const Vector3& origin, const Vector3& inverse, const Vector3& low, const Vector3& high, const float length) {
        float enter = 0.0f, leave = length;
        for (int axis = 0; axis < 3; ++axis) {
            const float o = Axis(origin, axis), i = Axis(inverse, axis);
            if (std::isinf(i)) {
                if (o < Axis(low, axis) || o > Axis(high, axis)) return false;
                continue;
            }
            float t0 = (Axis(low, axis) - o) * i, t1 = (Axis(high, axis) - o) * i;
            if (t0 > t1) std::swap(t0, t1);
            enter = std::max(enter, t0);
            leave = std::min(leave, t1);
        }
        return enter <= leave + 1e-5f;
    }

    // Cuts a flat shape down to where Dot(point, normal) <= limit.
    using Polygon = std::vector<Vector3>;
    void Clip(Polygon& polygon, const Vector3& normal, const float limit) {
        thread_local Polygon kept;
        kept.clear();
        for (std::size_t i = 0; i < polygon.size(); ++i) {
            const Vector3& from = polygon[i];
            const Vector3& to = polygon[(i + 1) % polygon.size()];
            const float fromOver = Dot(from, normal) - limit, toOver = Dot(to, normal) - limit;
            if (fromOver <= 0.0f) kept.push_back(from);
            if ((fromOver < 0.0f && toOver > 0.0f) || (fromOver > 0.0f && toOver < 0.0f))
                kept.push_back(from + (to - from) * (fromOver / (fromOver - toOver)));
        }
        polygon.swap(kept);
    }

    void BuildEdges(CollisionMesh& mesh) {
        // By position: models repeat a vertex wherever its normal or texture changes.
        using Key = std::array<int, 3>;
        const auto keyOf = [](const Vector3& v) {
            return Key{static_cast<int>(std::lround(v.x * 1e5f)), static_cast<int>(std::lround(v.y * 1e5f)), static_cast<int>(std::lround(v.z * 1e5f))};
        };

        struct Sides {
            CollisionMesh::Edge edge;
            Vector3 face;
            int count = 0;
            bool bent = false;
        };
        std::map<std::pair<Key, Key>, Sides> found;

        for (const CollisionMesh::Triangle& triangle : mesh.triangles) {
            Vector3 face;
            if (!FaceNormal(triangle, face)) continue;
            const std::pair<const Vector3&, const Vector3&> sides[3] = {{triangle.a, triangle.b}, {triangle.b, triangle.c}, {triangle.c, triangle.a}};
            for (const auto& [a, b] : sides) {
                Key first = keyOf(a), second = keyOf(b);
                if (first == second) continue;
                if (second < first) std::swap(first, second);

                Sides& entry = found[{first, second}];
                if (entry.count++ == 0) {
                    entry.edge = {a, b};
                    entry.face = face;
                }
                else if (std::abs(Dot(entry.face, face)) < 0.999f) entry.bent = true;
            }
        }

        mesh.edges.clear();
        for (const auto& [key, sides] : found)
            if (sides.bent || sides.count != 2) mesh.edges.push_back(sides.edge);
    }

    std::shared_ptr<const CollisionMesh> FromModel(const ModelLoader::ModelData& model) {
        auto mesh = std::make_shared<CollisionMesh>();
        mesh->fitScale = model.rig.normalization.m[0][0];
        mesh->fitOffset = {model.rig.normalization.m[0][3], model.rig.normalization.m[1][3], model.rig.normalization.m[2][3]};

        // Meshes with bones are placed by them, at rest.
        const ModelPose rest = model.rig.Place(model.rig.RestPose());

        std::vector<Vector3> points;
        for (std::size_t part = 0; part < model.draws.size(); ++part) {
            const ModelLoader::ModelMesh& source = model.meshes[model.draws[part].meshIndex];
            const int firstBone = part < rest.parts.size() ? rest.parts[part].firstBone : -1;

            ModelBone whole;
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 4; ++column) whole.rows[row][column] = model.draws[part].localTransform.m[row][column];

            points.clear();
            for (std::size_t v = 0; v < source.vertices.size(); ++v) {
                const float* p = source.vertices[v].position;
                const ModelBone placed = firstBone >= 0 && v < source.skin.size() ? BlendBones(rest.bones.data() + firstBone, source.skin[v]) : whole;
                const auto at = [&](const int axis) {
                    const float* row = placed.rows[axis];
                    return row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3];
                };
                points.emplace_back(at(0), at(1), at(2));
            }

            for (std::size_t i = 0; i + 2 < source.indices.size(); i += 3)
                mesh->triangles.push_back({points[source.indices[i]], points[source.indices[i + 1]], points[source.indices[i + 2]]});
        }

        mesh->Build();
        mesh->fullCount = mesh->triangles.size();
        return mesh;
    }

    // The mesh with about `percent` of its triangles left out.
    std::shared_ptr<const CollisionMesh> Simplified(const CollisionMesh& full, const int percent) {
        ZoneScopedN("Simplify collision mesh");

        // Corners in the same place are one: a model repeats a vertex wherever
        // its normal or texture changes, and the shape would come apart there.
        struct KeyHash {
            std::size_t operator()(const std::array<int, 3>& key) const {
                return static_cast<std::size_t>(key[0]) * 73856093u ^ static_cast<std::size_t>(key[1]) * 19349663u ^
                       static_cast<std::size_t>(key[2]) * 83492791u;
            }
        };
        std::unordered_map<std::array<int, 3>, unsigned int, KeyHash> found;
        std::vector<Vector3> points;
        std::vector<unsigned int> indices;
        found.reserve(full.triangles.size());
        indices.reserve(full.triangles.size() * 3);

        const auto indexOf = [&](const Vector3& v) {
            const std::array<int, 3> key = {static_cast<int>(std::lround(v.x * 1e5f)), static_cast<int>(std::lround(v.y * 1e5f)),
                                            static_cast<int>(std::lround(v.z * 1e5f))};
            const auto [it, added] = found.try_emplace(key, static_cast<unsigned int>(points.size()));
            if (added) points.push_back(v);
            return it->second;
        };

        for (const CollisionMesh::Triangle& triangle : full.triangles) {
            const unsigned int a = indexOf(triangle.a), b = indexOf(triangle.b), c = indexOf(triangle.c);
            if (a != b && b != c && c != a) indices.insert(indices.end(), {a, b, c});
        }

        // Any error is fine, the user picks how far to go. Pieces too small
        // to matter by then go whole. A box's worth always stays.
        const std::size_t target = std::max<std::size_t>(12, full.triangles.size() * static_cast<std::size_t>(100 - percent) / 100) * 3;
        std::vector<unsigned int> kept(indices.size());
        const auto simplify = [&](const unsigned int options) {
            return meshopt_simplify(kept.data(), indices.data(), indices.size(), &points[0].x, points.size(), sizeof(Vector3),
                                    std::min(target, indices.size()), FLT_MAX, options);
        };
        // In a model made of a few simple pieces, every piece can be too
        // small: then they all stay.
        std::size_t left = simplify(meshopt_SimplifyPrune);
        if (left < std::min(target, indices.size()) * 3 / 4) left = simplify(0);
        kept.resize(left);

        auto mesh = std::make_shared<CollisionMesh>();
        mesh->fitScale = full.fitScale;
        mesh->fitOffset = full.fitOffset;
        mesh->fullCount = full.fullCount;
        mesh->triangles.reserve(kept.size() / 3);
        for (std::size_t i = 0; i + 2 < kept.size(); i += 3)
            mesh->triangles.push_back({points[kept[i]], points[kept[i + 1]], points[kept[i + 2]]});
        mesh->Build();
        return mesh;
    }

    struct LoadedMesh {
        std::shared_ptr<const CollisionMesh> mesh; // nullptr = failed
        std::string error;
        fs::file_time_type writeTime{};
        std::map<int, std::shared_ptr<const CollisionMesh>> simplified; // by percent

        // The one being made in the background, and the last one that was.
        std::future<std::shared_ptr<const CollisionMesh>> making;
        int makingPercent = 0;
        std::shared_ptr<const CollisionMesh> latest;

        // Without `wait` it's made in the background, and until then it's the
        // last one made, or the exact shape: the editor's slider goes through
        // many while it's dragged.
        std::shared_ptr<const CollisionMesh> At(const int percent, const bool wait) {
            if (percent <= 0 || mesh == nullptr) return mesh;

            const auto done = [&] { return making.valid() && (wait || making.wait_for(std::chrono::seconds(0)) == std::future_status::ready); };
            if (done()) Keep(makingPercent, making.get());
            if (const auto it = simplified.find(percent); it != simplified.end()) return it->second;

            if (wait) return Keep(percent, Simplified(*mesh, percent));

            if (!making.valid()) {
                makingPercent = percent;
                making = std::async(std::launch::async, [full = mesh, percent] { return Simplified(*full, percent); });
            }
            return latest != nullptr ? latest : mesh;
        }

    private:
        std::shared_ptr<const CollisionMesh> Keep(const int percent, std::shared_ptr<const CollisionMesh> made) {
            if (made->triangles.empty()) made = mesh;
            latest = nullptr;
            // Only the ones in use stay.
            std::erase_if(simplified, [](const auto& entry) { return entry.second.use_count() == 1; });
            simplified[percent] = made;
            latest = made;
            return made;
        }
    };

    // By model reference, for the project whose Assets folder is `cacheRoot`.
    std::unordered_map<std::string, LoadedMesh> cache;
    fs::path cacheRoot;

    fs::file_time_type WriteTime(const std::string& fileName) {
        std::error_code error; // in a packed game there's no time: always the same
        const fs::file_time_type time = fs::last_write_time(ModelLoader::ResolveModelPath(fileName), error);
        return error ? fs::file_time_type{} : time;
    }

    void FollowProject() {
        if (fs::path root = ModelLoader::ResolveModelPath(""); root != cacheRoot) {
            cache.clear();
            cacheRoot = std::move(root);
        }
    }

    // nullptr while it's being read.
    LoadedMesh* Find(const std::string& fileName, const bool wait) {
        if (const auto it = cache.find(fileName); it != cache.end()) return &it->second;

        const fs::file_time_type writeTime = WriteTime(fileName);
        std::optional<ModelCache::Result> result;
        if (wait) result = ModelCache::Get(fileName);
        else result = ModelCache::Find(fileName);
        if (!result.has_value()) return nullptr;

        LoadedMesh loaded;
        loaded.writeTime = writeTime;
        loaded.error = result->error;
        if (result->model != nullptr) {
            ZoneScopedN("Build collision mesh");
            loaded.mesh = FromModel(*result->model);
            if (loaded.mesh->triangles.empty()) {
                loaded.mesh = nullptr;
                loaded.error = "it has no triangles";
            }
        }
        if (loaded.mesh == nullptr) spdlog::error("The shape of model '{}' can't be used: {}", fileName, loaded.error);
        return &cache.emplace(fileName, std::move(loaded)).first->second;
    }

    const ComponentModel* ModelOf(const Level& level, const ID ownerID) {
        for (const ComponentInstanceID id : level.models.InstancesOf(ownerID))
            if (const ComponentModel* model = level.models.GetInstance(id); model != nullptr && !model->fileName.empty()) return model;
        return nullptr;
    }

    // Turns and sizes a placement, its origin aside.
    void SetAxes(MeshPlacement& placement, const Quaternion& rotation, const Vector3& size) {
        const Vector3 axes[3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
        for (int i = 0; i < 3; ++i) {
            const Vector3 turned = QuaternionMath::Rotate(rotation, axes[i]);
            placement.columns[i] = turned * Axis(size, i);
            placement.inverseRows[i] = turned * (1.0f / Axis(size, i));
        }
    }

    // The upright box around a placement whose mesh reaches from `low` to `high`.
    void SetBounds(MeshPlacement& placement, const Vector3& low, const Vector3& high) {
        const Vector3 centre = placement.ToWorld((low + high) * 0.5f);
        const Vector3 half = (high - low) * 0.5f;
        const auto reach = [&](const int axis) {
            return std::abs(Axis(placement.columns[0], axis)) * half.x + std::abs(Axis(placement.columns[1], axis)) * half.y +
                   std::abs(Axis(placement.columns[2], axis)) * half.z;
        };
        const Vector3 extent = {reach(0), reach(1), reach(2)};
        placement.min = centre - extent;
        placement.max = centre + extent;
    }

    // The upright box around a body.
    void BoundsOf(const CollisionMeshes::Shape& body, const float margin, Vector3& low, Vector3& high) {
        const float reachX = (body.isBox ? body.halfX : body.radius) + margin;
        const float reachZ = (body.isBox ? body.halfZ : body.radius) + margin;
        low = {body.base.x - reachX, body.base.y - margin, body.base.z - reachZ};
        high = {body.base.x + reachX, body.base.y + body.height + margin, body.base.z + reachZ};
    }
}

void CollisionMesh::Build() {
    std::erase_if(triangles, [](const Triangle& triangle) {
        Vector3 normal;
        return !FaceNormal(triangle, normal);
    });

    nodes.clear();
    edges.clear();
    if (triangles.empty()) return;

    BuildNode(*this, 0, static_cast<std::uint32_t>(triangles.size()));
    BuildEdges(*this);
}

Vector3 MeshPlacement::ToWorld(const Vector3& point) const {
    return origin + columns[0] * point.x + columns[1] * point.y + columns[2] * point.z;
}

Vector3 MeshPlacement::ToLocal(const Vector3& point) const {
    const Vector3 from = point - origin;
    return {Dot(inverseRows[0], from), Dot(inverseRows[1], from), Dot(inverseRows[2], from)};
}

namespace CollisionMeshes {
    const std::string& FileOf(const Level& level, const ComponentCollider& collider) {
        static const std::string NONE;
        if (!collider.meshFile.empty()) return collider.meshFile;
        const ComponentModel* model = ModelOf(level, collider.ownerID);
        return model != nullptr ? model->fileName : NONE;
    }

    void Resolve(Level& level, const bool wait) {
        bool followed = false;

        // Read side by side; the loop below then waits for each.
        const auto resolve = [&](const bool ask) {
            for (ComponentCollider& collider : level.colliders.components) {
                if (collider.type != COLLIDERTYPE_MESH) {
                    collider.mesh = nullptr;
                    continue;
                }

                if (!followed) {
                    FollowProject();
                    followed = true;
                }

                const ComponentModel* model = ModelOf(level, collider.ownerID);
                const std::string& file = !collider.meshFile.empty() || model == nullptr ? collider.meshFile : model->fileName;

                collider.meshOffset = model != nullptr ? model->offset : Vector3{0.0f, 0.0f, 0.0f};
                collider.meshFitScale = 1.0f;
                collider.meshFitOffset = {0.0f, 0.0f, 0.0f};

                LoadedMesh* loaded = file.empty() ? nullptr : Find(file, ask);
                collider.mesh = loaded != nullptr ? loaded->At(std::clamp(collider.simplify, 0, ComponentCollider::MAX_SIMPLIFY), ask) : nullptr;

                // A simpler version of the visible model, made around it: each
                // was fitted in the 1-unit box by its own size, so go through
                // the files' own units to have one sit where it does there.
                if (collider.mesh == nullptr || model == nullptr || model->fileName == file) continue;
                const LoadedMesh* shown = Find(model->fileName, ask);
                if (shown == nullptr || shown->mesh == nullptr || !(collider.mesh->fitScale > 0.0f)) continue;
                collider.meshFitScale = shown->mesh->fitScale / collider.mesh->fitScale;
                collider.meshFitOffset = shown->mesh->fitOffset - collider.mesh->fitOffset * collider.meshFitScale;
            }
        };

        if (wait) resolve(false);
        resolve(wait);
    }

    void ForgetChanged() {
        FollowProject();
        std::erase_if(cache, [](const auto& entry) { return entry.second.mesh == nullptr || entry.second.writeTime != WriteTime(entry.first); });
    }

    Status StatusOf(const std::string& fileName, std::string* error) {
        FollowProject();
        const LoadedMesh* loaded = Find(fileName, false);
        if (loaded == nullptr) return Status::Loading;
        if (loaded->mesh != nullptr) return Status::Ready;
        if (error != nullptr) *error = loaded->error;
        return Status::Failed;
    }

    MeshPlacement Place(const ComponentTransform& transform, const ComponentCollider& collider) {
        MeshPlacement placement;
        if (collider.type != COLLIDERTYPE_MESH || collider.mesh == nullptr || collider.mesh->nodes.empty()) return placement;

        // As the renderer places the Model, moved by the collider's own offset.
        const float size[3] = {transform.scale.x * MODEL_BASE_SIZE, transform.scale.y * collider.heightScale * MODEL_BASE_SIZE,
                               transform.scale.z * MODEL_BASE_SIZE};
        for (const float side : size)
            if (std::abs(side) < Constants::Epsilon) return placement;

        const Vector3 offset = {
            collider.meshOffset.x + collider.offset.x * transform.scale.x + collider.meshFitOffset.x * size[0],
            collider.meshOffset.y + collider.offset.y * transform.scale.y * collider.heightScale + collider.meshFitOffset.y * size[1],
            collider.meshOffset.z + collider.offset.z * transform.scale.z + collider.meshFitOffset.z * size[2]
        };
        placement.origin = transform.LocalToWorld(offset);

        SetAxes(placement, transform.rotation, Vector3{size[0], size[1], size[2]} * collider.meshFitScale);

        const CollisionMesh::Node& whole = collider.mesh->nodes.front();
        SetBounds(placement, whole.min, whole.max);
        placement.mesh = collider.mesh.get();
        return placement;
    }

    MeshPlacement PlaceModel(const ComponentTransform& transform, const ComponentModel& model) {
        // As the renderer does (BuildModelInstance).
        MeshPlacement placement;
        placement.origin = transform.LocalToWorld(model.offset);
        SetAxes(placement, transform.rotation, transform.scale * MODEL_BASE_SIZE);
        // The 1-unit box ModelLoader fits it in, with room for rounding.
        constexpr float SLACK = 1e-3f;
        SetBounds(placement, {-0.5f - SLACK, -SLACK, -0.5f - SLACK}, {0.5f + SLACK, 1.0f + SLACK, 0.5f + SLACK});
        return placement;
    }

    bool ReadShape(MeshPlacement& placement, const ComponentModel& model, const bool wait) {
        placement.mesh = nullptr;
        // Scaled to nothing: no way back into the mesh's space.
        for (const Vector3& column : placement.columns)
            if (Dot(column, column) < Constants::Epsilon * Constants::Epsilon) return false;

        FollowProject();
        const LoadedMesh* loaded = Find(model.fileName, wait);
        if (loaded == nullptr || loaded->mesh == nullptr) return false;

        const CollisionMesh::Node& whole = loaded->mesh->nodes.front();
        SetBounds(placement, whole.min, whole.max);
        placement.mesh = loaded->mesh.get();
        return true;
    }

    void FindContacts(const MeshPlacement& mesh, const Shape& body, const float margin, std::vector<Contact>& contacts) {
        contacts.clear();
        if (mesh.mesh == nullptr || mesh.mesh->nodes.empty()) return;

        if (body.isBox) {
            Vector3 low, high;
            BoundsOf(body, margin, low, high);

            ForEachNear(mesh, low, high, [&](const CollisionMesh::Triangle& triangle) {
                Vector3 face;
                Contact contact;
                if (!FaceNormal(triangle, face) || !BoxContact(body, triangle, face, margin, contact)) return;
                contact.faceY = std::abs(face.y);
                contacts.push_back(contact);
            });
        }
        else FindRoundContacts(mesh, body, margin, contacts);

        std::ranges::sort(contacts, [](const Contact& a, const Contact& b) { return a.depth > b.depth; });
        MergeContacts(contacts);
    }

    bool FindDeepest(const MeshPlacement& mesh, const Shape& body, Contact& contact) {
        thread_local std::vector<Contact> contacts;
        FindContacts(mesh, body, 0.0f, contacts);
        if (contacts.empty() || contacts.front().depth <= Constants::Epsilon) return false;
        contact = contacts.front();
        return true;
    }

    bool Contains(const MeshPlacement& mesh, const Vector3& point) {
        if (mesh.mesh == nullptr || !BoxesTouch(point, point, mesh.min, mesh.max)) return false;

        // Out of a closed mesh a line goes through an odd number of faces.
        // Slightly tilted, so it doesn't run along edges lined up with the
        // axes, and each face counts once.
        const Vector3 direction = Vector3Math::Normalized({0.0137f, 1.0f, 0.0091f});
        const float length = (mesh.max.y - point.y) / direction.y + 1.0f;
        const Vector3 end = point + direction * length;

        std::vector<float> crossings;
        ForEachNear(mesh, Min(point, end), Max(point, end), [&](const CollisionMesh::Triangle& triangle) {
            if (const std::optional<float> distance = RayTriangle(point, direction, triangle); distance.has_value() && *distance > 0.0f)
                crossings.push_back(*distance);
        });
        std::ranges::sort(crossings);

        // Two triangles sharing the edge it goes through are one crossing.
        int count = 0;
        float last = -1.0f;
        for (const float crossing : crossings) {
            if (crossing - last > 1e-3f) ++count;
            last = crossing;
        }
        return count % 2 == 1;
    }

    bool Overlaps(const MeshPlacement& mesh, const Shape& body) {
        Contact contact;
        return FindDeepest(mesh, body, contact) || Contains(mesh, {body.base.x, body.base.y + body.height * 0.5f, body.base.z});
    }

    std::optional<RayResult> Raycast(const MeshPlacement& mesh, const Vector3& origin, const Vector3& direction, const float length) {
        return Raycast(mesh, origin, direction, length, ModelCulling::NONE);
    }

    std::optional<RayResult> Raycast(const MeshPlacement& mesh, const Vector3& origin, const Vector3& direction, const float length,
                                     const ModelCulling culling) {
        if (mesh.mesh == nullptr || !(length >= 0.0f) || culling == ModelCulling::BOTH) return std::nullopt;

        // Mirrored by a negative scale, a model shows its other side: the
        // renderer goes by the corners' order on screen.
        const bool mirrored = Dot(Cross(mesh.columns[0], mesh.columns[1]), mesh.columns[2]) < 0.0f;

        // In the mesh's space, where the direction isn't unit length any more
        // but distances along it stay the world's.
        const Vector3 from = mesh.ToLocal(origin);
        const Vector3 along = {Dot(mesh.inverseRows[0], direction), Dot(mesh.inverseRows[1], direction), Dot(mesh.inverseRows[2], direction)};
        const Vector3 inverse = {1.0f / along.x, 1.0f / along.y, 1.0f / along.z};

        const std::vector<CollisionMesh::Node>& nodes = mesh.mesh->nodes;
        float nearest = length;
        const CollisionMesh::Triangle* hit = nullptr;

        std::array<std::uint32_t, 64> stack;
        std::size_t size = 0;
        stack[size++] = 0;
        while (size > 0) {
            const std::uint32_t index = stack[--size];
            const CollisionMesh::Node& node = nodes[index];
            if (!RayTouchesBox(from, inverse, node.min, node.max, nearest)) continue;

            if (node.count == 0) {
                stack[size++] = node.right;
                stack[size++] = index + 1;
                continue;
            }
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
                const std::optional<float> distance = RayTriangle(from, along, mesh.mesh->triangles[i]);
                if (!distance.has_value() || *distance < 0.0f || *distance > nearest) continue;
                if (culling != ModelCulling::NONE) {
                    const CollisionMesh::Triangle& triangle = mesh.mesh->triangles[i];
                    const bool fromFront = (Dot(along, Cross(triangle.b - triangle.a, triangle.c - triangle.a)) < 0.0f) != mirrored;
                    if (fromFront == (culling == ModelCulling::FRONTFACE)) continue;
                }
                nearest = *distance;
                hit = &mesh.mesh->triangles[i];
            }
        }
        if (hit == nullptr) return std::nullopt;

        RayResult result;
        result.distance = nearest;
        const CollisionMesh::Triangle world = {mesh.ToWorld(hit->a), mesh.ToWorld(hit->b), mesh.ToWorld(hit->c)};
        if (!FaceNormal(world, result.normal)) result.normal = -direction;
        else if (Dot(result.normal, direction) > 0.0f) result.normal = -result.normal;
        return result;
    }

    std::optional<float> FindStepTop(const MeshPlacement& mesh, const Shape& body, const Contact& contact, const float stepSize, const float minNormalY) {
        const float flat = std::sqrt(contact.normal.x * contact.normal.x + contact.normal.z * contact.normal.z);
        if (stepSize <= 0.0f || flat < 1e-3f) return std::nullopt;

        // From just in front of what it runs into to a little behind it. Not
        // further: ground that rises there isn't the step's.
        constexpr float IN_FRONT = 0.1f;
        constexpr float BEHIND = 1.0f;
        const Vector3 into = {-contact.normal.x / flat, 0.0f, -contact.normal.z / flat};
        const float at = Dot(into, contact.point);

        const float reachX = body.isBox ? body.halfX : body.radius;
        const float reachZ = body.isBox ? body.halfZ : body.radius;
        const float lowest = body.base.y + Constants::LargeEpsilon;
        const float highest = body.base.y + stepSize + Constants::LargeEpsilon;

        std::optional<float> top;
        thread_local Polygon polygon;

        ForEachNear(mesh, {body.base.x - reachX - BEHIND, lowest, body.base.z - reachZ - BEHIND},
                    {body.base.x + reachX + BEHIND, highest, body.base.z + reachZ + BEHIND}, [&](const CollisionMesh::Triangle& triangle) {
            Vector3 face;
            // All of it outside: almost every triangle of a detailed model.
            const float a = Dot(into, triangle.a), b = Dot(into, triangle.b), c = Dot(into, triangle.c);
            if (std::min({a, b, c}) > at + BEHIND || std::max({a, b, c}) < at - IN_FRONT) return;
            // Nor one that couldn't raise the step found so far.
            if (top.has_value() && std::max({triangle.a.y, triangle.b.y, triangle.c.y}) <= *top) return;
            if (!FaceNormal(triangle, face) || std::abs(face.y) < minNormalY) return;

            polygon.assign({triangle.a, triangle.b, triangle.c});
            Clip(polygon, into, at + BEHIND);
            Clip(polygon, -into, -(at - IN_FRONT));
            Clip(polygon, {1.0f, 0.0f, 0.0f}, body.base.x + reachX + BEHIND);
            Clip(polygon, {-1.0f, 0.0f, 0.0f}, -(body.base.x - reachX - BEHIND));
            Clip(polygon, {0.0f, 0.0f, 1.0f}, body.base.z + reachZ + BEHIND);
            Clip(polygon, {0.0f, 0.0f, -1.0f}, -(body.base.z - reachZ - BEHIND));
            Clip(polygon, {0.0f, 1.0f, 0.0f}, highest);

            for (const Vector3& point : polygon)
                if (point.y > lowest && (!top.has_value() || point.y > *top)) top = point.y;
        });
        return top;
    }

    void Slice(const MeshPlacement& mesh, const Vector3& origin, const Vector3& flatDirection, const float length, std::vector<SlicePiece>& pieces) {
        pieces.clear();
        if (mesh.mesh == nullptr) return;

        const Vector3 side = {-flatDirection.z, 0.0f, flatDirection.x};
        const Vector3 end = origin + flatDirection * length;
        const Vector3 low = {std::min(origin.x, end.x), mesh.min.y, std::min(origin.z, end.z)};
        const Vector3 high = {std::max(origin.x, end.x), mesh.max.y, std::max(origin.z, end.z)};

        ForEachNear(mesh, low, high, [&](const CollisionMesh::Triangle& triangle) {
            const Vector3 corners[3] = {triangle.a - origin, triangle.b - origin, triangle.c - origin};
            const float away[3] = {Dot(corners[0], side), Dot(corners[1], side), Dot(corners[2], side)};

            float distances[2], heights[2];
            int count = 0;
            for (int i = 0; i < 3 && count < 2; ++i) {
                const int next = (i + 1) % 3;
                if ((away[i] < 0.0f) == (away[next] < 0.0f)) continue;
                const Vector3 at = corners[i] + (corners[next] - corners[i]) * (away[i] / (away[i] - away[next]));
                distances[count] = Dot(at, flatDirection);
                heights[count++] = at.y;
            }
            if (count < 2) return;

            SlicePiece piece{distances[0], heights[0], distances[1], heights[1]};
            if (piece.fromDistance > piece.toDistance) piece = {piece.toDistance, piece.toHeight, piece.fromDistance, piece.fromHeight};
            if (piece.toDistance < 0.0f || piece.fromDistance > length) return;

            // Only the part in front, within reach.
            const SlicePiece full = piece;
            const auto heightAt = [&](const float distance) {
                const float span = full.toDistance - full.fromDistance;
                return span > 1e-6f ? full.fromHeight + (full.toHeight - full.fromHeight) * (distance - full.fromDistance) / span : full.fromHeight;
            };
            if (piece.fromDistance < 0.0f) {
                piece.fromDistance = 0.0f;
                piece.fromHeight = heightAt(0.0f);
            }
            if (piece.toDistance > length) {
                piece.toDistance = length;
                piece.toHeight = heightAt(length);
            }
            piece.fromHeight += origin.y;
            piece.toHeight += origin.y;
            pieces.push_back(piece);
        });
    }

    bool BlocksLine(const Level& level, const Vector3& from, const Vector3& to, const ID ignoredA, const ID ignoredB) {
        const Vector3 delta = to - from;
        const float length = Vector3Math::Length(delta);
        if (length < Constants::Epsilon) return false;
        const Vector3 direction = delta * (1.0f / length);

        for (const ComponentCollider& collider : level.colliders.ActiveBoxes()) {
            if (collider.type != COLLIDERTYPE_MESH || collider.isTrigger || collider.ownerID == ignoredA || collider.ownerID == ignoredB) continue;
            const ComponentTransform* transform = level.transforms.Get(collider.ownerID);
            if (transform != nullptr && Raycast(Place(*transform, collider), from, direction, length).has_value()) return true;
        }
        return false;
    }

    void Gather(const Level& level, const Vector3& min, const Vector3& max, const ID ignoredEntity, std::vector<MeshPlacement>& placements) {
        placements.clear();
        for (const ComponentCollider& collider : level.colliders.ActiveBoxes()) {
            if (collider.type != COLLIDERTYPE_MESH || collider.isTrigger || collider.ownerID == ignoredEntity) continue;
            const ComponentTransform* transform = level.transforms.Get(collider.ownerID);
            if (transform == nullptr) continue;
            const MeshPlacement placement = Place(*transform, collider);
            if (placement.mesh != nullptr && BoxesTouch(min, max, placement.min, placement.max)) placements.push_back(placement);
        }
    }
}
