#include "Headers/Editor/VS/VSPriority.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace VS {
namespace {
    // The members of a BlockDef::category, by their names in the API; for the
    // language's own blocks, the end of their key. A name is for its get, set
    // and call blocks alike. Within a list, the first is the most used.
    struct Usage {
        std::string owner;
        std::vector<std::string> most;   // what nearly every script needs
        std::vector<std::string> often;
        std::vector<std::string> rarely = {}; // after everything that isn't listed
    };

    constexpr int MOST = 3000, OFTEN = 2000, NORMAL = 1000, RARELY = 0;

    const std::vector<Usage>& Usages() {
        static const std::vector<Usage> usages = {
            // --- The language ---
            {"flow", {"if", "after"}, {"for_each", "for", "while", "stop"}, {"IsInvoking", "comment"}},
            {"function", {"define", "call"}, {"return", "script.call", "script.get", "script.set"}},
            {"variable", {"set", "change"}, {}},
            {"logic", {"operation", "not"}, {"exists", "select"}},
            {"math", {"arithmetic"}, {}},
            {"text", {"join"}, {}},
            {"list", {"add", "get"}, {"count", "remove", "contains", "set", "create"}, {"copy"}},
            {"dictionary", {"get", "set"}, {"contains", "remove", "count", "create"}, {"copy"}},
            {"vector", {"vector3", "arithmetic"}, {"scale", "vector2"}, {}},
            {"mathT", {"Random", "Clamp", "Lerp", "Abs"},
             {"RandomBool", "Round", "Min", "MoveTowards", "Sin", "Pi", "RandomInsideUnitCircle", "Remap", "Vector3Distance", "Vector3Normalize", "Vector3Lerp",
              "Vector3MoveTowards", "Vector2Distance", "Vector2Normalize", "Vector2Lerp", "Vector2MoveTowards", "QuaternionFromEuler"},
             {"Hypot", "Log", "IsNaN", "RandomFast", "RandomSeed"}},

            // --- Events ---
            {"event", {"Start", "Update", "OnTriggerEnter", "OnCollisionEnter", "OnClick"},
             {"OnEntityEnter", "OnDestroy", "OnEnable", "OnDeath", "OnPain", "OnTargetSpotted", "OnHoverEnter", "OnLevelLoaded", "OnPathfinderArrived"}},

            // --- Entities ---
            {"Entity", {"transform", "Destroy", "HasTag", "GetScript", "enabled"},
             {"name", "isValid", "GetSector", "AddTag", "AddComponent", "GetComponents", "hasTransform", "state", "GetParent", "SetParent", "GetChildren", "light"},
             {"boxSize", "tagCount", "GetTag", "GetScriptById", "shaderMask", "maskOnly"}},
            {"Behaviour", {"entity", "enabled"}, {}},

            // --- Components ---
            {"Transform", {"position", "AddPosition", "rotation"}, {"scale", "forward", "LookAt", "DistanceTo", "DirectionTo", "LookDirection"}, {"isDirty", "sectorIndex", "heightMode"}},
            {"Sprite", {"SetTextureFileName", "color", "isActive"}, {"northTextureFileName", "size", "offset"}, {"ClearAllTextureFileNames", "sideCount", "shadow"}},
            {"AudioSource", {"Play", "soundFileName"}, {"gain", "pitch", "looping", "IsPlaying"}, {"SetSourcePosition", "rollOffFactor", "innerConeAngle", "outerGain"}},
            {"PlayerController", {"speed", "jumpPower", "isActive", "canJump"},
             {"velocity", "currentSpeed", "isCrouching", "canCrouch", "sensitivityX", "view", "eyeHeight", "airJumps", "friction", "crouchSpeed", "alwaysRun"},
             {"fallSway", "fallSwayAmount", "fallSwaySpeed", "fallTilt", "fallTiltAmount", "sideBob", "sideBobAmount", "tiltSpeed", "turnTilt", "turnTiltAmount",
              "strafeTilt", "strafeTiltAmount", "landingKick", "landingKickAmount", "landingKickSpeed", "fullFallSpeed", "runFovSpeed", "shortJumpMultiplier"}},
            {"Camera", {"Raycast", "forward", "fov"}, {"yaw", "isActive", "GetEyePosition", "WorldToScreen", "ScreenToRay", "target"},
             {"viewModelFov", "viewModelDrawOrder", "ViewModelToWorld", "aspectRatio", "nearPlane"}},
            {"Collider", {"isTrigger", "isActive"}, {"scale", "offset", "type"}, {"simplify", "meshFile"}},
            {"Rigidbody", {"velocity", "AddVelocity", "isGrounded"}, {"Stop", "gravityScale", "isStatic", "mass", "friction"}},
            {"Model", {"fileName", "color"}, {"offset"}, {"culling", "drawAsViewModel", "ClearFileName"}},
            {"Flipbook", {"Play"}, {"IsPlaying", "Pause", "speed", "ForcePlay", "current"}, {"currentIndex", "GetFrame", "isPlaying"}},
            {"ModelAnimation", {"Play"}, {"IsPlaying", "Pause", "speed", "ForcePlay", "current"}, {"currentIndex", "clip", "isPlaying"}},
            {"Pathfinder", {"SetTarget", "SetDestination", "speed"}, {"Stop", "Pause", "hasArrived", "isMoving", "isActive", "PickNewDirection", "target", "destination"},
             {"swapChance", "deadzone", "holdMinSteps", "holdTimeLeft", "pushFriction", "floatRatio", "chaseStep", "input"}},
            {"MonsterAI", {"health", "Hurt", "target"}, {"canSeeTarget", "Wake", "Sleep", "state", "isActive", "sightRange", "meleeRange", "painChance"},
             {"missileDistanceOffset", "activeChance", "targetLockTime", "chaseStep", "drivePathfinder", "faceTargetOnAttack"}},
            {"ParticleEmitter", {"Play", "Emit"}, {"isPlaying", "isActive", "rate", "colorStart", "loop"}},
            {"Light", {"intensity", "color", "isActive"}, {"range"}},

            // --- UI ---
            {"UI", {"SetLayoutVisible"}, {}},
            {"UIText", {"text", "color"}, {"fontSize", "prefix", "font"}, {"shadowOffset", "shadowColor", "outlineThickness", "outlineColor", "shrinkToFit"}},
            {"UISprite", {"fillAmount", "color", "isActive"}, {"textureIndex", "fillMax"}, {"fillWhenEmpty", "fillOrigin", "fillClockwise", "tileScale", "keepAspect"}},
            {"UITransform", {"position", "opacity"}, {"scale", "rotation"}, {"resolvedPosition", "resolvedSize", "resolvedRotation", "resolvedOpacity"}},
            {"UIButton", {"interactable", "isHovered"}, {"normalColor", "normalTexture"}},
            {"UIToggle", {"state", "interactable"}, {"isHovered", "isPressed"}},
            {"Game.MessageBox", {"Show"}, {"SetMessage", "Clear", "FinishTyping", "IsTyping", "typewriter", "letterDelay", "font", "fontSize", "anchor", "background", "backgroundColor"},
             {"GetMessages", "outlineThickness", "shadowOffset", "typingSoundInterval", "typingSoundPitchVariation"}},

            // --- The level ---
            {"Sector", {"MoveFloorToOverTime", "MoveFloorToCeilingOverTime", "light", "floorHeight"},
             {"MoveFloorTo", "MoveFloorToCeiling", "FadeLight", "ContainsEntityWithTag", "ContainsEntity", "GetEntitiesWithTag", "GetEntities", "IsMoving", "StopMoving", "GetFloor",
              "HasTag", "GetFloorHeightAt", "GetCenter", "name"},
             {"DistanceToSector", "GetArea", "GetBounds", "GetFloorIndexAt"}},
            {"SectorFloor", {"floorHeight", "floorTexture"}, {"floorColor", "HasTag", "state"},
             {"floorPhaseOffset", "floorSkyProjection", "GetFloorFrames", "SetFloorFrames", "AddFloorFrame", "ClearFloorFrames", "shaderMask", "maskOnly", "GetTag", "tagCount"}},
            {"Wall", {"middleTexture", "middleColor"}, {"middleHasCollision", "color", "HasTag", "state", "middleTextureOffset", "middleScrollSpeed", "frontSector", "start"},
             {"middlePhaseOffset", "middleSkyProjection", "GetMiddleFrames", "SetMiddleFrames", "AddMiddleFrame", "ClearMiddleFrames", "shaderMask", "maskOnly", "GetTag", "tagCount",
              "automapSecret", "automapSeen", "middleIgnoredByRaycast"}},

            // --- The game ---
            {"Input", {"GetKeyDown", "GetMouseButtonDown"}, {"GetMousePosition", "GetMouseScroll", "GetAnyKeyDown"}, {"MouseLeft", "GetKeyName"}},
            {"Cursor", {"visible", "lockState"}, {}},
            {"Audio", {"Play2D", "PlayAt"}, {}},
            {"Music", {"Start"}, {"SetVolume"}},
            {"Renderer", {"AddPostShader"}, {"SetShaderParam", "SetFullbright"}, {"GetVertexShader"}},
            {"Game.Sky", {"texture", "tint"}, {"rotation", "rotationSpeed"}, {"horizonOffset", "upFaceTurns", "GetCubemapFace"}},
            {"Debug", {"Print"}, {}},
            {"Game", {"CreateEntity", "FindEntity", "GetVariable", "SetVariable", "LoadLevel", "Raycast"},
             {"FindEntitiesWithTag", "FindNearestWithTag", "RestartLevel", "LoadNextLevel", "SaveGame", "LoadGame", "Pause", "Quit", "Signal", "OverlapSphere", "EmitParticles",
              "GetSectorAt", "LineOfSight", "levelName"},
             {"GetEntity", "isExported", "ClearStains"}},
            {"GameTime", {"deltaTime", "time"}, {"timeScale", "fps"}, {"osTime", "timeInSeconds"}},
            {"Saving", {"SaveNumber", "LoadNumber"}, {"HasKey", "DeleteKey"}, {"GetFiles", "ClearSavedStates"}},
        };
        return usages;
    }

