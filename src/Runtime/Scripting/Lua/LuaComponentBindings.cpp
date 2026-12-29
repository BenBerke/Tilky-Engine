//
// Created by berke on 6/20/2026.
//

#include "../../../../Headers/Runtime/Scripting/Lua/LuaScripting.hpp"
#include "Headers/Runtime/Scripting/Lua/LuauBind.hpp"

#include "Headers/Objects/LuaWrappers.hpp"
#include "Headers/Objects/Components.hpp"
#include "Headers/Map/MapQueries.hpp"
#include "Headers/Runtime/Gameplay/GameFunctions.hpp"
#include "Headers/Runtime/Gameplay/UIButtonSystem.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaBindingMetadata.hpp"
#include "Headers/Runtime/Scripting/Lua/LuaRayHit.hpp"

#include <optional>
#include <tuple>

namespace {
    using namespace LuaBindingMetadata;

    void RegisterComponentMetadata() {
        RegisterType(Type("ColliderType", "Enum: Sphere, Box, Capsule or Mesh - see Collider.type.", {
            Prop("Sphere", "integer", true),
            Prop("Box", "integer", true),
            Prop("Capsule", "integer", true),
            Prop("Mesh", "integer", true),
        }));

        RegisterType(Type("PlayerView", "Enum: FirstPerson or ThirdPerson - see PlayerController.view.", {
            Prop("FirstPerson", "integer", true),
            Prop("ThirdPerson", "integer", true),
        }));

        RegisterType(Type("PlayerBodyFacing", "Enum: Camera or Movement - see PlayerController.bodyFacing.", {
            Prop("Camera", "integer", true),
            Prop("Movement", "integer", true),
        }));

        RegisterType(Type("AudioSource", "OpenAL audio source component.", {
            Prop("isValid", "boolean", true),
            Prop("offset", "Vector3", false, "Local position relative to the Entity's Transform, turned with its rotation. Lets several sit at different spots on one Entity."),
            Prop("name", "string", true, "OpenAL source name."),
            Prop("soundFileName", "string"),
            Prop("pitch", "number"),
            Prop("gain", "number"),
            Prop("looping", "boolean"),
            Prop("playOnStart", "boolean"),
            Prop("referenceDistance", "number"),
            Prop("maxDistance", "number"),
            Prop("rollOffFactor", "number"),
            Prop("innerConeAngle", "number"),
            Prop("outerConeAngle", "number"),
            Prop("outerGain", "number"),
        }, {
            Method("ClearSoundFileName"),
            Method("Play", {}, {}, "Plays soundFileName from the start, restarting it if it is already playing."),
            Method("Stop", {}, {}, "Stops the sound and rewinds it."),
            Method("Pause", {}, {}, "Pauses the sound where it is. Resume continues it."),
            Method("Resume", {}, {}, "Continues a paused sound. Does nothing unless the sound is paused."),
            Method("IsPlaying", {}, "boolean", "True while the sound is playing (false while paused or stopped)."),
            Method("SetSourcePosition", {Param("position", "Vector3")}),
        }));

        RegisterType(Type("Rigidbody", "Physics component - velocity/mass/gravity.", {
            Prop("isValid", "boolean", true),
            Prop("isGrounded", "boolean"),
            Prop("isStatic", "boolean"),
            Prop("mass", "number"),
            Prop("gravityScale", "number"),
            Prop("friction", "number"),
            Prop("velocity", "Vector3"),
        }, {
            Method("AddVelocity", {Param("velocity", "Vector3")}),
            Method("AddImpulse", {Param("impulse", "Vector3")}, {},
                   "Adds impulse / mass to velocity, so heavier bodies move less. A mass of 0 or less counts as 1."),
            Method("Stop", {}, {}, "Sets velocity to zero."),
        }));

        RegisterType(Type("Model", "Static 3D model drawn at the Entity's Transform.", {
            Prop("isValid", "boolean", true),
            Prop("offset", "Vector3", false, "Local position relative to the Entity's Transform, turned with its rotation. Lets several sit at different spots on one Entity."),
            Prop("fileName", "string", false, "Model file relative to Assets, with extension (e.g. \"Models/crate.glb\"). Changing it swaps the rendered model next frame."),
            Prop("color", "Vector3", false, "RGB, each 0..1, multiplied with the model's own colours and textures. White leaves it as it is."),
            Prop("drawAsViewModel", "boolean", false, "Drawn over the world with the camera's viewModelFov, for hands and held weapons. Only shows through the camera its Entity is a child of, in first person. Casts no shadow."),
            Prop("culling", "string", false, "Which triangles aren't drawn. \"backface\" = the ones seen from behind. \"frontface\" = the ones seen from the front, so only the inside shows. \"both\" = all of them. \"none\" = every one is drawn, for thin things like leaves and cloth. Any other text is ignored."),
            Prop("shadow", "string", false, "\"outline\" = its own shape, away from Lights that cast shadows. \"blob\" = a soft dark circle on the floor under it. \"none\". Any other text is ignored."),
        }, {
            Method("ClearFileName"),
        }));

        RegisterType(Type("Light", "Lights the surfaces, sprites and models around it, on top of the sectors' own light. A closed door blocks it. What stands in a room only blocks it with castShadows.", {
            Prop("isValid", "boolean", true),
            Prop("isActive", "boolean"),
            Prop("isSpot", "boolean", false, "True: a cone the way the entity faces. False: shines every way."),
            Prop("color", "Vector3", false, "RGB, each 0..1."),
            Prop("intensity", "number", false, "How bright it is. Changing it, or the colour, costs nothing, so it is the way to flicker a light."),
            Prop("range", "number", false, "How far it shines, in world units."),
            Prop("innerAngle", "number", false, "Spot: width in degrees of the fully lit middle of the cone."),
            Prop("outerAngle", "number", false, "Spot: width in degrees of the whole cone."),
            Prop("offset", "Vector3", false, "Where it sits relative to the entity's feet, turned with its rotation."),
            Prop("castShadows", "boolean", false, "True: walls, models and sprites throw shadows in it."),
        }));

        RegisterType(Type("ParticleEmitter", "Throws out particles: small images that aren't entities, can bounce and can leave stains on walls and floors.", {
            Prop("isValid", "boolean", true),
            Prop("isPlaying", "boolean", true, "True from Play until its cycle ends or Stop. Always true once a looping one is playing, until Stop."),
            Prop("isActive", "boolean"),
            Prop("loop", "boolean", false, "Repeats its cycle until stopped. Off: one cycle, then it ends."),
            Prop("duration", "number", false, "Seconds in one cycle: a burst, then rate for this long."),
            Prop("rate", "number", false, "Particles per second during a cycle. 0 = bursts only."),
            Prop("burstMin", "integer"), Prop("burstMax", "integer"),
            Prop("offset", "Vector3"), Prop("direction", "Vector3", false, "Which way particles go, turned with the entity's rotation."),
            Prop("spread", "number", false, "Degrees either side of direction."),
            Prop("speedMin", "number"), Prop("speedMax", "number"),
            Prop("gravity", "number"), Prop("drag", "number"),
            Prop("lifetimeMin", "number"), Prop("lifetimeMax", "number"),
            Prop("sizeMin", "number"), Prop("sizeMax", "number"), Prop("sizeEnd", "number", false, "Size at the end of its life, times its start size."),
            Prop("colorStart", "Vector4"), Prop("colorEnd", "Vector4"), Prop("bounciness", "number"),
        }, {
            Method("Play", {}, {}, "Starts its cycle over: a burst, then rate for duration, repeating if it loops."),
            Method("Stop", {}, {}, "Ends the cycle. Live particles carry on."),
            Method("Emit", {Param("count", "integer?"), Param("position", "Vector3?"), Param("direction", "Vector3?")}, "integer",
                   "Fires one burst now and returns how many it made. Left out: the emitter's burst numbers, its own place, its own direction."),
        }));

        RegisterType(Type("Flipbook", "Plays a flipbook (.fpk) on one of the Entity's Sprites (or UI Sprites, on a UI entity) by swapping its textures.", {
            Prop("isValid", "boolean", true),
            Prop("isPlaying", "boolean", true, "True while frames are advancing (false when paused, stopped or a Once flipbook finished)."),
            Prop("flipbookFileName", "string", false, "The .fpk file relative to Assets, with extension (e.g. \"Animations/walk.fpk\"). Changing it rewinds to the first frame without changing whether it plays."),
            Prop("speed", "number", false, "Playback rate. 1 = the flipbook's own timing, 2 = twice as fast, 0 = frozen."),
            Prop("current", "string", true, "Name of the flipbook being shown: its name in the list, or its file's name without folder and .fpk when it isn't in the list."),
            Prop("currentIndex", "integer?", true, "Its place in the list, 1 = the top one. nil when it isn't in the list."),
        }, {
            Method("Play", {Param("flipbook", "string|number?"), Param("restart", "boolean?")}, "boolean",
                   "Plays a flipbook from the list by its name or number, a .fpk path, or the current one. Does nothing if it is already playing, unless restart is true. With Use Priority on, returns false and changes nothing while a higher one that plays once is playing. A .fpk path always plays."),
            Method("ForcePlay", {Param("flipbook", "string|number?"), Param("restart", "boolean?")}, "boolean",
                   "Like Play, but ignores priority."),
            Method("IsPlaying", {Param("flipbook", "string|number?")}, "boolean",
                   "True while that flipbook (name, number or .fpk path) is playing. Without one, the same as isPlaying."),
            Method("Pause", {}, {}, "Stops advancing frames and keeps the current one. Resume continues."),
            Method("Resume", {}, {}, "Continues from the current frame."),
            Method("Stop", {}, {}, "Stops and rewinds to the first frame, which the Sprite then shows."),
            Method("SetFrame", {Param("frameName", "string")}, {},
                   "Jumps to the frame with this name without firing its event. An unknown name is reported and changes nothing."),
            Method("GetFrame", {}, "string", "Name of the frame being shown (empty if there is no flipbook)."),
        }));

        RegisterType(Type("ModelAnimation", "Plays the animation clips of a 3D model (through a .modelanim file) on one of the Entity's Models.", {
            Prop("isValid", "boolean", true),
            Prop("isPlaying", "boolean", true, "True while the clip is moving on (false when paused, stopped or a Once clip finished)."),
            Prop("fileName", "string", false, "The .modelanim file relative to Assets, with extension (e.g. \"Models/Robot.modelanim\"). Changing it goes to the model's first clip without changing whether it plays."),
            Prop("speed", "number", false, "Playback rate. 1 = the clip's own timing, 2 = twice as fast, 0 = frozen."),
            Prop("time", "number", false, "Seconds into the clip. Setting it jumps there without running the calls in between."),
            Prop("length", "number", true, "How long the current clip is, in seconds."),
            Prop("current", "string", true, "Name of the clip being shown: its name in the list, or the clip's own when it isn't in the list."),
            Prop("clip", "string", true, "The current clip's own name in the model file."),
            Prop("currentIndex", "integer?", true, "Its place in the list, 1 = the top one. nil when it isn't in the list."),
        }, {
            Method("Play", {Param("clip", "string|number?"), Param("restart", "boolean?")}, "boolean",
                   "Plays a clip from the list by its name or number, any clip of the model by its name, or the current one. Does nothing if it is already playing, unless restart is true. With Use Priority on, returns false and changes nothing while a higher one that plays once is playing. A clip that isn't in the list always plays."),
            Method("ForcePlay", {Param("clip", "string|number?"), Param("restart", "boolean?")}, "boolean",
                   "Like Play, but ignores priority."),
            Method("IsPlaying", {Param("clip", "string|number?")}, "boolean",
                   "True while that clip (name or number) is playing. Without one, the same as isPlaying."),
            Method("Pause", {}, {}, "Stops where it is. Resume continues."),
            Method("Resume", {}, {}, "Continues from where it is."),
            Method("Stop", {}, {}, "Stops and goes back to the clip's start."),
        }));

        RegisterType(Type("PathfinderInput", "Enum: Position or Entity - see Pathfinder.input.", {
            Prop("Position", "integer", true),
            Prop("Entity", "integer", true),
        }));

        RegisterType(Type("Pathfinder", "Walks the Entity to a point or after another Entity, Doom style: along 8 directions, stepping around whatever blocks it. No baked paths.", {
            Prop("isValid", "boolean", true),
            Prop("isActive", "boolean", false, "False stops it where it is (and lets go of its Rigidbody). Same as Stop/Resume."),
            Prop("hasArrived", "boolean", true, "True while it is at its destination (within range when ranged). OnPathfinderArrived is called each time this turns true."),
            Prop("input", "PathfinderInput", true, "Position or Entity. SetDestination and SetTarget switch it."),
            Prop("destination", "Vector3", true, "Where it is heading. Following an entity: the target's position + offset, or where the target last was while it is disabled."),
            Prop("target", "Entity?", true, "The entity it follows. nil when walking to a position, or once the target is destroyed."),
            Prop("offset", "Vector3", false, "Added to the target's position on the world axes (Entity input only)."),
            Prop("speed", "number", false, "World units per second, slowed and paused by the time scale."),
            Prop("range", "number", false, "How close a ranged entity gets before it stops."),
            Prop("isAirEntity", "boolean", false, "Flies: ignores step height and drop-offs, and rises or sinks toward the destination's height."),
            Prop("isRangedEntity", "boolean", false, "Arrives once the destination is within range. See keepMovingInRange."),
            Prop("keepMovingInRange", "boolean", false, "Ranged entities: keeps walking toward it once in range, as Doom's monsters do. False stops in range."),
            Prop("canDropOff", "boolean", false, "Walks off ledges higher than its step size instead of refusing to."),
            Prop("opensDoors", "boolean", false, "A closed door in the way gets opened: the sector's Door dispatch, unless locked without the tag or Pathfinders Can Open is off."),
            Prop("facing", "PathfinderFacing", false, "What it turns to face."),
            Prop("turning", "PathfinderTurning", false, "How it turns to face where it walks."),
            Prop("chaseStep", "number", false, "Seconds per chase step (Doom: 3/35): how often it turns, and what the direction holds count."),
            Prop("holdMinSteps", "number", false, "Chase steps it holds a direction at least (Doom: 1)."),
            Prop("holdMaxSteps", "number", false, "Chase steps it holds a direction at most (Doom: 16)."),
            Prop("deadzone", "number", false, "This close on an axis counts as there (Doom: 10). Also the reach for arriving."),
            Prop("swapChance", "number", false, "Percent chance to try the shorter axis first (Doom: about 21.5)."),
            Prop("floatSpeed", "number", false, "Air only: units per second up and down (Doom: 140)."),
            Prop("floatRatio", "number", false, "Air only: changes height once the height difference times this is more than the distance (Doom: 3). 0 = always."),
            Prop("pushFriction", "number", false, "How much of a push's speed is left per tic, 1/35 of a second (Doom: 0.90625)."),
            Prop("stuckTime", "number", false, "Seconds without progress before it counts as stuck. 0 = never."),
            Prop("isMoving", "boolean", true, "True while it is walking."),
            Prop("isStuck", "boolean", true, "True once it has made no progress for stuckTime."),
            Prop("holdTimeLeft", "number", true, "Seconds left before it chooses a direction again (Doom's movecount, in seconds). 0 when it isn't holding one."),
            Prop("moveDirection", "Vector3", true, "The way it is walking, one of 8 compass directions, or zero when it isn't."),
        }, {
            Method("SetDestination", {Param("position", "Vector3")}, {},
                   "Walks to this world position (switches input to Position)."),
            Method("SetTarget", {Param("entity", "Entity"), Param("offset", "Vector3?")}, {},
                   "Follows this entity, keeping up as it moves (switches input to Entity). offset is added to its position on the world axes; left out, the current offset is kept."),
            Method("Stop", {}, {}, "Stops moving: isActive = false."),
            Method("Resume", {}, {}, "Starts moving again: isActive = true."),
            Method("Pause", {Param("seconds", "number")}, {}, "Holds still for this long, keeping an air entity's height and any push, then carries on. 0 carries on now."),
            Method("PickNewDirection", {}, {}, "Chooses a direction again at its next update."),
        }));

        RegisterType(Type("PathfinderFacing", "Enum: MoveDirection, Target or None - see Pathfinder.facing.", {
            Prop("MoveDirection", "integer", true),
            Prop("Target", "integer", true),
            Prop("None", "integer", true),
        }));

        RegisterType(Type("PathfinderTurning", "Enum: Steps45 or Snap - see Pathfinder.turning.", {
            Prop("Steps45", "integer", true),
            Prop("Snap", "integer", true),
        }));

        RegisterType(Type("MonsterAIState", "Enum: Idle, Chasing or Dead - see MonsterAI.state.", {
            Prop("Idle", "integer", true),
            Prop("Chasing", "integer", true),
            Prop("Dead", "integer", true),
        }));

        RegisterType(Type("MonsterAI", "A Doom monster's brain: notices targets by sight and sound, decides when to attack and who to fight. It never attacks: OnMeleeReady, OnMissileReady and the events of the same name are where the attack goes.", {
            Prop("isValid", "boolean", true),
            Prop("isActive", "boolean", false, "False stops it thinking."),
            Prop("state", "MonsterAIState", true, "Idle (looking and listening), Chasing or Dead."),
            Prop("health", "number", false, "It dies at 0: it stops thinking and walking and stays as a corpse. Raising it afterward doesn't bring it back."),
            Prop("walkFlipbook", "string", false, "Played on the first Flipbook while its Pathfinder walks, held while it stands still. Relative to Assets, with extension. Empty: left alone."),
            Prop("attackFlipbook", "string", false, "Played from its start when it decides to attack, until attackPause ends. Empty: left alone."),
            Prop("dieFlipbook", "string", false, "Played from its start when it dies. Empty: the flipbook just stops."),
            Prop("target", "Entity?", true, "Who it is chasing. nil while idle."),
            Prop("canSeeTarget", "boolean", true, "True when it could see its target now: range, field of view and line of sight."),
            Prop("sightFov", "number", false, "Field of view in degrees (Doom: 180)."),
            Prop("sightRange", "number", false, "How far it sees. 0 = no limit."),
            Prop("nearRange", "number", false, "Sees all around within this (Doom: 64)."),
            Prop("lookInterval", "number", false, "Seconds between looks while idle (Doom: 10/35)."),
            Prop("chaseStep", "number", false, "Seconds per decision while chasing (Doom: 3/35)."),
            Prop("reactionTime", "number", false, "Seconds chasing before its first missile (Doom: 24/35)."),
            Prop("meleeRange", "number", false, "Melee reach, plus the target's radius (Doom: 44)."),
            Prop("missileMinRange", "number", false, "No missile closer than this. 0 = no limit."),
            Prop("missileMaxRange", "number", false, "No missile further than this. 0 = no limit."),
            Prop("missileDistanceOffset", "number", false, "Taken off the distance before the missile roll (Doom: 64). 128 more without a melee attack."),
            Prop("missileDistanceScale", "number", false, "Then multiplied: lower fires more (Doom: 1, the Cyberdemon's 0.5)."),
            Prop("missileDistanceCap", "number", false, "At most this many of 256 rolls fail (Doom: 200)."),
            Prop("attackPause", "number", false, "Seconds it stands still after deciding to attack."),
            Prop("painChance", "number", false, "Percent chance Hurt causes pain (the Imp's 78.4)."),
            Prop("painPause", "number", false, "Seconds it stands still in pain."),
            Prop("targetLockTime", "number", false, "Seconds a new attacker can't turn it (Doom's threshold: 300/35)."),
            Prop("activeChance", "number", false, "Percent chance per chase step of OnActive (Doom: about 1.17)."),
            Prop("hasMelee", "boolean"),
            Prop("hasMissile", "boolean"),
            Prop("hearing", "boolean", false, "Wakes on a Noise Alert."),
            Prop("ambush", "boolean", false, "A noise only wakes it with the target in sight (Doom's Ambush flag)."),
            Prop("aggressive", "boolean", false, "Attacks while walking, with no gap between attacks (Doom's -fast)."),
            Prop("infights", "boolean", false, "Hurt turns it on its attacker."),
            Prop("drivePathfinder", "boolean", false, "Sends this entity's Pathfinder after the target and holds it while idle."),
            Prop("faceTargetOnAttack", "boolean", false, "Turns to the target when it attacks."),
        }, {
            Method("Wake", {Param("target", "Entity")}, {}, "Starts chasing target, or switches to it if already chasing."),
            Method("Sleep", {}, {}, "Back to idle, target forgotten."),
            Method("Hurt", {Param("attacker", "Entity?"), Param("damage", "number?")}, {}, "Takes damage off its health (none if left out). At 0 it dies and OnDeath runs. Otherwise rolls painChance for OnPain, and turns it on attacker unless locked on another target."),
        }));

        RegisterType(Type("Collider", "Sphere, capsule, box or model-shaped collision volume. It is the body for every physics contact.", {
            Prop("isValid", "boolean", true),
            Prop("offset", "Vector3", false, "Local position of the collider's bottom relative to the Entity's Transform, multiplied by its scale and turned with its rotation. Lets several sit at different spots on one Entity."),
            Prop("type", "ColliderType"),
            Prop("isActive", "boolean"),
            Prop("isTrigger", "boolean"),
            Prop("scale", "Vector3", false, "Size in world units, multiplied by the Transform's scale. Box: full extents. Sphere: scale.x is the radius (times Transform scale.x). Capsule: scale.x is the radius (times Transform scale.x), scale.y the total height (times Transform scale.y). Mesh: not used."),
            Prop("stepSize", "number", false, "Max step-up height in world units, not scaled by the Transform."),
            Prop("maxSlope", "number", false, "Steepest floor in degrees the collider can stand on. Steeper floors aren't ground: the body slides down."),
            Prop("meshFile", "string", false, "Mesh only: the model file it takes its shape from, relative to Assets, with extension (e.g. \"Models/house_collision.glb\"). Empty uses the Entity's first Model."),
            Prop("simplify", "integer", false, "Mesh only: percent of its triangles to leave out, 0 to 99. Changing it rebuilds the shape, which can take a moment for a detailed model."),
        }));

        RegisterType(Type("PlayerController", "Player movement/look component, in first or third person.", {
            Prop("isValid", "boolean", true),
            Prop("isActive", "boolean"),
            Prop("speed", "number"),
            Prop("runningSpeed", "number"),
            Prop("strafeSpeed", "number", false, "Top speed sideways while walking. Forward and side speeds add up, like Doom."),
            Prop("runningStrafeSpeed", "number", false, "Top speed sideways while running."),
            Prop("canOnlyRunForwards", "boolean", false, "When true, the run key only works while the forward key is held."),
            Prop("alwaysRun", "boolean", false, "When true, the player runs without the run key, and holding it walks."),
            Prop("canJump", "boolean", false, "When false, the jump key does nothing."),
            Prop("jumpPower", "number"),
            Prop("eyeHeight", "number", false, "Not used while cameraEntity is set: cameraOffset.y is the height then."),
            Prop("cameraEntity", "Entity?", false, "The entity with the Camera the player sees through, kept in the player's eye. nil when the Camera is on the player itself. "
                                                   "Setting it takes where that entity is now as its place on the player."),
            Prop("cameraOffset", "Vector3", false, "Where cameraEntity sits from the player, turning with the view: y up, z ahead, x to the left. Starts as where it was placed."),
            Prop("view", "PlayerView", false, "PlayerView.FirstPerson, or PlayerView.ThirdPerson: the camera circles the player from behind. Can change at any time."),
            Prop("cameraDistance", "number", false, "Third person: how far behind the player the camera is. Walls bring it closer."),
            Prop("cameraHeight", "number", false, "Third person: how far above the eye the point the camera circles is."),
            Prop("shoulderOffset", "number", false, "Third person: how far to the player's right that point is. Negative is left."),
            Prop("cameraCollision", "boolean", false, "Third person: when true, the camera comes closer rather than going into walls."),
            Prop("bodyFacing", "PlayerBodyFacing", false, "Third person: PlayerBodyFacing.Camera turns the Entity to where the camera looks, PlayerBodyFacing.Movement to where it walks."),
            Prop("turnSpeed", "number", false, "Third person, facing the movement: degrees a second. 0 turns at once."),
            Prop("turnBodyWithView", "boolean", false, "First person: the Entity turns with the view."),
            Prop("hideOwnBody", "boolean", false, "First person: the player doesn't see its own Entity's Sprites and Models."),
            Prop("idleAnimation", "string", false, "The name of the row of the Entity's first Flipbook played while standing. \"\" = none."),
            Prop("walkAnimation", "string"),
            Prop("runAnimation", "string", false, "\"\" uses walkAnimation."),
            Prop("crouchAnimation", "string"),
            Prop("crouchWalkAnimation", "string", false, "\"\" uses crouchAnimation."),
            Prop("jumpAnimation", "string"),
            Prop("fallAnimation", "string", false, "\"\" uses jumpAnimation."),
            Prop("interactAnimation", "string", false, "Played when the use key is pressed. The others wait until it ends."),
            Prop("viewBob", "boolean", false, "Doom's view bob: the camera rises and falls while walking on the ground."),
            Prop("viewBobAmount", "number", false, "How far the view bob moves the camera up and down, in world units. Doom: 8."),
            Prop("viewBobSpeed", "number", false, "View bobs a second. Doom: 1.75."),
            Prop("airJumps", "number", false, "How many more times the player can jump before landing. 1 = double jump."),
            Prop("airJumpPower", "number", false, "Upward speed of a jump made in the air."),
            Prop("stayOnSteps", "boolean", false, "When true, walking down stairs keeps the player on the steps, for drops up to the collider's step size. When false, walking off a step is a fall."),
            Prop("variableJumpHeight", "boolean", false, "When true, letting go of the jump key early makes a shorter jump."),
            Prop("shortJumpMultiplier", "number", false, "What the upward speed is multiplied by when the jump key is let go early."),
            Prop("canCrouch", "boolean", false, "When true, the crouch key lowers the view and the collider."),
            Prop("toggleCrouch", "boolean", false, "When true, one press crouches and the next stands up."),
            Prop("crouchHeight", "number", false, "Height while crouched, as a share of the standing height (eyes and colliders)."),
            Prop("crouchSpeed", "number", false, "Top speed while crouched, in every direction, in units per second. The run key doesn't change it."),
            Prop("crouchTime", "number", false, "Seconds to go all the way down or up."),
            Prop("strafeTilt", "boolean", false, "The view leans to the side the player is moving to."),
            Prop("strafeTiltAmount", "number", false, "Degrees of lean at strafeSpeed. Negative leans the other way."),
            Prop("turnTilt", "boolean", false, "The view leans into turns made with the mouse."),
            Prop("turnTiltAmount", "number", false, "Degrees of lean when turning a full circle a second or faster."),
            Prop("tiltSpeed", "number", false, "How quickly the strafe, turn and fall tilts follow the movement."),
            Prop("sideBob", "boolean", false, "The view also swings left and right while walking."),
            Prop("sideBobAmount", "number", false, "How far the view swings to each side at full speed, in world units."),
            Prop("fallTilt", "boolean", false, "The view tips up while rising and down while falling."),
            Prop("fallTiltAmount", "number", false, "Degrees of tip at fullFallSpeed. Negative tips the other way."),
            Prop("fallSway", "boolean", false, "The view wobbles while falling, more the faster the fall."),
            Prop("fallSwayAmount", "number", false, "Degrees of wobble at fullFallSpeed."),
            Prop("fallSwaySpeed", "number", false, "Wobbles a second."),
            Prop("landingKick", "boolean", false, "The view nods down when landing, more after a faster fall."),
            Prop("landingKickAmount", "number", false, "Degrees of nod when landing at fullFallSpeed or faster."),
            Prop("landingKickSpeed", "number", false, "How quickly the nod plays."),
            Prop("fullFallSpeed", "number", false, "The falling speed where the falling and landing effects reach their full amounts."),
            Prop("runFov", "boolean", false, "The view widens while running. camera.fov itself doesn't change."),
            Prop("runFovAmount", "number", false, "Degrees added to the camera's fov at full running speed."),
            Prop("runFovSpeed", "number", false, "How quickly the view widens and narrows."),
            Prop("isCrouching", "boolean", true, "Down, or on the way down or up."),
            Prop("friction", "number", false, "Per second: how quickly the horizontal velocity closes in on the velocity the keys ask for. Each second the gap shrinks to e^-friction of itself. Doom: 3.445."),
            Prop("airControl", "number", false, "Multiplies friction while airborne. 1 = full control, 0 = none (Doom)."),
            Prop("sensitivityX", "number"),
            Prop("sensitivityY", "number"),
            Prop("velocity", "Vector3", true),
            Prop("currentSpeed", "number", true),
            Prop("currentEyeHeight", "number", true, "eyeHeight, lowered while crouching, plus this frame's view bob: where the camera is drawn from."),
        }));

        RegisterType(Type("Camera", "Perspective camera component.", {
            Prop("isValid", "boolean", true),
            Prop("isActive", "boolean"),
            Prop("yaw", "number"),
            Prop("pitch", "number"),
            Prop("fov", "number"),
            Prop("aspectRatio", "number"),
            Prop("nearPlane", "number"),
            Prop("farPlane", "number"),
            Prop("viewModelFov", "number", false, "Vertical field of view, in degrees, of the models under this camera with drawAsViewModel on."),
            Prop("viewModelDrawOrder", "integer", false, "Where those models come in the UI's draw order: UISprites and UITexts with a lower drawOrder are behind them."),
            Prop("positionOffset", "Vector3", false, "Added to where the view is drawn from, on the world axes. Raycast and GetEyePosition don't include it."),
            Prop("rotationOffset", "Vector3", false, "Degrees added to where the view looks: x up, y yaw, z leans right. yaw, pitch, forward and Raycast don't include it."),
            Prop("forward", "Vector3", true, "Updated when a frame is drawn. Camera:Raycast uses yaw/pitch directly instead."),
            Prop("target", "Vector3", true),
        }, {
            Method("Raycast", {Param("length", "number?"), Param("requireCollider", "boolean?"), Param("rayType", "RayType?"),
                               Param("requiredTags", "string[]?"), Param("ignoredTags", "string[]?")}, "table",
                   "Shoots a ray from GetEyePosition() (in third person, from beside the player) through the middle of the screen, ignoring this camera's own entity (for a player's cameraEntity, the player). "
                   "length defaults to farPlane, requireCollider to false. A rayType other than RayType.General (the default) "
                   "fires the Receive Ray events of what it hits, with this camera's entity (or that player) as the instigator. "
                   "requiredTags and ignoredTags work as in Game.Raycast. "
                   "Returns nil on a miss, else the same table as Game.Raycast."),
            Method("GetEyePosition", {}, "Vector3",
                   "Where the camera sees from: the Transform position, raised by eyeHeight when the entity has an active PlayerController. "
                   "For a player's cameraEntity, the player's eye without the view bob and smooth steps."),
            Method("ViewModelToWorld", {Param("point", "Vector3")}, "Vector3",
                   "The world point that shows at the same place on screen as `point` on a view model, just as far away. For starting tracers, "
                   "smoke or sparks in the world at a held weapon's muzzle: view models have their own field of view, so the two differ."),
            Method("WorldToScreen", {Param("point", "Vector3")}, "Vector2?",
                   "Where `point` appears on screen, normalized: (0, 0) top-left, (1, 1) bottom-right, like UITransform anchors. "
                   "Values outside 0..1 are off screen. nil when the point is behind the camera."),
            Method("ScreenToRay", {Param("x", "number"), Param("y", "number")}, "Vector3, Vector3",
                   "Returns origin, direction of the ray from the eye through screen point (x, y) (normalized, like WorldToScreen). "
                   "Feed them to Game.Raycast."),
        }));

        RegisterType(Type("UITransform", "Anchor/pivot-based transform for UI elements. With a UI entity as its parent (Entity:SetParent), the anchors are fractions of the parent instead of the screen.", {
            Prop("isValid", "boolean", true),
            Prop("anchorMin", "Vector2"),
            Prop("anchorMax", "Vector2"),
            Prop("pivot", "Vector2"),
            Prop("position", "Vector2", false, "Offset from the anchor in pixels, or in pixels at the UI Reference Height when the project's Scale UI With Screen is on."),
            Prop("scale", "Vector2", false, "Size, in the same pixels as position. Ignored on an axis whose anchors are apart."),
            Prop("rotation", "number", false, "Degrees, on top of the parent's."),
            Prop("opacity", "number", false, "0..1, multiplied with everything this Entity and its UI children draw."),
            Prop("resolvedPosition", "Vector2", true, "Final on-screen position after anchor/pivot resolution."),
            Prop("resolvedSize", "Vector2", true),
            Prop("resolvedRotation", "number", true, "Its rotation with its parents' added."),
            Prop("resolvedOpacity", "number", true, "Its opacity with its parents' multiplied in."),
        }));

        RegisterType(Type("UIFillMode", "Enum: None, Horizontal, Vertical or Radial - see UISprite.fillMode.", {
            Prop("None", "integer", true),
            Prop("Horizontal", "integer", true),
            Prop("Vertical", "integer", true),
            Prop("Radial", "integer", true),
        }));

        RegisterType(Type("UIFillOrigin", "Enum: Left, Right, Bottom or Top - see UISprite.fillOrigin.", {
            Prop("Left", "integer", true),
            Prop("Right", "integer", true),
            Prop("Bottom", "integer", true),
            Prop("Top", "integer", true),
        }));

        RegisterType(Type("UITextAlignX", "Enum: Left, Center or Right - see UIText.alignX.", {
            Prop("Left", "integer", true),
            Prop("Center", "integer", true),
            Prop("Right", "integer", true),
        }));

        RegisterType(Type("UITextAlignY", "Enum: Top, Middle or Bottom - see UIText.alignY.", {
            Prop("Top", "integer", true),
            Prop("Middle", "integer", true),
            Prop("Bottom", "integer", true),
        }));

        RegisterType(Type("UISprite", "A UI element's texture.", {
            Prop("isValid", "boolean", true),
            Prop("textureIndex", "string", false, "The image's path relative to Assets, with extension (e.g. \"Textures/UI/icon.png\"). \"\" = a solid rectangle of color, or nothing if fillWhenEmpty is false."),
            Prop("color", "Vector4", false, "RGBA, multiplied with the texture. 1 leaves it as it is, above 1 brightens it. Alpha below 1 makes the image see-through."),
            Prop("isActive", "boolean", false, "false = not drawn."),
            Prop("drawOrder", "integer", false, "Higher draws on top of lower, across all UI. UITexts share the same order; with equal numbers the text is on top."),
            Prop("fillWhenEmpty", "boolean", false, "false = nothing is drawn while there's no texture."),
            Prop("fillMode", "UIFillMode", false, "Draws only part of the image, for bars and cooldowns: Horizontal, Vertical or Radial. None = all of it."),
            Prop("fillOrigin", "UIFillOrigin", false, "The side the fill starts from: Left or Right for Horizontal, Bottom or Top for Vertical, any for Radial."),
            Prop("fillClockwise", "boolean", false, "Which way a Radial fill goes round."),
            Prop("fillAmount", "number", false, "How much is drawn, 0..1. Not used while the fill follows an event variable (Fill From Variable, set in the editor)."),
            Prop("fillMax", "number", false, "The variable's value that is a full image, when the fill follows an event variable without a max variable."),
            Prop("keepAspect", "boolean", false, "Draws the texture in its own proportions, centred in the rectangle. Not used while tiled."),
            Prop("tiled", "boolean", false, "Repeats the texture instead of stretching it."),
            Prop("tileScale", "number", false, "The size of one tile, times the texture's own size."),
            Prop("flipX", "boolean", false, "Mirrors the texture left to right."),
            Prop("flipY", "boolean", false, "Mirrors the texture top to bottom."),
            Prop("scrollSpeed", "Vector2", false, "Slides the texture, in textures per second, right and down. Goes on while the game is paused."),
        }));

        RegisterType(Type("UIButton", "Makes a UI element clickable. Each state tints the Entity's first UISprite and can swap its texture.", {
            Prop("isValid", "boolean", true),
            Prop("interactable", "boolean", false, "false = no events or callbacks, drawn with the disabled look. It still blocks clicks to buttons under it."),
            Prop("isHovered", "boolean", true, "The cursor is over it, and it is the topmost button there."),
            Prop("isPressed", "boolean", true, "Clicked, and the left mouse button hasn't been let go yet."),
            Prop("normalColor", "Vector4", false, "RGBA, each 0..1, multiplied with the UISprite's color when nothing is happening."),
            Prop("hoverColor", "Vector4", false, "Multiplied with the UISprite's color while the cursor is over it."),
            Prop("pressedColor", "Vector4", false, "Multiplied with the UISprite's color while it is held down."),
            Prop("disabledColor", "Vector4", false, "Multiplied with the UISprite's color while interactable is false."),
            Prop("normalTexture", "string", false, "Drawn instead of the UISprite's texture in that state. \"\" = the sprite's own texture."),
            Prop("hoverTexture", "string", false),
            Prop("pressedTexture", "string", false),
            Prop("disabledTexture", "string", false),
            Prop("hoverSound", "string", false, "Played when the cursor comes onto it, while interactable. The sound's path relative to Assets, with extension. \"\" = none."),
            Prop("clickSound", "string", false, "Played when it is clicked, while interactable. \"\" = none."),
        }));

        RegisterType(Type("UIToggle", "A button that stays on or off. A click flips state. It gets the same callbacks as a UIButton, and has two sets of looks, off and on. Each tints the Entity's first UISprite and can swap its texture.", {
            Prop("isValid", "boolean", true),
            Prop("state", "boolean", false, "On (true) or off. Setting it writes its event variable (1 or 0) and, when it changed, fires the Toggle Set True / Toggle Set False events."),
            Prop("interactable", "boolean", false, "false = no events or callbacks from the mouse, drawn with the disabled look. state still works from Lua. It still blocks clicks to buttons under it."),
            Prop("isHovered", "boolean", true, "The cursor is over it, and it is the topmost button there."),
            Prop("isPressed", "boolean", true, "Clicked, and the left mouse button hasn't been let go yet."),
            Prop("offNormalColor", "Vector4", false, "While off: RGBA, each 0..1, multiplied with the UISprite's color when nothing is happening."),
            Prop("offHoverColor", "Vector4", false, "While off, with the cursor over it."),
            Prop("offPressedColor", "Vector4", false, "While off and held down."),
            Prop("offDisabledColor", "Vector4", false, "While off, with interactable false."),
            Prop("offNormalTexture", "string", false, "Drawn instead of the UISprite's texture while off. \"\" = the sprite's own texture."),
            Prop("offHoverTexture", "string", false, "\"\" = offNormalTexture."),
            Prop("offPressedTexture", "string", false, "\"\" = offNormalTexture."),
            Prop("offDisabledTexture", "string", false, "\"\" = offNormalTexture."),
            Prop("onNormalColor", "Vector4", false, "While on: RGBA, each 0..1, multiplied with the UISprite's color when nothing is happening."),
            Prop("onHoverColor", "Vector4", false, "While on, with the cursor over it."),
            Prop("onPressedColor", "Vector4", false, "While on and held down."),
            Prop("onDisabledColor", "Vector4", false, "While on, with interactable false."),
            Prop("onNormalTexture", "string", false, "Drawn instead of the UISprite's texture while on. \"\" = the off texture."),
            Prop("onHoverTexture", "string", false, "\"\" = onNormalTexture, or the off texture without one."),
            Prop("onPressedTexture", "string", false, "\"\" = onNormalTexture, or the off texture without one."),
            Prop("onDisabledTexture", "string", false, "\"\" = onNormalTexture, or the off texture without one."),
            Prop("hoverSound", "string", false, "Played when the cursor comes onto it, while interactable. The sound's path relative to Assets, with extension. \"\" = none."),
            Prop("clickSound", "string", false, "Played when it is clicked, while interactable. \"\" = none."),
        }));

        RegisterType(Type("UIText", "A UI element's text label.", {
            Prop("isValid", "boolean", true),
            Prop("text", "string", false, "UTF-8. A new line (\\n) starts a new line of text. Not shown while the text shows an event variable (set in the editor): it is shown again if the variable is removed."),
            Prop("prefix", "string", false, "Shown before the event variable's value, when the text shows one."),
            Prop("suffix", "string", false, "Shown after the event variable's value, when the text shows one."),
            Prop("font", "string", false, "The font file's path relative to Assets, with extension (e.g. \"Fonts/title.ttf\"). \"\" = the engine's default font."),
            Prop("fontSize", "number", false, "Glyph size in pixels at the project's UI Reference Height; scales with the window height. 0 or less hides the text."),
            Prop("color", "Vector4", false, "RGBA, each 0..1. Alpha below 1 makes the text see-through."),
            Prop("drawOrder", "integer", false, "Higher draws on top of lower, in one order with the UISprites. With equal numbers the text is on top."),
            Prop("alignX", "UITextAlignX", false, "Where the lines sit in the rectangle: Left, Center or Right."),
            Prop("alignY", "UITextAlignY", false, "Where the text sits in the rectangle: Top, Middle or Bottom."),
            Prop("wordWrap", "boolean", false, "Starts a new line between words where one would be wider than the rectangle."),
            Prop("shrinkToFit", "boolean", false, "Draws at the largest size up to fontSize that fits the rectangle."),
            Prop("shadow", "boolean", false, "Draws a shadow under the text."),
            Prop("shadowColor", "Vector4", false, "RGBA, each 0..1. Its alpha is multiplied with the text's."),
            Prop("shadowOffset", "Vector2", false, "Right and down, in pixels at the UI Reference Height."),
            Prop("outline", "boolean", false, "Draws an outline around the text."),
            Prop("outlineColor", "Vector4", false, "RGBA, each 0..1. Its alpha is multiplied with the text's."),
            Prop("outlineThickness", "number", false, "In pixels at the UI Reference Height."),
        }));

        RegisterType(Type("HeightMode", "Enum: Free, Floor or Ceiling - see Transform.heightMode.", {
            Prop("Free", "integer", true),
            Prop("Floor", "integer", true),
            Prop("Ceiling", "integer", true),
        }));

        RegisterType(Type("Transform", "Position/rotation/scale in world space.", {
            Prop("isValid", "boolean", true),
            Prop("position", "Vector3"),
            Prop("rotation", "Vector4", false, "Quaternion, stored as (x, y, z, w)."),
            Prop("scale", "Vector3", false, "A multiplier, 1 = as authored: a Sprite's picture at its pixel size, a Model at 64 units, a Collider at its own size."),
            Prop("localPosition", "Vector3", false, "Position relative to the parent (Entity:SetParent): turned and scaled with it. The same as position without a parent."),
            Prop("localRotation", "Vector4", false, "Rotation relative to the parent, a quaternion (x, y, z, w). The same as rotation without a parent."),
            Prop("localScale", "Vector3", false, "Scale relative to the parent: multiplied by the parent's. The same as scale without a parent."),
            Prop("relativeHeight", "number", false, "Height of the lowest collider's bottom above the current sector floor."),
            Prop("sectorIndex", "integer", true),
            Prop("heightMode", "HeightMode", false, "What holds the height without a Rigidbody: Free (the position), Floor (feet on the floor under it) or Ceiling (its top against the ceiling). Applied every frame, after scripts, so a position.y write is put back. Ignored while it has a Rigidbody."),
            Prop("isDirty", "boolean"),
            Prop("forward", "Vector3", true, "Unit vector the entity faces (local +Z), from rotation."),
            Prop("right", "Vector3", true, "Unit vector to the entity's right, from rotation."),
            Prop("up", "Vector3", true, "Unit vector out of the top of the entity (local +Y), from rotation."),
        }, {
            Method("AddPosition", {Param("position", "Vector3")}),
            Method("LookAt", {Param("point", "Vector3"), Param("yawOnly", "boolean?")}, {},
                   "Turns the entity so its local +Z faces a world point. yawOnly (default true) only turns left/right; false also tilts up/down."),
            Method("LookDirection", {Param("direction", "Vector3"), Param("yawOnly", "boolean?")}, {},
                   "Turns the entity so its local +Z faces along a direction. yawOnly (default true) only turns left/right; false also tilts up/down."),
            Method("DistanceTo", {Param("target", "Entity|Vector3")}, "number", "Straight-line distance to an entity's position or a point."),
            Method("DistanceTo2D", {Param("target", "Entity|Vector3")}, "number", "Like DistanceTo, but ignores height (y)."),
            Method("DirectionTo", {Param("target", "Entity|Vector3")}, "Vector3",
                   "Unit vector toward an entity's position or a point. Zero when the target is on top of this transform."),
            Method("DirectionTo2D", {Param("target", "Entity|Vector3")}, "Vector3",
                   "Like DirectionTo, but flat: y is 0. Handy for LookDirection and ground movement."),
        }));

        RegisterType(Type("Sprite", "Billboard/multi-directional sprite component.", {
            Prop("isValid", "boolean", true),
            Prop("offset", "Vector3", false, "Local position relative to the Entity's Transform, turned with its rotation. Lets several sit at different spots on one Entity."),
            Prop("size", "Vector2", true, "World width (x) and height (y) as drawn: the first picture's pixel size over the project's texels per unit, times the Transform's scale x and y."),
            Prop("isActive", "boolean", false, "false = not drawn."),
            Prop("sideCount", "integer", false, "0 = single, 1 = 8-sided (45 deg steps), 2 = 4-sided (90 deg steps). Other values are ignored."),
            Prop("color", "Vector4"),
            Prop("shadow", "string", false, "\"outline\" = its own shape, away from Lights that cast shadows. \"blob\" = a soft dark circle on the floor under it. \"none\". Any other text is ignored."),
            Prop("northTextureFileName", "string"),
            Prop("northEastTextureFileName", "string"),
            Prop("eastTextureFileName", "string"),
            Prop("southEastTextureFileName", "string"),
            Prop("southTextureFileName", "string"),
            Prop("southWestTextureFileName", "string"),
            Prop("westTextureFileName", "string"),
            Prop("northWestTextureFileName", "string"),
        }, {
            Method("GetTextureFileName", {Param("slot", "integer")}, "string"),
            Method("SetTextureFileName", {Param("slot", "integer"), Param("fileName", "string")}),
            Method("ClearTextureFileName", {Param("slot", "integer")}),
            Method("ClearAllTextureFileNames"),
        }));
    }
}

