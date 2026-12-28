// BACKWARD COMPATIBILITY - remove in 3.0.0. See Headers/Map/EntityScaleUpgrade.hpp.

#include "Headers/Map/EntityScaleUpgrade.hpp"

#include <cmath>
#include <string>
#include <variant>

#include "Headers/Map/TextureTiling.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Objects/Event.hpp"
#include "Headers/Objects/Level.hpp"

namespace EntityScaleUpgrade {
    namespace {
        float Axis(const Vector3& v, const int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

        float& Axis(Vector3& v, const int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }

        // `numerator / denominator` per axis, 1 where the denominator is 0 (an
        // axis that was flat stays as it was).
        Vector3 Ratio(const Vector3& numerator, const Vector3& denominator) {
            Vector3 ratio = {1.0f, 1.0f, 1.0f};
            for (int axis = 0; axis < 3; ++axis)
                if (Axis(denominator, axis) != 0.0f) Axis(ratio, axis) = Axis(numerator, axis) / Axis(denominator, axis);
            return ratio;
        }

        float SignOrOne(const float value) { return value < 0.0f ? -1.0f : 1.0f; }

        // The old scale's meaning in the new one: see the header.
        Vector3 NewScale(Level& level, const ID entityID, const Vector3& old) {
            for (const ComponentModel* model : level.models.GetAll(entityID))
                if (!model->fileName.empty())
                    return {old.x / MODEL_BASE_SIZE, old.y / MODEL_BASE_SIZE, old.z / MODEL_BASE_SIZE};

            for (const ComponentSprite* sprite : level.sprites.GetAll(entityID)) {
                const std::string* texture = nullptr;
                for (const std::string& name : sprite->textureFileNames)
                    if (!name.empty()) { texture = &name; break; }
                if (texture == nullptr) continue;

                // Old sprites were scale.x wide and scale.z tall.
                const Vector2 picture = TextureTiling::GetTileSize(*texture);
                const float x = old.x / picture.x;
                return {x, old.z / picture.y, x};
            }

            return {SignOrOne(old.x), SignOrOne(old.y), SignOrOne(old.z)};
        }

        void Multiply(FieldValue& value, const Vector3& factor) {
            value.number.x *= factor.x;
            value.number.y *= factor.y;
            value.number.z *= factor.z;
        }

        // A fade's speed is one number for every channel: the x axis's factor
        // (the first one that changes) stands in for all three.
        float SpeedFactor(const Vector3& factor) {
            if (factor.x != 1.0f) return std::abs(factor.x);
            if (factor.y != 1.0f) return std::abs(factor.y);
            return std::abs(factor.z);
        }

        // Change Component Field values in the old units: a set or added Transform scale
        // takes new / old, a Collider's size and offset old / new. Values from
        // event variables and multiplies are left as they are.
        void UpgradeSetFields(Entity& entity, const Vector3& transformFactor, const Vector3& colliderFactor) {
            for (Dispatch& dispatch : entity.dispatches) {
                auto* setField = std::get_if<PayloadDispatchEntitySetField>(&dispatch.payload);
                if (setField == nullptr || setField->fromVariable) continue;
                if (setField->operation != PayloadDispatchEntitySetField::SET &&
                    setField->operation != PayloadDispatchEntitySetField::ADD) continue;

                Vector3 factor;
                if (setField->component == FieldComponent::TRANSFORM && setField->field == "scale") factor = transformFactor;
                else if (setField->component == FieldComponent::COLLIDER && setField->field == "offset") factor = colliderFactor;
                else if (setField->component == FieldComponent::COLLIDER && setField->field == "scale")
                    factor = {std::abs(colliderFactor.x), std::abs(colliderFactor.y), std::abs(colliderFactor.z)};
                else continue;

                Multiply(setField->value, factor);
                setField->speed *= SpeedFactor(factor);
            }
        }
    }

    void Apply(Level& level, const std::size_t firstEntity) {
        for (std::size_t index = firstEntity; index < level.entities.size(); ++index) {
            Entity& entity = level.entities[index];
            ComponentTransform* transform = level.transforms.Get(entity.id);
            if (transform == nullptr) continue; // UI entities have a UITransform instead

            const Vector3 old = transform->scale;
            const Vector3 now = NewScale(level, entity.id, old);

            // Collider::WorldSize is |scale| * |Transform scale| and Base
            // multiplies the offset by the signed Transform scale.
            const Vector3 colliderFactor = Ratio(old, now);
            for (ComponentCollider* collider : level.colliders.GetAll(entity.id)) {
                collider->scale.x *= std::abs(colliderFactor.x);
                collider->scale.y *= std::abs(colliderFactor.y);
                collider->scale.z *= std::abs(colliderFactor.z);
                collider->offset.x *= colliderFactor.x;
                collider->offset.y *= colliderFactor.y;
                collider->offset.z *= colliderFactor.z;
            }

            UpgradeSetFields(entity, Ratio(now, old), colliderFactor);

            transform->scale = now;
        }
    }
}