    const std::unordered_map<std::string, int>& Priorities() {
        static const std::unordered_map<std::string, int> priorities = [] {
            std::unordered_map<std::string, int> result;
            const auto add = [&result](const std::string& owner, const std::vector<std::string>& names, const int start) {
                for (std::size_t i = 0; i < names.size(); ++i) result.emplace(owner + "." + names[i], start - static_cast<int>(i));
            };
            for (const Usage& usage : Usages()) {
                add(usage.owner, usage.most, MOST);
                add(usage.owner, usage.often, OFTEN);
                add(usage.owner, usage.rarely, RARELY);
            }
            return result;
        }();
        return priorities;
    }

    int PriorityOfMember(const std::string& owner, const std::string& member) {
        const auto found = Priorities().find(owner + "." + member);
        if (found != Priorities().end()) return found->second;
        return member == "isValid" ? RARELY : NORMAL;
    }
}

int PriorityOf(const BlockDef& def) {
    if (def.key.find('{') != std::string::npos) // merged: its entries are named as in the API
        for (const SlotDef& slot : def.slots) {
            if (slot.choices.empty()) continue;
            int best = RARELY;
            bool any = false;
            for (const ChoiceDef& choice : slot.choices) {
                const int priority = PriorityOfMember(def.category, choice.key);
                best = any ? std::max(best, priority) : priority;
                any = true;
            }
            return best;
        }

    // "script.call" is beside "function.call", so it goes by its whole key.
    const std::string member = def.key.starts_with("script.") ? def.key : def.key.substr(def.key.rfind('.') + 1);
    return PriorityOfMember(def.category, member);
}
}