namespace {
    Vector3 EntityPosition(const ScriptEntity& entity) {
        const ComponentTransform* transform = entity.GetTransform().GetComponent();
        if (transform == nullptr) throw luau::error("Entity has no Transform");
        return transform->position;
    }
}

void LuaScriptSystem::RegisterComponentBindings(luau::state& lua) {
    RegisterComponentMetadata();

    lua.new_enum( "ColliderType","Sphere", COLLIDERTYPE_SPHERE, "Box", COLLIDERTYPE_BOX, "Capsule", COLLIDERTYPE_CAPSULE, "Mesh", COLLIDERTYPE_MESH);
    lua.new_enum("PlayerView",
                 "FirstPerson", static_cast<int>(PlayerView::FIRST_PERSON),
                 "ThirdPerson", static_cast<int>(PlayerView::THIRD_PERSON));
    lua.new_enum("PlayerBodyFacing",
                 "Camera", static_cast<int>(PlayerBodyFacing::CAMERA),
                 "Movement", static_cast<int>(PlayerBodyFacing::MOVEMENT));
    lua.new_enum("HeightMode",
                 "Free", static_cast<int>(HeightMode::FREE),
                 "Floor", static_cast<int>(HeightMode::FLOOR),
                 "Ceiling", static_cast<int>(HeightMode::CEILING));
    lua.new_enum("PathfinderInput",
                 "Position", static_cast<int>(PathfinderInput::POSITION),
                 "Entity", static_cast<int>(PathfinderInput::ENTITY));
    lua.new_enum("PathfinderFacing",
                 "MoveDirection", static_cast<int>(PathfinderFacing::MOVE_DIRECTION),
                 "Target", static_cast<int>(PathfinderFacing::TARGET),
                 "None", static_cast<int>(PathfinderFacing::NONE));
    lua.new_enum("PathfinderTurning",
                 "Steps45", static_cast<int>(PathfinderTurning::STEPS_45),
                 "Snap", static_cast<int>(PathfinderTurning::SNAP));
    lua.new_enum("MonsterAIState",
                 "Idle", static_cast<int>(MonsterAIState::IDLE),
                 "Chasing", static_cast<int>(MonsterAIState::CHASING),
                 "Dead", static_cast<int>(MonsterAIState::DEAD));

    lua.new_usertype<ScriptAudioSource>(
        "AudioSource",

        "offset", luau::property(&ScriptAudioSource::GetOffset, &ScriptAudioSource::SetOffset),

        "isValid", luau::property(
            &ScriptAudioSource::IsValid
        ),

        "name", luau::property(
            &ScriptAudioSource::GetName
        ),

        "soundFileName", luau::property(
            &ScriptAudioSource::GetSoundFileName,
            &ScriptAudioSource::SetSoundFileName
        ),

        "ClearSoundFileName",
        &ScriptAudioSource::ClearSoundFileName,

        "pitch", luau::property(
            &ScriptAudioSource::GetPitch,
            &ScriptAudioSource::SetPitch
        ),

        "gain", luau::property(
            &ScriptAudioSource::GetGain,
            &ScriptAudioSource::SetGain
        ),

        "looping", luau::property(
            &ScriptAudioSource::GetLooping,
            &ScriptAudioSource::SetLooping
        ),

        "playOnStart", luau::property(
            &ScriptAudioSource::GetPlayOnStart,
            &ScriptAudioSource::SetPlayOnStart
        ),

        "referenceDistance", luau::property(
            &ScriptAudioSource::GetReferenceDistance,
            &ScriptAudioSource::SetReferenceDistance
        ),

        "maxDistance", luau::property(
            &ScriptAudioSource::GetMaxDistance,
            &ScriptAudioSource::SetMaxDistance
        ),

        "rollOffFactor", luau::property(
            &ScriptAudioSource::GetRollOffFactor,
            &ScriptAudioSource::SetRollOffFactor
        ),

        "innerConeAngle", luau::property(
            &ScriptAudioSource::GetInnerConeAngle,
            &ScriptAudioSource::SetInnerConeAngle
        ),

        "outerConeAngle", luau::property(
            &ScriptAudioSource::GetOuterConeAngle,
            &ScriptAudioSource::SetOuterConeAngle
        ),

        "outerGain", luau::property(
            &ScriptAudioSource::GetOuterGain,
            &ScriptAudioSource::SetOuterGain
        ),

        "Play", &ScriptAudioSource::PlaySound,
        "Stop", &ScriptAudioSource::StopSound,
        "Pause", &ScriptAudioSource::PauseSound,
        "Resume", &ScriptAudioSource::ResumeSound,
        "IsPlaying", &ScriptAudioSource::IsPlaying,

        "SetSourcePosition",
        &ScriptAudioSource::SetSourcePosition
    );

    RegisterGameplayComponentBindings(lua); // LuaGameplayComponentBindings.cpp
    RegisterCharacterComponentBindings(lua); // LuaCharacterComponentBindings.cpp

    RegisterUIComponentBindings(lua); // LuaUIComponentBindings.cpp

    lua.new_usertype<ScriptTransform>(
        "Transform",

        "isValid", luau::property(&ScriptTransform::IsValid),

        "position", luau::property(
            &ScriptTransform::GetPosition,
            &ScriptTransform::SetPosition
        ),

        "rotation", luau::property(
            &ScriptTransform::GetRotation,
            &ScriptTransform::SetRotation
        ),

        "scale", luau::property(
            &ScriptTransform::GetScale,
            &ScriptTransform::SetScale
        ),

        "localPosition", luau::property(
            &ScriptTransform::GetLocalPosition,
            &ScriptTransform::SetLocalPosition
        ),

        "localRotation", luau::property(
            &ScriptTransform::GetLocalRotation,
            &ScriptTransform::SetLocalRotation
        ),

        "localScale", luau::property(
            &ScriptTransform::GetLocalScale,
            &ScriptTransform::SetLocalScale
        ),

        "relativeHeight", luau::property(
            &ScriptTransform::GetRelativeHeight,
            &ScriptTransform::SetRelativeHeight
        ),

        "sectorIndex", luau::property(&ScriptTransform::GetSectorIndex),

        "heightMode", luau::property(
            &ScriptTransform::GetHeightMode,
            &ScriptTransform::SetHeightMode
        ),

        "isDirty", luau::property(
            &ScriptTransform::GetIsDirty,
            &ScriptTransform::SetIsDirty
        ),

        "forward", luau::property(&ScriptTransform::GetForward),
        "right", luau::property(&ScriptTransform::GetRight),
        "up", luau::property(&ScriptTransform::GetUp),

        "AddPosition", &ScriptTransform::AddPosition,

        "LookAt", [](const ScriptTransform& self, const Vector3& point, const luau::optional<bool> yawOnly) {
            self.LookAt(point, yawOnly.value_or(true));
        },

        "LookDirection", [](const ScriptTransform& self, const Vector3& direction, const luau::optional<bool> yawOnly) {
            self.LookDirection(direction, yawOnly.value_or(true));
        },

        // Each takes a point or an Entity (meaning its position).
        "DistanceTo", luau::overload(
            &ScriptTransform::DistanceTo,
            [](const ScriptTransform& self, const ScriptEntity& e) { return self.DistanceTo(EntityPosition(e)); }
        ),
        "DistanceTo2D", luau::overload(
            &ScriptTransform::DistanceTo2D,
            [](const ScriptTransform& self, const ScriptEntity& e) { return self.DistanceTo2D(EntityPosition(e)); }
        ),
        "DirectionTo", luau::overload(
            &ScriptTransform::DirectionTo,
            [](const ScriptTransform& self, const ScriptEntity& e) { return self.DirectionTo(EntityPosition(e)); }
        ),
        "DirectionTo2D", luau::overload(
            &ScriptTransform::DirectionTo2D,
            [](const ScriptTransform& self, const ScriptEntity& e) { return self.DirectionTo2D(EntityPosition(e)); }
        )
    );

    lua.new_usertype<ScriptSprite>(
        "Sprite",

        "offset", luau::property(&ScriptSprite::GetOffset, &ScriptSprite::SetOffset),

        // World width and height as drawn: the picture's size times the
        // Transform's scale (MapQueries::SpriteWorldSize).
        "size", luau::property([](const ScriptSprite& sprite) -> Vector2 {
            const ComponentSprite* component = sprite.GetComponent();
            const ComponentTransform* transform = component != nullptr ? sprite.level->transforms.Get(component->ownerID) : nullptr;
            if (transform == nullptr) return {0.0f, 0.0f};
            return MapQueries::SpriteWorldSize(*component, *transform);
        }),

        "isValid", luau::property(&ScriptSprite::IsValid),

        "isActive", luau::property(
            &ScriptSprite::GetIsActive,
            &ScriptSprite::SetIsActive
        ),

        "sideCount", luau::property(
            &ScriptSprite::GetSideCount,
            &ScriptSprite::SetSideCount
        ),

        "color", luau::property(
            &ScriptSprite::GetColor,
            &ScriptSprite::SetColor
        ),

        "shadow", luau::property(
            [](const ScriptSprite& sprite) -> std::string {
                const ComponentSprite* component = sprite.GetComponent();
                return component == nullptr ? "" : SHADOW_MODE_NAMES[static_cast<int>(component->shadow)];
            },
            [](const ScriptSprite& sprite, const std::string& name) {
                if (ComponentSprite* component = sprite.GetComponent()) SetShadowModeByName(component->shadow, name);
            }
        ),

        "GetTextureFileName",
        &ScriptSprite::GetTextureFileName,

        "SetTextureFileName",
        &ScriptSprite::SetTextureFileName,

        "ClearTextureFileName",
        &ScriptSprite::ClearTextureFileName,

        "ClearAllTextureFileNames",
        &ScriptSprite::ClearAllTextureFileNames,

        "northTextureFileName", luau::property(
            &ScriptSprite::GetNorthTextureFileName,
            &ScriptSprite::SetNorthTextureFileName
        ),

        "northEastTextureFileName", luau::property(
            &ScriptSprite::GetNorthEastTextureFileName,
            &ScriptSprite::SetNorthEastTextureFileName
        ),

        "eastTextureFileName", luau::property(
            &ScriptSprite::GetEastTextureFileName,
            &ScriptSprite::SetEastTextureFileName
        ),

        "southEastTextureFileName", luau::property(
            &ScriptSprite::GetSouthEastTextureFileName,
            &ScriptSprite::SetSouthEastTextureFileName
        ),

        "southTextureFileName", luau::property(
            &ScriptSprite::GetSouthTextureFileName,
            &ScriptSprite::SetSouthTextureFileName
        ),

        "southWestTextureFileName", luau::property(
            &ScriptSprite::GetSouthWestTextureFileName,
            &ScriptSprite::SetSouthWestTextureFileName
        ),

        "westTextureFileName", luau::property(
            &ScriptSprite::GetWestTextureFileName,
            &ScriptSprite::SetWestTextureFileName
        ),

        "northWestTextureFileName", luau::property(
            &ScriptSprite::GetNorthWestTextureFileName,
            &ScriptSprite::SetNorthWestTextureFileName
        )
    );
}