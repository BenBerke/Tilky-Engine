//
// Created by berke on 10/31/2026.
//

#ifndef TILKY_ENGINE_EVENTFIELDS_HPP
#define TILKY_ENGINE_EVENTFIELDS_HPP

#include <optional>
#include <span>
#include <string_view>

#include "Components.hpp"
#include "Event.hpp"
#include "ScriptPublicType.hpp"

// One choice of an ENUM field's dropdown.
struct EventFieldOption {
    int value;
    const char* translationKey;
};

inline constexpr EventFieldOption HEIGHT_MODE_FIELD_OPTIONS[] = {
    {static_cast<int>(HeightMode::FREE), "entity.height_mode.free"},
    {static_cast<int>(HeightMode::FLOOR), "entity.height_mode.floor"},
    {static_cast<int>(HeightMode::CEILING), "entity.height_mode.ceiling"}
};
inline constexpr EventFieldOption SIDE_COUNT_FIELD_OPTIONS[] = {
    {static_cast<int>(SIDECOUNT_SINGLE), "component.sprite.directions.single"},
    {static_cast<int>(SIDECOUNT_90), "component.sprite.directions.90"},
    {static_cast<int>(SIDECOUNT_45), "component.sprite.directions.45"}
};
inline constexpr EventFieldOption SHADOW_FIELD_OPTIONS[] = {
    {static_cast<int>(ShadowMode::NONE), "component.shadow.none"},
    {static_cast<int>(ShadowMode::BLOB), "component.shadow.blob"},
    {static_cast<int>(ShadowMode::OUTLINE), "component.shadow.outline"}
};
inline constexpr EventFieldOption BODY_FACING_FIELD_OPTIONS[] = {
    {static_cast<int>(PlayerBodyFacing::CAMERA), "component.player_controller.body_facing.camera"},
    {static_cast<int>(PlayerBodyFacing::MOVEMENT), "component.player_controller.body_facing.movement"}
};
inline constexpr EventFieldOption RAY_TYPE_FIELD_OPTIONS[] = {
    {static_cast<int>(RayType::GENERAL), "events.ray_type.general"},
    {static_cast<int>(RayType::INTERACT), "events.ray_type.interact"},
    {static_cast<int>(RayType::LINE_OF_SIGHT), "events.ray_type.line_of_sight"},
    {static_cast<int>(RayType::BULLET), "events.ray_type.bullet"},
    {static_cast<int>(RayType::CUSTOM), "events.ray_type.custom"}
};
inline constexpr EventFieldOption COLLIDER_TYPE_FIELD_OPTIONS[] = {
    {static_cast<int>(COLLIDERTYPE_SPHERE), "component.collider.type.sphere"},
    {static_cast<int>(COLLIDERTYPE_BOX), "component.collider.type.box"},
    {static_cast<int>(COLLIDERTYPE_CAPSULE), "component.collider.type.capsule"},
    {static_cast<int>(COLLIDERTYPE_MESH), "component.collider.type.mesh"}
};
inline constexpr EventFieldOption CULLING_FIELD_OPTIONS[] = {
    {static_cast<int>(ModelCulling::BACKFACE), "component.model.culling.backface"},
    {static_cast<int>(ModelCulling::FRONTFACE), "component.model.culling.frontface"},
    {static_cast<int>(ModelCulling::BOTH), "component.model.culling.both"},
    {static_cast<int>(ModelCulling::NONE), "component.model.culling.none"}
};
inline constexpr EventFieldOption LIGHT_TYPE_FIELD_OPTIONS[] = {
    {static_cast<int>(LightType::POINT), "component.light.type.point"},
    {static_cast<int>(LightType::SPOT), "component.light.type.spot"}
};
inline constexpr EventFieldOption PATHFINDER_FACING_FIELD_OPTIONS[] = {
    {static_cast<int>(PathfinderFacing::MOVE_DIRECTION), "component.pathfinder.facing.move_direction"},
    {static_cast<int>(PathfinderFacing::TARGET), "component.pathfinder.facing.target"},
    {static_cast<int>(PathfinderFacing::NONE), "component.pathfinder.facing.none"}
};
inline constexpr EventFieldOption PATHFINDER_TURNING_FIELD_OPTIONS[] = {
    {static_cast<int>(PathfinderTurning::STEPS_45), "component.pathfinder.turning.steps_45"},
    {static_cast<int>(PathfinderTurning::SNAP), "component.pathfinder.turning.snap"}
};
inline constexpr EventFieldOption PARTICLE_COLLISION_FIELD_OPTIONS[] = {
    {static_cast<int>(ParticleCollision::NONE), "component.particle_emitter.collision.none"},
    {static_cast<int>(ParticleCollision::DIE), "component.particle_emitter.collision.die"},
    {static_cast<int>(ParticleCollision::BOUNCE), "component.particle_emitter.collision.bounce"}
};
inline constexpr EventFieldOption FILL_MODE_FIELD_OPTIONS[] = {
    {static_cast<int>(UIFillMode::NONE), "editor.ui.sprite.fill.none"},
    {static_cast<int>(UIFillMode::HORIZONTAL), "editor.ui.sprite.fill.horizontal"},
    {static_cast<int>(UIFillMode::VERTICAL), "editor.ui.sprite.fill.vertical"},
    {static_cast<int>(UIFillMode::RADIAL), "editor.ui.sprite.fill.radial"}
};
inline constexpr EventFieldOption FILL_ORIGIN_FIELD_OPTIONS[] = {
    {static_cast<int>(UIFillOrigin::LEFT), "editor.ui.sprite.origin.left"},
    {static_cast<int>(UIFillOrigin::RIGHT), "editor.ui.sprite.origin.right"},
    {static_cast<int>(UIFillOrigin::BOTTOM), "editor.ui.sprite.origin.bottom"},
    {static_cast<int>(UIFillOrigin::TOP), "editor.ui.sprite.origin.top"}
};
inline constexpr EventFieldOption ALIGN_X_FIELD_OPTIONS[] = {
    {static_cast<int>(UITextAlignX::LEFT), "editor.ui.text.align.left"},
    {static_cast<int>(UITextAlignX::CENTER), "editor.ui.text.align.center"},
    {static_cast<int>(UITextAlignX::RIGHT), "editor.ui.text.align.right"}
};
inline constexpr EventFieldOption ALIGN_Y_FIELD_OPTIONS[] = {
    {static_cast<int>(UITextAlignY::TOP), "editor.ui.text.align.top"},
    {static_cast<int>(UITextAlignY::MIDDLE), "editor.ui.text.align.middle"},
    {static_cast<int>(UITextAlignY::BOTTOM), "editor.ui.text.align.bottom"}
};

// The engine fields a Change Component Field dispatch can change, hand-picked:
// things a level wants to change while playing. Keep it in step with the
// components: a new or changed setting belongs here and in EventSystem's
// AccessEngineField. Left out on purpose: runtime-only state, settings only
// read at the start (Play On Start...), key bindings, lists, and references
// to entities, tags, variables and other components. Script
// fields come from the script's public fields instead. `key` is what level
// files store, so never change one; EventSystem reads and writes them.
struct EventFieldInfo {
    FieldComponent component;
    const char* key;
    const char* translationKey;
    FieldValueKind kind;
    std::span<const EventFieldOption> options = {}; // ENUM only
};

inline constexpr EventFieldInfo EVENT_FIELDS[] = {
    {FieldComponent::TRANSFORM, "position", "events.field.position", FieldValueKind::VECTOR3},
    {FieldComponent::TRANSFORM, "rotation", "events.field.rotation", FieldValueKind::VECTOR3},
    {FieldComponent::TRANSFORM, "scale", "events.field.scale", FieldValueKind::VECTOR3},
    {FieldComponent::TRANSFORM, "heightMode", "entity.height_mode", FieldValueKind::ENUM, HEIGHT_MODE_FIELD_OPTIONS},

    {FieldComponent::SPRITE, "color", "events.field.color", FieldValueKind::COLOR},
    {FieldComponent::SPRITE, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::SPRITE, "offset", "events.field.offset", FieldValueKind::VECTOR3},
    {FieldComponent::SPRITE, "texture", "events.field.texture", FieldValueKind::TEXTURE},
    {FieldComponent::SPRITE, "sideCount", "component.sprite.directional", FieldValueKind::ENUM, SIDE_COUNT_FIELD_OPTIONS},
    {FieldComponent::SPRITE, "isStatic", "component.sprite.is_static", FieldValueKind::BOOL},
    {FieldComponent::SPRITE, "shadow", "component.shadow", FieldValueKind::ENUM, SHADOW_FIELD_OPTIONS},

    {FieldComponent::AUDIO_SOURCE, "sound", "events.field.sound", FieldValueKind::SOUND},
    {FieldComponent::AUDIO_SOURCE, "gain", "events.field.gain", FieldValueKind::FLOAT},
    {FieldComponent::AUDIO_SOURCE, "pitch", "events.field.pitch", FieldValueKind::FLOAT},
    {FieldComponent::AUDIO_SOURCE, "looping", "events.field.looping", FieldValueKind::BOOL},
    {FieldComponent::AUDIO_SOURCE, "referenceDistance", "events.field.reference_distance", FieldValueKind::FLOAT},
    {FieldComponent::AUDIO_SOURCE, "maxDistance", "events.field.max_distance", FieldValueKind::FLOAT},
    {FieldComponent::AUDIO_SOURCE, "rollOffFactor", "events.field.rolloff", FieldValueKind::FLOAT},
    {FieldComponent::AUDIO_SOURCE, "offset", "events.field.offset", FieldValueKind::VECTOR3},
    {FieldComponent::AUDIO_SOURCE, "innerConeAngle", "component.audio_source.inner_angle", FieldValueKind::FLOAT},
    {FieldComponent::AUDIO_SOURCE, "outerConeAngle", "component.audio_source.outer_angle", FieldValueKind::FLOAT},
    {FieldComponent::AUDIO_SOURCE, "outerGain", "component.audio_source.outer_gain", FieldValueKind::FLOAT},

    {FieldComponent::PLAYER_CONTROLLER, "speed", "events.field.speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "runningSpeed", "events.field.running_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "jumpPower", "events.field.jump_power", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "eyeHeight", "events.field.eye_height", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "viewBob", "events.field.view_bob", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "viewBobAmount", "events.field.view_bob_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "strafeSpeed", "events.field.strafe_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "runningStrafeSpeed", "events.field.running_strafe_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "alwaysRun", "events.field.always_run", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "canJump", "events.field.can_jump", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "friction", "events.field.friction", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "airControl", "events.field.air_control", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "sensitivityX", "events.field.sensitivity_x", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "sensitivityY", "events.field.sensitivity_y", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "useReach", "events.field.use_reach", FieldValueKind::FLOAT},
    // A tick rather than the dropdown's number.
    {FieldComponent::PLAYER_CONTROLLER, "thirdPerson", "component.player_controller.view.third", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "cameraDistance", "component.player_controller.camera_distance", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "cameraHeight", "component.player_controller.camera_height", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "shoulderOffset", "component.player_controller.shoulder_offset", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "turnSpeed", "component.player_controller.turn_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "airJumps", "component.player_controller.air_jumps", FieldValueKind::INT},
    {FieldComponent::PLAYER_CONTROLLER, "airJumpPower", "component.player_controller.air_jump_power", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "stayOnSteps", "component.player_controller.stay_on_steps", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "variableJumpHeight", "component.player_controller.variable_jump_height", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "shortJumpMultiplier", "component.player_controller.short_jump_multiplier", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "canCrouch", "component.player_controller.can_crouch", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "toggleCrouch", "component.player_controller.toggle_crouch", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "crouchHeight", "component.player_controller.crouch_height", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "crouchSpeed", "component.player_controller.crouch_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "crouchTime", "component.player_controller.crouch_time", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "strafeTilt", "component.player_controller.strafe_tilt", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "strafeTiltAmount", "component.player_controller.strafe_tilt_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "turnTilt", "component.player_controller.turn_tilt", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "turnTiltAmount", "component.player_controller.turn_tilt_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "tiltSpeed", "component.player_controller.tilt_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "sideBob", "component.player_controller.side_bob", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "sideBobAmount", "component.player_controller.side_bob_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "fallTilt", "component.player_controller.fall_tilt", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "fallTiltAmount", "component.player_controller.fall_tilt_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "fallSway", "component.player_controller.fall_sway", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "fallSwayAmount", "component.player_controller.fall_sway_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "fallSwaySpeed", "component.player_controller.fall_sway_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "landingKick", "component.player_controller.landing_kick", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "landingKickAmount", "component.player_controller.landing_kick_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "landingKickSpeed", "component.player_controller.landing_kick_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "fullFallSpeed", "component.player_controller.full_fall_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "runFov", "component.player_controller.run_fov", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "runFovAmount", "component.player_controller.run_fov_amount", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "runFovSpeed", "component.player_controller.run_fov_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "canOnlyRunForwards", "component.player_controller.can_only_run_forwards", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "jumpBufferMs", "component.player_controller.jump_buffer_ms", FieldValueKind::INT},
    {FieldComponent::PLAYER_CONTROLLER, "coyoteTimeMs", "component.player_controller.coyote_time_ms", FieldValueKind::INT},
    {FieldComponent::PLAYER_CONTROLLER, "viewBobSpeed", "component.player_controller.view_bob_speed", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "cameraCollision", "component.player_controller.camera_collision", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "bodyFacing", "component.player_controller.body_facing", FieldValueKind::ENUM, BODY_FACING_FIELD_OPTIONS},
    {FieldComponent::PLAYER_CONTROLLER, "turnBodyWithView", "component.player_controller.turn_body_with_view", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "hideOwnBody", "component.player_controller.hide_own_body", FieldValueKind::BOOL},
    {FieldComponent::PLAYER_CONTROLLER, "minPitch", "component.player_controller.min_pitch", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "maxPitch", "component.player_controller.max_pitch", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "minYaw", "component.player_controller.min_yaw", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "maxYaw", "component.player_controller.max_yaw", FieldValueKind::FLOAT},
    {FieldComponent::PLAYER_CONTROLLER, "useRayType", "component.player_controller.use_ray_type", FieldValueKind::ENUM, RAY_TYPE_FIELD_OPTIONS},

    {FieldComponent::CAMERA, "fov", "events.field.fov", FieldValueKind::FLOAT},
    {FieldComponent::CAMERA, "smoothStep", "events.field.smooth_step", FieldValueKind::BOOL},
    {FieldComponent::CAMERA, "smoothingSpeed", "component.camera.smoothing_speed", FieldValueKind::FLOAT},
    {FieldComponent::CAMERA, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::CAMERA, "positionOffset", "component.camera.position_offset", FieldValueKind::VECTOR3},
    {FieldComponent::CAMERA, "rotationOffset", "component.camera.rotation_offset", FieldValueKind::VECTOR3},
    {FieldComponent::CAMERA, "nearPlane", "component.camera.near_plane", FieldValueKind::FLOAT},
    {FieldComponent::CAMERA, "farPlane", "component.camera.far_plane", FieldValueKind::FLOAT},
    {FieldComponent::CAMERA, "viewModelFov", "component.camera.view_model_fov", FieldValueKind::FLOAT},
    {FieldComponent::CAMERA, "viewModelDrawOrder", "component.camera.view_model_draw_order", FieldValueKind::INT},

    {FieldComponent::COLLIDER, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::COLLIDER, "isTrigger", "events.field.is_trigger", FieldValueKind::BOOL},
    {FieldComponent::COLLIDER, "scale", "events.field.size", FieldValueKind::VECTOR3},
    {FieldComponent::COLLIDER, "offset", "events.field.offset", FieldValueKind::VECTOR3},
    {FieldComponent::COLLIDER, "stepSize", "events.field.step_size", FieldValueKind::FLOAT},
    {FieldComponent::COLLIDER, "maxSlope", "events.field.max_slope", FieldValueKind::FLOAT},
    {FieldComponent::COLLIDER, "type", "component.collider.type", FieldValueKind::ENUM, COLLIDER_TYPE_FIELD_OPTIONS},
    {FieldComponent::COLLIDER, "meshFile", "component.collider.mesh.file", FieldValueKind::MODEL},
    {FieldComponent::COLLIDER, "simplify", "component.collider.mesh.simplify", FieldValueKind::INT},

    {FieldComponent::RIGIDBODY, "isStatic", "events.field.is_static", FieldValueKind::BOOL},
    {FieldComponent::RIGIDBODY, "mass", "events.field.mass", FieldValueKind::FLOAT},
    {FieldComponent::RIGIDBODY, "gravityScale", "events.field.gravity_scale", FieldValueKind::FLOAT},
    {FieldComponent::RIGIDBODY, "friction", "events.field.friction", FieldValueKind::FLOAT},
    {FieldComponent::RIGIDBODY, "velocity", "events.field.velocity", FieldValueKind::VECTOR3},

    {FieldComponent::MODEL, "offset", "events.field.offset", FieldValueKind::VECTOR3},
    {FieldComponent::MODEL, "color", "events.field.color", FieldValueKind::COLOR_RGB},
    {FieldComponent::MODEL, "fileName", "component.model.file_name", FieldValueKind::MODEL},
    {FieldComponent::MODEL, "culling", "component.model.culling", FieldValueKind::ENUM, CULLING_FIELD_OPTIONS},
    {FieldComponent::MODEL, "shadow", "component.shadow", FieldValueKind::ENUM, SHADOW_FIELD_OPTIONS},
    {FieldComponent::MODEL, "drawAsViewModel", "component.model.draw_as_view_model", FieldValueKind::BOOL},

    {FieldComponent::FLIPBOOK, "speed", "events.field.playback_speed", FieldValueKind::FLOAT},
    {FieldComponent::FLIPBOOK, "flipbookFileName", "component.flipbook.file_name", FieldValueKind::FLIPBOOK},
    {FieldComponent::FLIPBOOK, "usePriority", "component.flipbook.use_priority", FieldValueKind::BOOL},
    {FieldComponent::MODEL_ANIMATION, "speed", "events.field.playback_speed", FieldValueKind::FLOAT},
    {FieldComponent::MODEL_ANIMATION, "animationFile", "component.model_animation.file_name", FieldValueKind::MODEL_ANIMATION},
    {FieldComponent::MODEL_ANIMATION, "usePriority", "component.flipbook.use_priority", FieldValueKind::BOOL},

    {FieldComponent::LIGHT, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::LIGHT, "type", "component.light.type", FieldValueKind::ENUM, LIGHT_TYPE_FIELD_OPTIONS},
    {FieldComponent::LIGHT, "color", "events.field.color", FieldValueKind::COLOR_RGB},
    {FieldComponent::LIGHT, "intensity", "component.light.intensity", FieldValueKind::FLOAT},
    {FieldComponent::LIGHT, "range", "component.light.range", FieldValueKind::FLOAT},
    {FieldComponent::LIGHT, "innerAngle", "component.light.inner_angle", FieldValueKind::FLOAT},
    {FieldComponent::LIGHT, "outerAngle", "component.light.outer_angle", FieldValueKind::FLOAT},
    {FieldComponent::LIGHT, "offset", "events.field.offset", FieldValueKind::VECTOR3},
    {FieldComponent::LIGHT, "castShadows", "component.light.cast_shadows", FieldValueKind::BOOL},

    {FieldComponent::UI_TRANSFORM, "position", "events.field.position", FieldValueKind::VECTOR2},
    {FieldComponent::UI_TRANSFORM, "scale", "events.field.scale", FieldValueKind::VECTOR2},
    {FieldComponent::UI_TRANSFORM, "rotation", "events.field.rotation", FieldValueKind::FLOAT},
    {FieldComponent::UI_TRANSFORM, "opacity", "editor.ui.transform.opacity", FieldValueKind::FLOAT},
    {FieldComponent::UI_TRANSFORM, "anchorMin", "editor.ui.transform.anchor_min", FieldValueKind::VECTOR2},
    {FieldComponent::UI_TRANSFORM, "anchorMax", "editor.ui.transform.anchor_max", FieldValueKind::VECTOR2},
    {FieldComponent::UI_TRANSFORM, "pivot", "editor.ui.transform.pivot", FieldValueKind::VECTOR2},

    {FieldComponent::UI_SPRITE, "texture", "events.field.texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_SPRITE, "color", "events.field.color", FieldValueKind::COLOR},
    {FieldComponent::UI_SPRITE, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::UI_SPRITE, "fillAmount", "editor.ui.sprite.fill_amount", FieldValueKind::FLOAT},
    {FieldComponent::UI_SPRITE, "scrollSpeed", "editor.ui.sprite.scroll_speed", FieldValueKind::VECTOR2},
    {FieldComponent::UI_SPRITE, "drawOrder", "editor.ui.sprite.draw_order", FieldValueKind::INT},
    {FieldComponent::UI_SPRITE, "fillWhenEmpty", "editor.ui.sprite.fill_when_empty", FieldValueKind::BOOL},
    {FieldComponent::UI_SPRITE, "fillMode", "editor.ui.sprite.fill_mode", FieldValueKind::ENUM, FILL_MODE_FIELD_OPTIONS},
    {FieldComponent::UI_SPRITE, "fillOrigin", "editor.ui.sprite.fill_origin", FieldValueKind::ENUM, FILL_ORIGIN_FIELD_OPTIONS},
    {FieldComponent::UI_SPRITE, "fillClockwise", "editor.ui.sprite.fill_clockwise", FieldValueKind::BOOL},
    {FieldComponent::UI_SPRITE, "fillMax", "events.field.fill_max", FieldValueKind::FLOAT},
    {FieldComponent::UI_SPRITE, "keepAspect", "editor.ui.sprite.keep_aspect", FieldValueKind::BOOL},
    {FieldComponent::UI_SPRITE, "tiled", "editor.ui.sprite.tiled", FieldValueKind::BOOL},
    {FieldComponent::UI_SPRITE, "tileScale", "editor.ui.sprite.tile_scale", FieldValueKind::FLOAT},
    {FieldComponent::UI_SPRITE, "flipX", "editor.ui.sprite.flip_x", FieldValueKind::BOOL},
    {FieldComponent::UI_SPRITE, "flipY", "editor.ui.sprite.flip_y", FieldValueKind::BOOL},

    {FieldComponent::UI_TEXT, "text", "events.field.text", FieldValueKind::STRING},
    {FieldComponent::UI_TEXT, "prefix", "events.field.prefix", FieldValueKind::STRING},
    {FieldComponent::UI_TEXT, "suffix", "events.field.suffix", FieldValueKind::STRING},
    {FieldComponent::UI_TEXT, "fontSize", "events.field.font_size", FieldValueKind::FLOAT},
    {FieldComponent::UI_TEXT, "color", "events.field.color", FieldValueKind::COLOR},
    {FieldComponent::UI_TEXT, "drawOrder", "editor.ui.sprite.draw_order", FieldValueKind::INT},
    {FieldComponent::UI_TEXT, "font", "editor.ui.text.font", FieldValueKind::FONT},
    {FieldComponent::UI_TEXT, "alignX", "events.field.align_x", FieldValueKind::ENUM, ALIGN_X_FIELD_OPTIONS},
    {FieldComponent::UI_TEXT, "alignY", "events.field.align_y", FieldValueKind::ENUM, ALIGN_Y_FIELD_OPTIONS},
    {FieldComponent::UI_TEXT, "wordWrap", "editor.ui.text.word_wrap", FieldValueKind::BOOL},
    {FieldComponent::UI_TEXT, "shrinkToFit", "editor.ui.text.shrink_to_fit", FieldValueKind::BOOL},
    {FieldComponent::UI_TEXT, "shadow", "editor.ui.text.shadow", FieldValueKind::BOOL},
    {FieldComponent::UI_TEXT, "shadowColor", "editor.ui.text.shadow_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TEXT, "shadowOffset", "editor.ui.text.shadow_offset", FieldValueKind::VECTOR2},
    {FieldComponent::UI_TEXT, "outline", "editor.ui.text.outline", FieldValueKind::BOOL},
    {FieldComponent::UI_TEXT, "outlineColor", "editor.ui.text.outline_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TEXT, "outlineThickness", "events.field.outline_thickness", FieldValueKind::FLOAT},

    {FieldComponent::UI_BUTTON, "interactable", "events.field.interactable", FieldValueKind::BOOL},
    {FieldComponent::UI_BUTTON, "normalColor", "events.field.normal_color", FieldValueKind::COLOR},
    {FieldComponent::UI_BUTTON, "hoverColor", "events.field.hover_color", FieldValueKind::COLOR},
    {FieldComponent::UI_BUTTON, "pressedColor", "events.field.pressed_color", FieldValueKind::COLOR},
    {FieldComponent::UI_BUTTON, "disabledColor", "events.field.disabled_color", FieldValueKind::COLOR},
    {FieldComponent::UI_BUTTON, "normalTexture", "events.field.normal_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_BUTTON, "hoverTexture", "events.field.hover_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_BUTTON, "pressedTexture", "events.field.pressed_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_BUTTON, "disabledTexture", "events.field.disabled_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_BUTTON, "hoverSound", "editor.ui.button.hover_sound", FieldValueKind::SOUND},
    {FieldComponent::UI_BUTTON, "clickSound", "editor.ui.button.click_sound", FieldValueKind::SOUND},

    {FieldComponent::UI_TOGGLE, "state", "editor.ui.toggle.state", FieldValueKind::BOOL},
    {FieldComponent::UI_TOGGLE, "interactable", "events.field.interactable", FieldValueKind::BOOL},
    {FieldComponent::UI_TOGGLE, "hoverSound", "editor.ui.button.hover_sound", FieldValueKind::SOUND},
    {FieldComponent::UI_TOGGLE, "clickSound", "editor.ui.button.click_sound", FieldValueKind::SOUND},
    {FieldComponent::UI_TOGGLE, "offNormalColor", "events.field.off_normal_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "offNormalTexture", "events.field.off_normal_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_TOGGLE, "offHoverColor", "events.field.off_hover_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "offHoverTexture", "events.field.off_hover_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_TOGGLE, "offPressedColor", "events.field.off_pressed_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "offPressedTexture", "events.field.off_pressed_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_TOGGLE, "offDisabledColor", "events.field.off_disabled_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "offDisabledTexture", "events.field.off_disabled_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_TOGGLE, "onNormalColor", "events.field.on_normal_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "onNormalTexture", "events.field.on_normal_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_TOGGLE, "onHoverColor", "events.field.on_hover_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "onHoverTexture", "events.field.on_hover_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_TOGGLE, "onPressedColor", "events.field.on_pressed_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "onPressedTexture", "events.field.on_pressed_texture", FieldValueKind::TEXTURE},
    {FieldComponent::UI_TOGGLE, "onDisabledColor", "events.field.on_disabled_color", FieldValueKind::COLOR},
    {FieldComponent::UI_TOGGLE, "onDisabledTexture", "events.field.on_disabled_texture", FieldValueKind::TEXTURE},

    {FieldComponent::PATHFINDER, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::PATHFINDER, "speed", "events.field.speed", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "range", "events.field.range", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "offset", "events.field.target_offset", FieldValueKind::VECTOR3},
    {FieldComponent::PATHFINDER, "isAirEntity", "events.field.air_entity", FieldValueKind::BOOL},
    {FieldComponent::PATHFINDER, "isRangedEntity", "events.field.ranged_entity", FieldValueKind::BOOL},
    {FieldComponent::PATHFINDER, "canDropOff", "component.pathfinder.can_drop_off", FieldValueKind::BOOL},
    {FieldComponent::PATHFINDER, "opensDoors", "component.pathfinder.opens_doors", FieldValueKind::BOOL},
    {FieldComponent::PATHFINDER, "keepMovingInRange", "component.pathfinder.keep_moving", FieldValueKind::BOOL},
    {FieldComponent::PATHFINDER, "chaseStep", "component.pathfinder.chase_step", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "holdMinSteps", "component.pathfinder.hold_min", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "holdMaxSteps", "component.pathfinder.hold_max", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "deadzone", "component.pathfinder.deadzone", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "swapChance", "component.pathfinder.swap_chance", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "floatSpeed", "component.pathfinder.float_speed", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "floatRatio", "component.pathfinder.float_ratio", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "pushFriction", "component.pathfinder.push_friction", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "stuckTime", "component.pathfinder.stuck_time", FieldValueKind::FLOAT},
    {FieldComponent::PATHFINDER, "facing", "component.pathfinder.facing", FieldValueKind::ENUM, PATHFINDER_FACING_FIELD_OPTIONS},
    {FieldComponent::PATHFINDER, "turning", "component.pathfinder.turning", FieldValueKind::ENUM, PATHFINDER_TURNING_FIELD_OPTIONS},

    {FieldComponent::PARTICLE_EMITTER, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::PARTICLE_EMITTER, "loop", "component.particle_emitter.loop", FieldValueKind::BOOL},
    {FieldComponent::PARTICLE_EMITTER, "duration", "component.particle_emitter.duration", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "rate", "component.particle_emitter.rate", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "spread", "component.particle_emitter.spread", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "speedMin", "component.particle_emitter.speed_min", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "speedMax", "component.particle_emitter.speed_max", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "gravity", "component.particle_emitter.gravity", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "burstMin", "component.particle_emitter.burst_min", FieldValueKind::INT},
    {FieldComponent::PARTICLE_EMITTER, "burstMax", "component.particle_emitter.burst_max", FieldValueKind::INT},
    {FieldComponent::PARTICLE_EMITTER, "offset", "component.particle_emitter.offset", FieldValueKind::VECTOR3},
    {FieldComponent::PARTICLE_EMITTER, "direction", "component.particle_emitter.direction", FieldValueKind::VECTOR3},
    {FieldComponent::PARTICLE_EMITTER, "drag", "component.particle_emitter.drag", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "lifetimeMin", "component.particle_emitter.lifetime_min", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "lifetimeMax", "component.particle_emitter.lifetime_max", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "sizeMin", "component.particle_emitter.size_min", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "sizeMax", "component.particle_emitter.size_max", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "sizeEnd", "component.particle_emitter.size_end", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "animate", "component.particle_emitter.animate", FieldValueKind::BOOL},
    {FieldComponent::PARTICLE_EMITTER, "colorStart", "component.particle_emitter.color_start", FieldValueKind::COLOR},
    {FieldComponent::PARTICLE_EMITTER, "colorEnd", "component.particle_emitter.color_end", FieldValueKind::COLOR},
    {FieldComponent::PARTICLE_EMITTER, "collision", "component.particle_emitter.collision", FieldValueKind::ENUM, PARTICLE_COLLISION_FIELD_OPTIONS},
    {FieldComponent::PARTICLE_EMITTER, "bounciness", "component.particle_emitter.bounciness", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "stainChance", "component.particle_emitter.stain_chance", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "stainSizeMin", "component.particle_emitter.stain_size_min", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "stainSizeMax", "component.particle_emitter.stain_size_max", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "stainLifetime", "component.particle_emitter.stain_lifetime", FieldValueKind::FLOAT},
    {FieldComponent::PARTICLE_EMITTER, "stainColor", "component.particle_emitter.stain_color", FieldValueKind::COLOR},
    {FieldComponent::MONSTER_AI, "isActive", "events.field.is_active", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "health", "component.monster_ai.health", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "sightFov", "component.monster_ai.sight_fov", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "sightRange", "component.monster_ai.sight_range", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "nearRange", "component.monster_ai.near_range", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "lookInterval", "component.monster_ai.look_interval", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "chaseStep", "component.monster_ai.chase_step", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "reactionTime", "component.monster_ai.reaction_time", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "meleeRange", "component.monster_ai.melee_range", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "missileMinRange", "component.monster_ai.missile_min_range", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "missileMaxRange", "component.monster_ai.missile_max_range", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "missileDistanceOffset", "component.monster_ai.missile_distance_offset", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "missileDistanceScale", "component.monster_ai.missile_distance_scale", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "missileDistanceCap", "component.monster_ai.missile_distance_cap", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "attackPause", "component.monster_ai.attack_pause", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "painChance", "component.monster_ai.pain_chance", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "painPause", "component.monster_ai.pain_pause", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "targetLockTime", "component.monster_ai.target_lock_time", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "activeChance", "component.monster_ai.active_chance", FieldValueKind::FLOAT},
    {FieldComponent::MONSTER_AI, "hasMelee", "component.monster_ai.has_melee", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "hasMissile", "component.monster_ai.has_missile", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "hearing", "component.monster_ai.hearing", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "ambush", "component.monster_ai.ambush", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "aggressive", "component.monster_ai.aggressive", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "infights", "component.monster_ai.infights", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "drivePathfinder", "component.monster_ai.drive_pathfinder", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "faceTargetOnAttack", "component.monster_ai.face_target", FieldValueKind::BOOL},
    {FieldComponent::MONSTER_AI, "walkFlipbook", "events.field.walk_flipbook", FieldValueKind::FLIPBOOK},
    {FieldComponent::MONSTER_AI, "attackFlipbook", "events.field.attack_flipbook", FieldValueKind::FLIPBOOK},
    {FieldComponent::MONSTER_AI, "dieFlipbook", "events.field.die_flipbook", FieldValueKind::FLIPBOOK},

    {FieldComponent::WALL, "color", "events.field.color", FieldValueKind::COLOR},
    {FieldComponent::WALL, "topColor", "events.field.top_color", FieldValueKind::COLOR},
    {FieldComponent::WALL, "bottomColor", "events.field.bottom_color", FieldValueKind::COLOR},
    {FieldComponent::WALL, "middleColor", "events.field.middle_color", FieldValueKind::COLOR},
};

// The engine field `key` of `component`, nullptr if there isn't one.
[[nodiscard]] constexpr const EventFieldInfo* FindEventField(const FieldComponent component, const std::string_view key) {
    for (const EventFieldInfo& info : EVENT_FIELDS)
        if (info.component == component && key == info.key) return &info;
    return nullptr;
}

// The kind a Change Component Field dispatch treats a script's public field as, nullopt
// for the types it can't change (references, flipbooks).
[[nodiscard]] inline std::optional<FieldValueKind> ScriptFieldKindOf(const ScriptPublicField& field) {
    switch (field.type) {
        case ScriptValueType::Int: return FieldValueKind::INT;
        case ScriptValueType::Float: return FieldValueKind::FLOAT;
        case ScriptValueType::Bool: return FieldValueKind::BOOL;
        case ScriptValueType::String: return FieldValueKind::STRING;
        case ScriptValueType::Vector2: return FieldValueKind::VECTOR2;
        case ScriptValueType::Vector3: return FieldValueKind::VECTOR3;
        case ScriptValueType::Vector4: return FieldValueKind::VECTOR4;
        case ScriptValueType::Enum: return FieldValueKind::ENUM;
        case ScriptValueType::Asset:
            if (field.assetKind == ScriptAssetKind::Texture) return FieldValueKind::TEXTURE;
            return std::nullopt;
        default: return std::nullopt;
    }
}

#endif //TILKY_ENGINE_EVENTFIELDS_HPP
