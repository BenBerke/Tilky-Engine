// Every prefab of the Classic FPS Kit: effects, projectiles, enemies, weapons,
// pickups, decorations, level logic and the player.
#pragma once

#include <functional>
#include <set>
#include <tuple>

#include "Kit.hpp"

// ── Effects: a picture that plays once and removes itself ───────────────────

inline Str MakeEffect(const Str& name, const Str& artName, const Str& letters, const float frameSeconds,
                      const Str& sound = "", const float blastRadius = 0.0f, const float blastDamage = 0.0f,
                      const std::function<void(Entity&)>& extra = {}) {
    const json& art = Art("effects", artName);
    const auto frames = ArtFrames(art, letters, frameSeconds);
    const Str book = Book("Animations/Effects/" + name + ".fpk", frames, FlipbookLoopMode::Once);
    return MakePrefab("Prefabs/Effects/" + name + ".prefab", false, [&](Level&, Entity& e) {
        auto* sprite = AddSprite(e, art["w"], art["h"], false);
        SetSpriteFrame(sprite, frames[0]);
        e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;

        e.events.push_back(Ev(PayloadOnStart{}, {Self("Remove"), Self("Sound")}));
        e.dispatches.push_back(Dp("Remove", PayloadDispatchEntityDestroy{}, TotalTime(frames)));
        if (!sound.empty()) e.dispatches.push_back(Dp("Sound", Play(sound)));

        if (blastRadius > 0.0f) {
            ComponentScript& blast = AddLua(e, "Scripts/Combat/Explosion");
            blast.publicValues["radius"] = blastRadius;
            blast.publicValues["damage"] = blastDamage;
        }
        if (extra) extra(e);
    });
}

// Doom's barrel death (S_BEXP): A 5 tics, B 5 with the boom sound (A_Scream), C 5,
// D 10 with the blast (A_Explode), E 10. Explosion.lua waits for the "Explode" frame
// event on D, so the damage lands with the big fireball, 15 tics after the barrel dies.
inline void MakeBarrelExplosion() {
    const json& art = Art("effects", "Barrel Explosion");
    auto frames = ArtFrames(art, "ABCDE", 0.0f);
    const float tics[] = {5, 5, 5, 10, 10};
    for (size_t i = 0; i < frames.size(); ++i) frames[i].seconds = tics[i] / 35.0f;
    frames[3].event = "Explode";
    const Str book = Book("Animations/Effects/Barrel Explosion.fpk", frames, FlipbookLoopMode::Once);

    MakePrefab("Prefabs/Effects/Barrel Explosion.prefab", false, [&](Level&, Entity& e) {
        auto* sprite = AddSprite(e, art["w"], art["h"], false);
        SetSpriteFrame(sprite, frames[0]);
        // It appears at the barrel's feet, but its pictures are centred on Doom's origin
        // (extract.py), so the picture is lowered by half its height to stand where the
        // barrel stood. Only the picture: Explosion.lua's blast still comes from the middle.
        sprite->offset.y = -e.GetComponent<ComponentTransform>()->scale.z * 0.5f;
        e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;

        e.events.push_back(Ev(PayloadOnStart{}, {Self("Remove"), Self("Sound")}));
        e.dispatches.push_back(Dp("Remove", PayloadDispatchEntityDestroy{}, TotalTime(frames)));
        e.dispatches.push_back(Dp("Sound", Play("World/barrel explode"), frames[0].seconds));

        ComponentScript& blast = AddLua(e, "Scripts/Combat/Explosion");
        blast.publicValues["radius"] = 32.0f;
        blast.publicValues["damage"] = 128.0f;
        blast.publicValues["waitForFrameEvent"] = true;
    });
}

inline void MakeEffects() {
    MakeEffect("Fireball Hit", "Fireball", "CDE", 0.12f, "World/fireball explode");
    MakeEffect("Red Ball Hit", "Plasma Ball Red", "CDE", 0.12f, "World/fireball explode");
    MakeEffect("Green Ball Hit", "Plasma Ball Green", "CDE", 0.12f, "World/fireball explode");
    MakeEffect("Plasma Hit", "Plasma Hit", "ABCDE", 0.07f);
    MakeEffect("Spider Plasma Hit", "Spider Hit", "ABCDE", 0.07f);
    MakeEffect("Tracer Hit", "Tracer Hit", "ABC", 0.12f, "Weapons/rocket explode");
    MakeEffect("Rocket Explosion", "Rocket", "BCD", 0.14f, "Weapons/rocket explode", 32.0f, 128.0f);
    MakeEffect("Slug Explosion", "Rocket", "BCD", 0.14f, "Weapons/rocket explode", 16.0f, 40.0f);
    // Doom's BFG: the ball has no splash. SkagSpray.lua fans 40 tracers out from
    // the player a moment after it bursts, and puts a SKAG Splash on each monster hit.
    MakeEffect("SKAG Splash", "SKAG Splash", "ABCD", 8.0f / 35.0f);
    MakeEffect("SKAG Explosion", "SKAG Hit", "ABCDEF", 0.14f, "Weapons/rocket explode", 0.0f, 0.0f, [](Entity& e) {
        ComponentScript& spray = AddLua(e, "Scripts/Combat/SkagSpray");
        spray.publicValues["splashPrefab"] = PrefabRef("Prefabs/Effects/SKAG Splash.prefab");
    });
    MakeBarrelExplosion();
    MakeEffect("Grenade Explosion", "Rocket", "BCD", 0.14f, "Weapons/rocket explode", 44.0f, 120.0f);
    MakeEffect("Teleport Fog", "Teleport Fog", "ABCDEFGHIJ", 0.1f);
    MakeEffect("Item Fog", "Item Fog", "ABCDE", 0.14f, "Items/item respawn");
    // Pictures only: the Boss Brain's death throes (BossBrain.lua plays the sounds).
    MakeEffect("Brain Explosion", "Rocket", "BCD", 0.14f);

    // Burns in front of a Necromancer's target for Doom's 60 tics, then DoomMonster.lua
    // removes it. Doom's own picture order, 2 tics each.
    const json& fireArt = Art("effects", "Necromancer Fire");
    const auto fire = ArtFrames(fireArt, "ABABCBCBCDCDCDEDEDEFEFEFGHGHGH", 2.0f / 35.0f);
    const Str fireBook = Book("Animations/Effects/Necromancer Fire.fpk", fire, FlipbookLoopMode::Once);
    MakePrefab("Prefabs/Effects/Necromancer Fire.prefab", false, [&](Level&, Entity& e) {
        auto* sprite = AddSprite(e, fireArt["w"], fireArt["h"], false);
        SetSpriteFrame(sprite, fire[0]);
        e.AddComponent<ComponentFlipbook>()->flipbookFileName = fireBook;
    });
}

// ── Particle effects: prefabs nothing ever spawns ───────────────────────────
//
// Fx.lua and Weapon.lua fire these with Game.EmitParticles: the prefab's emitters go
// off at a point and no entity is made. They're ordinary prefabs, so open one in the
// editor to change how they look.

inline std::vector<Str> FxPics(const Str& folder, const Str& name, const int count) {
    std::vector<Str> pictures;
    for (int i = 1; i <= count; ++i) pictures.push_back("Sprites/FX/" + folder + "/" + name + " " + std::to_string(i) + ".png");
    return pictures;
}

inline std::vector<Str> ArtPics(const json& art, const Str& letters) {
    std::vector<Str> pictures;
    for (const char letter : letters) pictures.push_back(ArtFile(art, Str(1, letter)) + ".png");
    return pictures;
}

inline void MakeParticleEffect(const Str& name, const std::function<void(Entity&)>& fill) {
    MakePrefab("Prefabs/Effects/" + name + ".prefab", false, [&](Level&, Entity& e) { fill(e); });
}

inline void MakeParticleEffects() {
    using C = ParticleCollision;
    constexpr float kStainBlood = 0.85f;

    MakeParticleEffect("Blood", [](Entity& e) {
        // Doom's own puff of blood, at the hit.
        auto* puff = AddEmitter(e);
        puff->textures = ArtPics(Art("effects", "Blood"), "ABC");
        puff->animate = true;
        puff->burstMin = puff->burstMax = 1;
        puff->speedMin = puff->speedMax = 0.0f;
        puff->spread = 0.0f;
        puff->gravity = 20.0f;
        puff->lifetimeMin = puff->lifetimeMax = 0.3f;
        puff->sizeMin = puff->sizeMax = 5.0f;

        // Droplets, thrown on past the target. Those that land leave stains.
        auto* drops = AddEmitter(e);
        drops->textures = FxPics("Blood", "Drop", 4);
        drops->burstMin = 6;
        drops->burstMax = 11;
        drops->spread = 32.0f;
        drops->speedMin = 40.0f;
        drops->speedMax = 130.0f;
        drops->gravity = 300.0f;
        drops->lifetimeMin = 1.0f;
        drops->lifetimeMax = 1.6f;
        drops->sizeMin = 0.5f;
        drops->sizeMax = 1.2f;
        drops->collision = C::DIE;
        drops->stainTextures = FxPics("Blood", "Small Stain", 3);
        drops->stainChance = 0.55f;
        drops->stainSizeMin = 3.0f;
        drops->stainSizeMax = 7.0f;
        drops->stainColor = {1.0f, 1.0f, 1.0f, kStainBlood};
        drops->noStainTag = Tag("Liquid");
    });

    MakeParticleEffect("Blood Burst", [](Entity& e) {
        auto* drops = AddEmitter(e);
        drops->textures = FxPics("Blood", "Drop", 4);
        drops->burstMin = 45;
        drops->burstMax = 65;
        drops->spread = 180.0f;
        drops->speedMin = 40.0f;
        drops->speedMax = 170.0f;
        drops->gravity = 300.0f;
        drops->lifetimeMin = 1.0f;
        drops->lifetimeMax = 2.0f;
        drops->sizeMin = 0.6f;
        drops->sizeMax = 1.8f;
        drops->collision = C::DIE;
        drops->stainTextures = FxPics("Blood", "Stain", 5);
        drops->stainChance = 0.5f;
        drops->stainSizeMin = 5.0f;
        drops->stainSizeMax = 13.0f;
        drops->stainColor = {1.0f, 1.0f, 1.0f, kStainBlood};
        drops->noStainTag = Tag("Liquid");
    });

    MakeParticleEffect("Gib Chunks", [](Entity& e) {
        auto* chunks = AddEmitter(e);
        chunks->textures = FxPics("Gibs", "Chunk", 6);
        chunks->burstMin = 8;
        chunks->burstMax = 12;
        chunks->spread = 65.0f;
        chunks->speedMin = 50.0f;
        chunks->speedMax = 135.0f;
        chunks->gravity = 300.0f;
        chunks->lifetimeMin = 6.0f;
        chunks->lifetimeMax = 11.0f;
        chunks->sizeMin = 1.6f;
        chunks->sizeMax = 3.6f;
        chunks->collision = C::BOUNCE;
        chunks->bounciness = 0.3f;
        chunks->stainTextures = FxPics("Blood", "Small Stain", 3);
        chunks->stainChance = 0.6f;
        chunks->stainSizeMin = 3.0f;
        chunks->stainSizeMax = 6.0f;
        chunks->stainColor = {1.0f, 1.0f, 1.0f, kStainBlood};
        chunks->noStainTag = Tag("Liquid");
    });

    MakeParticleEffect("Puff", [](Entity& e) {
        auto* puff = AddEmitter(e);
        puff->textures = ArtPics(Art("effects", "Puff"), "ABCD");
        puff->animate = true;
        puff->burstMin = puff->burstMax = 1;
        puff->speedMin = puff->speedMax = 0.0f;
        puff->spread = 0.0f;
        puff->gravity = -14.0f;
        puff->lifetimeMin = puff->lifetimeMax = 0.4f;
        puff->sizeMin = puff->sizeMax = 4.0f;

        auto* sparks = AddEmitter(e);
        sparks->textures = {"Sprites/FX/Debris/Spark.png"};
        sparks->burstMin = 2;
        sparks->burstMax = 5;
        sparks->spread = 55.0f;
        sparks->speedMin = 40.0f;
        sparks->speedMax = 110.0f;
        sparks->gravity = 240.0f;
        sparks->lifetimeMin = 0.15f;
        sparks->lifetimeMax = 0.35f;
        sparks->sizeMin = 0.3f;
        sparks->sizeMax = 0.6f;
        sparks->collision = C::DIE;
    });

    MakeParticleEffect("Explosion Debris", [](Entity& e) {
        auto* rocks = AddEmitter(e);
        rocks->textures = FxPics("Debris", "Rock", 3);
        rocks->burstMin = 12;
        rocks->burstMax = 18;
        rocks->spread = 180.0f;
        rocks->speedMin = 50.0f;
        rocks->speedMax = 190.0f;
        rocks->gravity = 300.0f;
        rocks->lifetimeMin = 1.5f;
        rocks->lifetimeMax = 3.5f;
        rocks->sizeMin = 0.6f;
        rocks->sizeMax = 1.6f;
        rocks->collision = C::BOUNCE;
        rocks->bounciness = 0.35f;

        auto* sparks = AddEmitter(e);
        sparks->textures = {"Sprites/FX/Debris/Spark.png"};
        sparks->burstMin = 16;
        sparks->burstMax = 26;
        sparks->spread = 180.0f;
        sparks->speedMin = 70.0f;
        sparks->speedMax = 220.0f;
        sparks->gravity = 160.0f;
        sparks->lifetimeMin = 0.3f;
        sparks->lifetimeMax = 0.8f;
        sparks->sizeMin = 0.4f;
        sparks->sizeMax = 0.9f;
        sparks->collision = C::DIE;

        auto* smoke = AddEmitter(e);
        smoke->textures = FxPics("Debris", "Smoke", 3);
        smoke->burstMin = 6;
        smoke->burstMax = 9;
        smoke->spread = 180.0f;
        smoke->speedMin = 10.0f;
        smoke->speedMax = 45.0f;
        smoke->gravity = -18.0f;
        smoke->drag = 1.8f;
        smoke->lifetimeMin = 0.8f;
        smoke->lifetimeMax = 1.6f;
        smoke->sizeMin = 8.0f;
        smoke->sizeMax = 14.0f;
        smoke->sizeEnd = 2.2f;
        smoke->colorStart = {0.7f, 0.7f, 0.7f, 0.6f};
        smoke->colorEnd = {0.5f, 0.5f, 0.5f, 0.0f};
    });

    const auto casing = [](const Str& name, const Str& picture, const float size) {
        MakeParticleEffect(name, [&](Entity& e) {
            auto* shell = AddEmitter(e);
            shell->textures = {"Sprites/FX/Casings/" + picture + ".png"};
            shell->burstMin = shell->burstMax = 1;
            shell->spread = 22.0f;
            shell->speedMin = 28.0f;
            shell->speedMax = 48.0f;
            shell->gravity = 280.0f;
            shell->lifetimeMin = 3.0f;
            shell->lifetimeMax = 5.0f;
            shell->sizeMin = size;
            shell->sizeMax = size * 1.15f;
            shell->collision = C::BOUNCE;
            shell->bounciness = 0.45f;
        });
    };
    casing("Bullet Casing", "Bullet", 0.9f);
    casing("Shell Casing", "Shell", 1.4f);

    for (const Str& liquid : {Str("Water"), Str("Nukage"), Str("Lava")}) {
        MakeParticleEffect("Splash " + liquid, [&](Entity& e) {
            auto* drops = AddEmitter(e);
            drops->textures = FxPics("Splash", liquid + " Drop", 3);
            drops->burstMin = 12;
            drops->burstMax = 20;
            drops->spread = 28.0f;
            drops->speedMin = 30.0f;
            drops->speedMax = 95.0f;
            drops->gravity = 280.0f;
            drops->lifetimeMin = 0.4f;
            drops->lifetimeMax = 0.8f;
            drops->sizeMin = 0.5f;
            drops->sizeMax = 1.3f;
            drops->collision = C::DIE;
        });
    }
}

// ── Projectiles ─────────────────────────────────────────────────────────────

inline Str MakeProjectile(const Str& name, const Str& artName, const Str& letters, const float speed, const int damageMin,
                          const int damageMax, const Str& impact, const float homing = 0.0f,
                          const int damageMultipleOf = 0, const float radius = 0.0f) {
    const json& art = Art("effects", artName);
    const auto frames = ArtFrames(art, letters, 0.12f);
    const Str book = Book("Animations/Projectiles/" + name + ".fpk", frames, FlipbookLoopMode::Loop);
    return MakePrefab("Prefabs/Projectiles/" + name + ".prefab", false, [&](Level&, Entity& e) {
        auto* sprite = AddSprite(e, art["w"], art["h"], false);
        SetSpriteFrame(sprite, frames[0]);
        e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;

        ComponentScript& script = AddLua(e, "Scripts/Combat/Projectile");
        script.publicValues["speed"] = speed;
        script.publicValues["damageMin"] = damageMin;
        script.publicValues["damageMax"] = damageMax;
        script.publicValues["homing"] = homing;
        if (damageMultipleOf > 0) script.publicValues["damageMultipleOf"] = damageMultipleOf;
        if (radius > 0.0f) script.publicValues["radius"] = radius;
        if (name == "Tracer") script.publicValues["tracerTics"] = 4;
        script.publicValues["impactPrefab"] = PrefabRef("Prefabs/Effects/" + impact + ".prefab");
    });
}

inline void MakeProjectiles() {
    // Doom's missiles: (1d8) x damage, and their radius (a quarter here). Monsters
    // fire them at Doom's speed whatever Speed says (DoomMonster.lua).
    MakeProjectile("Fireball", "Fireball", "AB", 87.5f, 3, 24, "Fireball Hit", 0.0f, 3, 6.0f / 4.0f);
    MakeProjectile("Red Ball", "Plasma Ball Red", "AB", 87.5f, 5, 40, "Red Ball Hit", 0.0f, 5, 6.0f / 4.0f);
    MakeProjectile("Green Ball", "Plasma Ball Green", "AB", 131.25f, 8, 64, "Green Ball Hit", 0.0f, 8, 6.0f / 4.0f);
    // Doom's A_Tracer: up to 16.875 degrees every 4 tics.
    MakeProjectile("Tracer", "Tracer", "AB", 87.5f, 10, 80, "Tracer Hit", 16.875f, 10, 11.0f / 4.0f);
    MakeProjectile("Slug Ball", "Slug Ball", "AB", 175.0f, 8, 64, "Slug Explosion", 0.0f, 8, 6.0f / 4.0f);
    MakeProjectile("Spider Plasma", "Spider Plasma", "AB", 218.75f, 5, 40, "Spider Plasma Hit", 0.0f, 5, 13.0f / 4.0f);
    MakeProjectile("Rocket", "Rocket", "A", 175.0f, 20, 160, "Rocket Explosion", 0.0f, 20);
    MakeProjectile("Plasma", "Plasma", "AB", 218.0f, 5, 40, "Plasma Hit");
    // Doom's BFG ball: 25 units a tic, (1d8) x 100 damage, radius 13 (these are the
    // generator's quarter units; doom_units.py makes them 875 and 13).
    MakeProjectile("SKAG Ball", "SKAG Ball", "AB", 218.75f, 100, 800, "SKAG Explosion", 0.0f, 100, 13.0f / 4.0f);

    // Bounces and goes off on a fuse, so it has its own script: Grenade.lua.
    std::vector<Frame> spin;
    for (int i = 1; i <= 4; ++i) spin.push_back(Pic("Sprites/FX/Grenade/Spin " + std::to_string(i) + ".png", 0.07f));
    const Str book = Book("Animations/Projectiles/Grenade.fpk", spin, FlipbookLoopMode::Loop);
    MakePrefab("Prefabs/Projectiles/Grenade.prefab", false, [&](Level&, Entity& e) {
        auto* sprite = AddSprite(e, 10, 10, false);
        SetSpriteFrame(sprite, spin[0]);
        e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;
        ComponentScript& script = AddLua(e, "Scripts/Combat/Grenade");
        script.publicValues["explosionPrefab"] = PrefabRef("Prefabs/Effects/Grenade Explosion.prefab");
    });
}

// ── Enemies ─────────────────────────────────────────────────────────────────
// Every enemy thinks with Scripts/Enemies/DoomMonster.lua, which holds Doom's own
// state tables (pictures, tics, actions) and numbers for its Kind. Its Monster AI
// only keeps the health, looks and listens, and fires Died; its Pathfinder walks.
// Sizes here are the generator's quarter units (doom_units.py multiplies by 4).

struct EnemySpec {
    Str name;
    Str kind;            // DoomMonster.lua's Kind: Doom's monster
    float health, radius, height;
    float speed;         // Doom's speed per A_Chase x 35 / the chase state's tics (DoomMonster.lua sets the same)
    Str stand;           // the picture shown in the editor
    float spawnTics = 10.0f; // tics between looks while idle (Doom's spawn state)
    Str projectile;      // a prefab in Prefabs/Projectiles
    Str drop;            // a prefab dropped on death
    bool flies = false;
    bool bleeds = true;
    float alpha = 1.0f;
    // Shader Mask and Draw Only To Mask: the Stealth Worm is mask 7, drawn only
    // by the Shaders/Fuzz.glsl post shader (a default post shader of the kit).
    uint8_t shaderMask = 0;
    bool maskOnly = false;
    bool raisable = true; // an Arch-vile can bring its body back
    bool counts = true;   // counts toward the level's kills (Doom's Lost Souls don't)
    std::function<void(Level&, Entity&, ComponentScript& brain)> extra; // anything else, last
};

inline void MakeEnemy(const EnemySpec& s) {
    const json& art = Art("enemies", s.name == "Stealth Worm" ? "Flesh Worm" : s.name);
    const Str folder = "Animations/Enemies/" + s.name + "/";
    const Str framesBook = FramesBook(folder + "Frames.fpk", art);

    MakePrefab("Prefabs/Enemies/" + s.name + ".prefab", false, [&](Level& level, Entity& e) {
        e.tagIds = {Tag("Enemy")};
        if (s.bleeds) e.tagIds.push_back(Tag("Bleeds"));

        auto* sprite = AddSprite(e, art["w"], art["h"], true);
        SetSpriteFrame(sprite, ArtFrame(art, s.stand, 1.0f));
        sprite->color.w = s.alpha;
        e.shaderMask = s.shaderMask;
        e.SetFlag(Entity::EntityFlag::MASK_ONLY, s.maskOnly);
        e.AddComponent<ComponentFlipbook>()->flipbookFileName = framesBook;

        AddCapsule(level, e, s.radius, s.height);
        auto* body = AddBody(e, false, 10.0f);
        if (s.flies) body->gravityScale = 0.0f;

        // DoomMonster.lua sets the speed and turning from Doom's tables when it starts.
        auto* path = e.AddComponent<ComponentPathfinder>();
        path->speed = s.speed;
        path->deadzone = 2.5f;
        path->floatSpeed = 35.0f;
        path->SetFlag(ComponentPathfinder::IS_AIR_ENTITY, s.flies);

        // Health, sight and hearing only: attacks, pain and infighting are DoomMonster.lua's.
        auto* ai = e.AddComponent<ComponentMonsterAI>();
        ai->health = s.health;
        ai->nearRange = 16.0f;
        ai->meleeRange = 11.0f;            // unused (no Has Melee), but in quarter units like the rest
        ai->missileDistanceOffset = 16.0f;
        ai->missileDistanceScale = 4.0f;
        ai->lookInterval = s.spawnTics / 35.0f;
        ai->hasMelee = false;
        ai->hasMissile = false;
        ai->painChance = 0.0f;
        ai->activeChance = 0.0f;
        ai->infights = false;
        ai->drivePathfinder = false;
        ai->faceTargetOnAttack = false;

        // Not kept as a reference: adding Corpse below moves the script list.
        const ScriptInstanceID brainID = AddLua(e, "Scripts/Enemies/DoomMonster").instanceID;
        ComponentScript& brain = *e.GetScript(brainID);
        brain.publicValues["kind"] = s.kind;
        if (!s.projectile.empty()) brain.publicValues["projectilePrefab"] = PrefabRef("Prefabs/Projectiles/" + s.projectile + ".prefab");
        if (s.raisable) brain.publicValues["raisePrefab"] = PrefabRef("Prefabs/Enemies/" + s.name + ".prefab");
        // Nightmare brings back what counts as a kill (Doom's MF_COUNTKILL), where it first stood.
        if (s.counts) {
            brain.publicValues["respawnPrefab"] = PrefabRef("Prefabs/Enemies/" + s.name + ".prefab");
            brain.publicValues["fogPrefab"] = PrefabRef("Prefabs/Effects/Teleport Fog.prefab");
        }

        // ── Counting ──
        if (s.counts) {
            e.events.push_back(Ev(PayloadOnStart{}, {Self("Count Me")}));
            e.dispatches.push_back(Dp("Count Me", AddVar("TotalKills", 1), 0.05f));
        }

        // ── Death: the body stays on the floor, but nothing bumps into it or shoots it ──
        // (Corpse.lua also leaves a pool of blood under whatever bleeds, through Fx.lua.)
        // DoomMonster.lua plays the death pictures and scream at Doom's tics.
        AddLua(e, "Scripts/Enemies/Corpse");
        e.events.push_back(Ev(PayloadMonsterDied{}, {Self("Die")}));
        if (s.counts) e.dispatches.push_back(Dp("Die", AddVar("Kills", 1)));
        e.dispatches.push_back(Dp("Die", PayloadDispatchEntityCallFunction{"BecomeCorpse"}));
        // DoomMonster.lua drops it when it dies, tossed by Scripts/World/DroppedItem.lua.
        if (!s.drop.empty()) e.GetScript(brainID)->publicValues["dropPrefab"] = PrefabRef(s.drop);

        // Doom's teleport rules after a Teleport dispatch (telefrag, blocked, fog).
        AddLua(e, "Scripts/Level Logic/Teleported").publicValues["fogPrefab"] = PrefabRef("Prefabs/Effects/Teleport Fog.prefab");

        if (s.extra) s.extra(level, e, *e.GetScript(brainID));
    });
}

inline void MakeEnemies() {
    const Str clip = "Prefabs/Pickups/Ammo/Clip.prefab";
    const Str shotgun = "Prefabs/Weapons/Pickups/Shotgun.prefab";
    const Str minigun = "Prefabs/Weapons/Pickups/Minigun.prefab";

    // Doom's sizes, a quarter (doom_units.py): Zombieman 20x56 is 5x14 here.
    {EnemySpec s{"Zombie", "Zombieman", 20, 5, 14, 17.5f, "A"}; s.drop = clip; MakeEnemy(s);}
    {EnemySpec s{"Shotgun Zombie", "ShotgunGuy", 30, 5, 14, 23.333f, "A"}; s.drop = shotgun; MakeEnemy(s);}
    {EnemySpec s{"Minigun Zombie", "Chaingunner", 70, 5, 14, 23.333f, "A"}; s.drop = minigun; MakeEnemy(s);}
    {EnemySpec s{"Sailor", "WolfensteinSS", 50, 5, 14, 23.333f, "A"}; s.drop = clip; MakeEnemy(s);}
    {EnemySpec s{"Serpentipede", "Imp", 60, 5, 14, 23.333f, "A"}; s.projectile = "Fireball"; MakeEnemy(s);}
    {EnemySpec s{"Flesh Worm", "Demon", 150, 7.5f, 14, 43.75f, "A"}; MakeEnemy(s);}
    {EnemySpec s{"Stealth Worm", "Spectre", 150, 7.5f, 14, 43.75f, "A"}; s.alpha = 0.3f; s.shaderMask = 7; s.maskOnly = true; MakeEnemy(s);}
    {EnemySpec s{"Deadflare", "LostSoul", 100, 4, 14, 11.667f, "A"}; s.flies = true; s.bleeds = false; s.raisable = false; s.counts = false; MakeEnemy(s);}
    {EnemySpec s{"Trilobite", "Cacodemon", 400, 7.75f, 14, 23.333f, "A"}; s.projectile = "Red Ball"; s.flies = true; s.bleeds = false; MakeEnemy(s);}
    {EnemySpec s{"Pain Bringer", "HellKnight", 500, 6, 16, 23.333f, "A"}; s.projectile = "Green Ball"; MakeEnemy(s);}
    {EnemySpec s{"Pain Lord", "BaronOfHell", 1000, 6, 16, 23.333f, "A"}; s.projectile = "Green Ball"; MakeEnemy(s);}
    {EnemySpec s{"Hangman", "Revenant", 300, 5, 14, 43.75f, "A"}; s.projectile = "Tracer"; s.bleeds = false; MakeEnemy(s);}
    {EnemySpec s{"Combat Slug", "Mancubus", 600, 12, 16, 17.5f, "A"}; s.projectile = "Slug Ball"; s.spawnTics = 15; MakeEnemy(s);}
    {EnemySpec s{"Technospider", "Arachnotron", 500, 16, 16, 35.0f, "A"}; s.projectile = "Spider Plasma"; s.bleeds = false; MakeEnemy(s);}
    {EnemySpec s{"Matribite", "PainElemental", 400, 7.75f, 14, 23.333f, "A"}; s.flies = true; s.bleeds = false;
     s.extra = [](Level&, Entity&, ComponentScript& brain) {
         brain.publicValues["skullPrefab"] = PrefabRef("Prefabs/Enemies/Deadflare.prefab");
     };
     MakeEnemy(s);}
    {EnemySpec s{"Assault Tripod", "Cyberdemon", 4000, 10, 27.5f, 46.667f, "A"}; s.projectile = "Rocket"; s.bleeds = false; s.raisable = false; MakeEnemy(s);}
    {EnemySpec s{"Large Technospider", "SpiderMastermind", 3000, 32, 25, 35.0f, "A"}; s.bleeds = false; s.raisable = false; MakeEnemy(s);}
    {EnemySpec s{"Necromancer", "ArchVile", 700, 5, 14, 65.625f, "A"}; s.raisable = false;
     s.extra = [](Level&, Entity&, ComponentScript& brain) {
         brain.publicValues["firePrefab"] = PrefabRef("Prefabs/Effects/Necromancer Fire.prefab");
     };
     MakeEnemy(s);}
}

// ── Enemies that don't walk: Doom's Commander Keen and the Icon of Sin ─────

// A Monster AI that can be hurt but never looks, listens, walks or attacks (like the barrel).
inline ComponentMonsterAI* AddTargetAI(Entity& e, const float health, const float painChance) {
    auto* ai = e.AddComponent<ComponentMonsterAI>();
    ai->health = health;
    ai->painChance = painChance;
    ai->sightFov = 0.0f;
    ai->sightRange = 0.01f;
    ai->nearRange = 0.0f;
    ai->hasMelee = false;
    ai->hasMissile = false;
    ai->hearing = false;
    ai->infights = false;
    ai->drivePathfinder = false;
    return ai;
}

inline void MakeSpecialEnemies() {
    // Hangs from the ceiling. When the last one dies, CaptivePod.lua fires the Lua
    // Signal "Captive Pods Freed", for a door or anything else to listen for.
    {
        const json& art = Art("enemies", "Captive Pod");
        const Str framesBook = FramesBook("Animations/Enemies/Captive Pod/Frames.fpk", art);
        MakePrefab("Prefabs/Enemies/Captive Pod.prefab", false, [&](Level& level, Entity& e) {
            e.tagIds = {Tag("Enemy"), Tag("Bleeds"), Tag("Captive Pod")};
            e.GetComponent<ComponentTransform>()->heightMode = HeightMode::CEILING;
            auto* sprite = AddSprite(e, art["w"], art["h"], false);
            SetSpriteFrame(sprite, ArtFrame(art, "A", 1.0f));
            e.AddComponent<ComponentFlipbook>()->flipbookFileName = framesBook;
            // As tall as the sprite: Height Mode hangs it by the taller of the two, so a
            // taller collider would lift the pod when it dies and its collider stops counting.
            AddCapsule(level, e, 4.0f, art["h"].get<float>() * 0.25f); // no Rigidbody: it stays where Height Mode puts it

            // Pain (always, as Doom's Keen) and its death are DoomMonster.lua's.
            AddTargetAI(e, 100.0f, 0.0f);
            ComponentScript& brain = AddLua(e, "Scripts/Enemies/DoomMonster");
            brain.publicValues["kind"] = Str("CommanderKeen");
            brain.publicValues["respawnPrefab"] = PrefabRef("Prefabs/Enemies/Captive Pod.prefab");
            brain.publicValues["fogPrefab"] = PrefabRef("Prefabs/Effects/Teleport Fog.prefab");
            AddLua(e, "Scripts/Enemies/CaptivePod");

            e.events.push_back(Ev(PayloadOnStart{}, {Self("Count Me")}));
            e.dispatches.push_back(Dp("Count Me", AddVar("TotalKills", 1), 0.05f));
            e.events.push_back(Ev(PayloadMonsterDied{}, {Self("Die")}));
            e.dispatches.push_back(Dp("Die", AddVar("Kills", 1)));
        });
    }

    // The brain: shoot it to win. Its Died event shows the Intermission a few seconds
    // later, after BossBrain.lua's explosions.
    {
        const json& art = Art("enemies", "Boss Brain");
        // Doom's S_BRAIN_PAIN: B for 36 tics, then back to A.
        const Str painBook = Book("Animations/Enemies/Boss Brain/Pain.fpk", {ArtFrame(art, "B", 36.0f / 35.0f), ArtFrame(art, "A", 0.1f)},
                                  FlipbookLoopMode::Once);
        const Str idleBook = Book("Animations/Enemies/Boss Brain/Idle.fpk", {ArtFrame(art, "A", 1.0f)}, FlipbookLoopMode::Loop);
        MakePrefab("Prefabs/Enemies/Boss Brain.prefab", false, [&](Level& level, Entity& e) {
            e.tagIds = {Tag("Boss Brain")};
            auto* sprite = AddSprite(e, art["w"], art["h"], false);
            SetSpriteFrame(sprite, ArtFrame(art, "A", 1.0f));
            e.AddComponent<ComponentFlipbook>()->flipbookFileName = idleBook;
            AddCapsule(level, e, 8.0f, 28.0f);
            AddTargetAI(e, 250.0f, 255.0f / 256.0f * 100.0f); // Doom: painchance 255

            ComponentScript& brain = AddLua(e, "Scripts/Enemies/BossBrain");
            brain.publicValues["explosionPrefab"] = PrefabRef("Prefabs/Effects/Brain Explosion.prefab");
            brain.publicValues["painFlipbook"] = painBook;
            brain.publicValues["painSound"] = Sound("Monsters/boss brain pain");
            brain.publicValues["burstSound"] = Sound("Weapons/rocket explode");

            e.events.push_back(Ev(PayloadMonsterDied{}, {Self("Brain Dies")}, {}, 1));
            e.dispatches.push_back(Dp("Brain Dies", Play("Monsters/boss brain death"), 0.0f, {Then(Tagged("Intermission", "Show"), 120.0f / 35.0f)}));
        });
    }

    // What the Boss Spitter throws: flies through walls to a Boss Target and becomes a monster.
    {
        const json& art = Art("effects", "Spawn Cube");
        const auto frames = ArtFrames(art, "ABCD", 0.1f);
        const Str book = Book("Animations/Projectiles/Spawn Cube.fpk", frames, FlipbookLoopMode::Loop);
        MakePrefab("Prefabs/Projectiles/Spawn Cube.prefab", false, [&](Level&, Entity& e) {
            auto* sprite = AddSprite(e, art["w"], art["h"], false);
            SetSpriteFrame(sprite, frames[0]);
            e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;
            ComponentScript& cube = AddLua(e, "Scripts/Enemies/BossCube");
            cube.publicValues["fogPrefab"] = PrefabRef("Prefabs/Effects/Teleport Fog.prefab");
            cube.publicValues["flySound"] = Sound("Monsters/boss brain cube");
            cube.publicValues["arriveSound"] = Sound("World/teleport");
        });
    }

    // Invisible, like the Teleport Destination: they show in the editor only.
    MakePrefab("Prefabs/Level Logic/Boss Spitter.prefab", false, [&](Level&, Entity& e) {
        e.GetComponent<ComponentTransform>()->scale = {1, 1, 1};
        ComponentScript& spitter = AddLua(e, "Scripts/Enemies/BossSpitter");
        spitter.publicValues["cubePrefab"] = PrefabRef("Prefabs/Projectiles/Spawn Cube.prefab");
        spitter.publicValues["wakeSound"] = Sound("Monsters/boss brain sight");
        spitter.publicValues["spitSound"] = Sound("Monsters/boss brain spit");
        const char* monsters[] = {"Serpentipede", "Flesh Worm", "Stealth Worm", "Matribite", "Trilobite", "Necromancer",
                                  "Hangman", "Technospider", "Combat Slug", "Pain Bringer", "Pain Lord"};
        for (int i = 0; i < 11; ++i)
            spitter.publicValues["monster" + std::to_string(i + 1)] = PrefabRef("Prefabs/Enemies/" + Str(monsters[i]) + ".prefab");
    });
    MakePrefab("Prefabs/Level Logic/Boss Target.prefab", false, [&](Level&, Entity& e) {
        e.GetComponent<ComponentTransform>()->scale = {1, 1, 1};
        e.tagIds = {Tag("Boss Target")};
    });
}

// ── Weapons in the player's hands ───────────────────────────────────────────
// UI entities with no picture of their own: a UI entity has no box in the world
// for rays to hit. They all show on the HUD's Weapon View (see AddWeaponView).

struct WeaponSpec {
    Str name;
    int attackType;      // 0 Bullets, 1 Melee, 2 Projectile
    int slot;
    Str owned, ammo;
    int ammoPerShot;
    bool fallback;
    std::vector<std::pair<Str, float>> fireFrames; // picture, Doom tics
    float fireTics, shotTics;
    Str triggerSound, fireSound, hitSound;
    int pellets;
    float spread;
    int damageMin, damageMax;
    float range;
    float berserk;
    Str projectile;
    Str readyFrames = "Ready";
    std::vector<std::pair<int, Str>> frameSounds; // fire frame index (from 0), sound (as Sound() takes it)
};

inline Str MakeWeaponView(const WeaponSpec& s) {
    const Str folder = "Sprites/Weapons/" + s.name + "/";
    std::vector<Frame> fire;
    std::vector<Str> fireNames;
    for (const auto& [picture, tics] : s.fireFrames) {
        fire.push_back(Pic(folder + picture + ".png", tics / 35.0f));
        fireNames.push_back("Frame" + std::to_string(fire.size()));
    }
    // Sounds on firing frames: the frame is named after the sound and calls
    // WeaponView.lua's PlayFrameSound, which plays it. The Super Shotgun opens on D,
    // loads on F and closes on H, as Doom's A_OpenShotgun2/LoadShotgun2/CloseShotgun2.
    for (const auto& [frameIndex, sound] : s.frameSounds) {
        if (frameIndex < 0 || frameIndex >= static_cast<int>(fire.size())) Fail(s.name + ": no fire frame " + std::to_string(frameIndex));
        fire[frameIndex].event = "PlayFrameSound";
        fireNames[frameIndex] = Sound(sound);
    }

    std::vector<Frame> ready;
    if (s.readyFrames == "Ready") ready.push_back(Pic(folder + "Ready.png", 1.0f));
    else { ready.push_back(Pic(folder + "Ready1.png", 0.11f)); ready.push_back(Pic(folder + "Ready2.png", 0.11f)); }

    const Str readyBook = Book("Animations/Weapons/" + s.name + " Ready.fpk", ready, FlipbookLoopMode::Loop);
    const Str fireBook = Book("Animations/Weapons/" + s.name + " Fire.fpk", fire, FlipbookLoopMode::Once, fireNames);

    // How it feels to fire: recoil degrees, shake, picture kick (a share of the
    // Weapon View's height, Doom's 200 px screen), room flash, casing. Recoil, shake
    // and kick are 0, as in Doom (the user's choice, 2026-12-15): raise them on a
    // prefab for a kick the kit doesn't have.
    struct Feel { float recoil, shake, kick, flash; Str casing; };
    static const std::map<Str, Feel> kFeel = {
        {"Pistol", {0.0f, 0.0f, 0.0f, 40.0f, "Bullet Casing"}},
        {"Shotgun", {0.0f, 0.0f, 0.0f, 70.0f, "Shell Casing"}},
        {"Super Shotgun", {0.0f, 0.0f, 0.0f, 90.0f, "Shell Casing"}},
        {"Minigun", {0.0f, 0.0f, 0.0f, 45.0f, "Bullet Casing"}},
        {"Rocket Launcher", {0.0f, 0.0f, 0.0f, 60.0f, ""}},
        {"Plasma Rifle", {0.0f, 0.0f, 0.0f, 30.0f, ""}},
        {"SKAG 1337", {0.0f, 0.0f, 0.0f, 120.0f, ""}},
    };

    return MakePrefab("Prefabs/Weapons/In Hand/" + s.name + ".prefab", true, [&](Level&, Entity& e) {
        ComponentScript& w = AddLua(e, "Scripts/Weapons/Weapon");
        auto& v = w.publicValues;
        v["attackType"] = s.attackType;
        v["slot"] = s.slot;
        v["ownedVariable"] = s.owned;
        v["ammoVariable"] = s.ammo;
        v["ammoPerShot"] = s.ammoPerShot;
        v["useAsFallback"] = s.fallback;
        v["shotDelay"] = s.shotTics / 35.0f;
        v["fireTime"] = s.fireTics / 35.0f;
        v["readyFlipbook"] = AssetRef(readyBook);
        v["fireFlipbook"] = AssetRef(fireBook);
        v["triggerSound"] = s.triggerSound.empty() ? Str() : Sound(s.triggerSound);
        v["fireSound"] = s.fireSound.empty() ? Str() : Sound(s.fireSound);
        v["hitSound"] = s.hitSound.empty() ? Str() : Sound(s.hitSound);
        // What the 3rd person HUD shows while it's up. There is no fist to pick up.
        if (const Str icon = "Sprites/Pickups/" + s.name + "/A.png"; fs::exists(gAssets / icon)) v["iconPicture"] = icon;
        v["pellets"] = s.pellets;
        v["spread"] = s.spread;
        // Doom's bullets only scatter sideways, except the Super Shotgun's: its slope
        // spread (up to 255 << 5 = 0.125, about 7 degrees) is 0.63 of its 11.2 sideways.
        if (s.name == "Super Shotgun") v["verticalSpread"] = 0.63f;
        v["damageMin"] = s.damageMin;
        v["damageMax"] = s.damageMax;
        v["range"] = s.range;
        v["berserkMultiplier"] = s.berserk;
        if (s.name == "Chainsaw") v["pushes"] = false; // Doom's chainsaw doesn't shove what it cuts
        if (const auto feel = kFeel.find(s.name); feel != kFeel.end()) {
            v["recoil"] = feel->second.recoil;
            v["shake"] = feel->second.shake;
            v["spriteKick"] = feel->second.kick;
            v["flashLight"] = feel->second.flash;
            if (!feel->second.casing.empty()) v["casingPrefab"] = PrefabRef("Prefabs/Effects/" + feel->second.casing + ".prefab");
        }
        if (!s.projectile.empty()) v["projectilePrefab"] = PrefabRef("Prefabs/Projectiles/" + s.projectile + ".prefab");
    });
}

inline std::vector<Str> MakeWeaponViews() {
    std::vector<WeaponSpec> specs;
    specs.push_back({"Fist", 1, 1, "HasFist", "", 1, true, {{"B", 4}, {"C", 4}, {"D", 5}, {"C", 4}, {"B", 5}}, 22, 8, "", "Weapons/punch", "", 1, 0, 2, 20, 16, 10});
    {WeaponSpec s{"Chainsaw", 1, 1, "HasChainsaw", "", 1, true, {{"Fire1", 4}, {"Fire2", 4}}, 8, 0, "", "Weapons/chainsaw swing", "Weapons/chainsaw hit", 1, 5, 2, 20, 16, 1};
     s.readyFrames = "Ready12"; specs.push_back(s);}
    specs.push_back({"Pistol", 0, 2, "HasPistol", "Bullets", 1, true, {{"Flash", 6}, {"C", 4}, {"B", 5}}, 15, 0, "", "Weapons/pistol", "", 1, 2.8f, 5, 15, 512, 1});
    specs.push_back({"Shotgun", 0, 3, "HasShotgun", "Shells", 1, true, {{"Flash1", 4}, {"Flash2", 3}, {"B", 5}, {"C", 5}, {"D", 5}, {"C", 5}, {"B", 5}}, 37, 0, "", "Weapons/shotgun", "", 7, 5.6f, 5, 15, 512, 1});
    {WeaponSpec s{"Super Shotgun", 0, 3, "HasSuperShotgun", "Shells", 2, true, {{"Flash1", 5}, {"Flash2", 5}, {"B", 7}, {"C", 7}, {"D", 7}, {"E", 7}, {"F", 7}, {"G", 6}, {"H", 6}}, 57, 0, "", "Weapons/super shotgun", "", 20, 11.2f, 5, 15, 512, 1};
     s.frameSounds = {{4, "Weapons/super shotgun open"}, {6, "Weapons/super shotgun load"}, {8, "Weapons/super shotgun close"}};
     specs.push_back(s);}
    specs.push_back({"Minigun", 0, 4, "HasMinigun", "Bullets", 1, true, {{"Flash1", 2}, {"Flash2", 2}}, 4, 0, "", "Weapons/pistol", "", 1, 5.6f, 5, 15, 512, 1});
    specs.push_back({"Rocket Launcher", 2, 5, "HasRocketLauncher", "Rockets", 1, false, {{"Flash1", 3}, {"Flash2", 4}, {"Flash3", 4}, {"Flash4", 4}, {"B", 5}}, 20, 8, "", "Weapons/rocket launcher", "", 1, 0, 0, 0, 0, 1, "Rocket"});
    specs.push_back({"Plasma Rifle", 2, 6, "HasPlasmaRifle", "Cells", 1, true, {{"Flash1", 2}, {"Flash2", 2}}, 4, 0, "", "Weapons/plasma", "", 1, 0, 0, 0, 0, 1, "Plasma"});
    specs.push_back({"SKAG 1337", 2, 7, "HasSKAG", "Cells", 40, false, {{"B", 20}, {"Flash1", 10}, {"Flash2", 10}, {"C", 20}}, 60, 30, "Weapons/skag charge", "", "", 1, 0, 0, 0, 0, 1, "SKAG Ball"}); // Doom's BFG only sounds when charging

    std::vector<Str> references;
    for (const WeaponSpec& s : specs) references.push_back(MakeWeaponView(s));
    return references;
}

// ── Pickups ─────────────────────────────────────────────────────────────────

struct PickupSpec {
    Str folder;                     // under Prefabs/
    Str name;                       // the prefab's name
    Str artName;                    // in the manifest's props
    Condition condition;            // only picked up when this holds
    std::vector<Dispatch> effects;  // what it does; named "Pick Up"
    std::vector<DirectCall> extraCalls;
    Str message;
    Str sound = "Items/item pickup";
    bool countsAsItem = false;
};

inline void MakePickup(const PickupSpec& s) {
    const json& art = Art("props", s.artName);
    std::vector<Frame> frames;
    for (const auto& [letter, rotated] : art["frames"].items()) frames.push_back(ArtFrame(art, letter, 0.15f));

    Str book;
    if (frames.size() > 1) book = Book("Animations/Pickups/" + s.name + ".fpk", frames, FlipbookLoopMode::Loop);

    MakePrefab("Prefabs/" + s.folder + "/" + s.name + ".prefab", false, [&](Level& level, Entity& e) {
        e.tagIds = {Tag("Pickup")};
        // Always on the floor, lifts and moving floors included.
        e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FLOOR;
        auto* sprite = AddSprite(e, art["w"], art["h"], false);
        SetSpriteFrame(sprite, frames[0]);
        if (!book.empty()) e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;

        AddCapsule(level, e, 5.0f, 12.0f, true);

        // Walking onto it: only the player, and only if it would do something.
        PayloadEntityCollide touch;
        touch.filter = Only("Player");
        std::vector<DirectCall> calls = s.extraCalls;
        calls.push_back(Self("Pick Up"));
        calls.push_back(Tagged("HUD", "Pickup Flash"));
        e.events.push_back(Ev(touch, calls, s.condition, 1));

        for (const Dispatch& effect : s.effects) e.dispatches.push_back(effect);
        if (s.countsAsItem) {
            e.events.push_back(Ev(PayloadOnStart{}, {Self("Count Me")}));
            e.dispatches.push_back(Dp("Count Me", AddVar("TotalItems", 1), 0.05f));
            e.dispatches.push_back(Dp("Pick Up", AddVar("Items", 1)));
        }
        if (!s.sound.empty()) e.dispatches.push_back(Dp("Pick Up", Play(s.sound)));
        if (!s.message.empty()) e.dispatches.push_back(Dp("Pick Up", Msg(s.message)));
        // A moment later, so the follow-up steps above still get to run.
        e.dispatches.push_back(Dp("Pick Up", PayloadDispatchEntityDestroy{}, 0.05f));
    });
}

// "Add <amount> to <var>" then, next frame, bring it back to <cap> if it went over.
inline Dispatch AddCapped(const Str& var, const float amount, const float cap) {
    return Dp("Pick Up", AddVar(var, amount), 0.0f, {ThenIf(Inst("Cap " + var + " " + std::to_string(static_cast<int>(cap))), If(var, GT, cap))});
}

// "Add <amount> to <var>", twice over on skills 1 and 5, as Doom's P_GiveAmmo does.
inline void AddAmmo(std::vector<Dispatch>& effects, const Str& var, const float amount) {
    effects.push_back(Dp("Pick Up", AddVar(var, amount), 0.0f,
                         {ThenIf(Self("Double " + var), If("Skill", EQ, 1)), ThenIf(Self("Double " + var), If("Skill", GE, 5))}));
    effects.push_back(Dp("Double " + var, AddVar(var, amount)));
}

inline void MakePickups() {
    const auto ammo = [](const Str& name, const Str& var, const float amount, const Str& maxVar, const Str& message, const Str& art = "") {
        PickupSpec s{"Pickups/Ammo", name, art.empty() ? name : art, IfVars(var, LT, maxVar), {}, {}, message};
        AddAmmo(s.effects, var, amount);
        MakePickup(s);
    };
    ammo("Clip", "Bullets", 10, "MaxBullets", "Picked up a clip.");
    ammo("Ammo Box", "Bullets", 50, "MaxBullets", "Picked up a box of bullets.");
    ammo("Shells", "Shells", 4, "MaxShells", "Picked up 4 shotgun shells.");
    ammo("Shell Box", "Shells", 20, "MaxShells", "Picked up a box of shells.");
    ammo("Rocket", "Rockets", 1, "MaxRockets", "Picked up a rocket.");
    ammo("Rocket Box", "Rockets", 5, "MaxRockets", "Picked up a box of rockets.");
    ammo("Cell", "Cells", 20, "MaxCells", "Picked up an energy cell.");
    ammo("Cell Pack", "Cells", 100, "MaxCells", "Picked up an energy cell pack.");
    ammo("Grenade", "Grenades", 1, "MaxGrenades", "Picked up a grenade.");
    ammo("Grenade Box", "Grenades", 5, "MaxGrenades", "Picked up a box of grenades.");

    {
        std::vector<Dispatch> effects{
            Dp("Pick Up", SetVar("HasBackpack", 1)), Dp("Pick Up", SetVar("MaxBullets", 400)), Dp("Pick Up", SetVar("MaxShells", 100)),
            Dp("Pick Up", SetVar("MaxRockets", 100)), Dp("Pick Up", SetVar("MaxCells", 600)), Dp("Pick Up", SetVar("MaxGrenades", 40))};
        for (const auto& [var, amount] : std::vector<std::pair<Str, float>>{{"Bullets", 10}, {"Shells", 4}, {"Rockets", 1}, {"Cells", 20}, {"Grenades", 1}})
            AddAmmo(effects, var, amount);
        MakePickup({"Pickups/Ammo", "Backpack", "Backpack", {}, effects, {}, "Picked up a backpack full of ammo!"});
    }

    MakePickup({"Pickups/Health", "Stimpack", "Stimpack", If("Health", LT, 100), {AddCapped("Health", 10, 100)}, {}, "Picked up a stimpack."});
    MakePickup({"Pickups/Health", "Medikit", "Medikit", If("Health", LT, 100), {AddCapped("Health", 25, 100)}, {}, "Picked up a medikit."});
    MakePickup({"Pickups/Health", "Health Bonus", "Health Bonus", If("Health", LT, 200), {AddCapped("Health", 1, 200)}, {}, "Picked up a health bonus.", "Items/item pickup", true});
    MakePickup({"Pickups/Health", "Soul Sphere", "Soul Sphere", {}, {AddCapped("Health", 100, 200)}, {}, "Soul sphere!", "Items/powerup pickup", true});
    MakePickup({"Pickups/Health", "Mega Sphere", "Mega Sphere", {}, {Dp("Pick Up", SetVar("Health", 200)), Dp("Pick Up", SetVar("Armor", 200)), Dp("Pick Up", SetVar("ArmorType", 2))}, {}, "Mega sphere!", "Items/powerup pickup", true});

    MakePickup({"Pickups/Armor", "Armor Bonus", "Armor Bonus", If("Armor", LT, 200), {AddCapped("Armor", 1, 200),
        Dp("Pick Up", AddVar("ArmorType", 0), 0.0f, {ThenIf(Inst("Green Armor Type"), If("ArmorType", EQ, 0))})}, {}, "Picked up an armor bonus.", "Items/item pickup", true});
    MakePickup({"Pickups/Armor", "Green Armor", "Green Armor", If("Armor", LT, 100), {Dp("Pick Up", SetVar("Armor", 100)), Dp("Pick Up", SetVar("ArmorType", 1))}, {}, "Picked up the armor."});
    MakePickup({"Pickups/Armor", "Blue Armor", "Blue Armor", If("Armor", LT, 200), {Dp("Pick Up", SetVar("Armor", 200)), Dp("Pick Up", SetVar("ArmorType", 2))}, {}, "Picked up the mega armor!"});

    const auto key = [](const Str& name, const Str& color, const Str& what) {
        MakePickup({"Pickups/Keys", name, name, {}, {}, {Inst("Get " + color + " Key")}, "Picked up a " + what + ".", "Items/item pickup"});
    };
    key("Red Key", "Red", "red keycard");
    key("Blue Key", "Blue", "blue keycard");
    key("Yellow Key", "Yellow", "yellow keycard");
    key("Red Skull", "Red", "red skull key");
    key("Blue Skull", "Blue", "blue skull key");
    key("Yellow Skull", "Yellow", "yellow skull key");

    MakePickup({"Pickups/Powerups", "Berserk", "Berserk", {}, {Dp("Pick Up", SetVar("Berserk", 1)), Dp("Pick Up", SetVar("Health", 100))}, {}, "Berserk!", "Items/powerup pickup", true});
    MakePickup({"Pickups/Powerups", "Invulnerability", "Invulnerability", {}, {}, {Inst("Get Invulnerability")}, "Invulnerability!", "Items/powerup pickup", true});
    MakePickup({"Pickups/Powerups", "Radiation Suit", "Radiation Suit", {}, {}, {Inst("Get Radiation Suit")}, "Radiation suit.", "Items/powerup pickup"});
    MakePickup({"Pickups/Powerups", "Partial Invisibility", "Invisibility", {}, {}, {Inst("Get Partial Invisibility")}, "Partial Invisibility", "Items/powerup pickup", true});
    MakePickup({"Pickups/Powerups", "Vision Goggles", "Light Goggles", {}, {}, {Inst("Get Vision Goggles")}, "Light Amplification Visor", "Items/powerup pickup", true});
    MakePickup({"Pickups/Powerups", "Computer Map", "Area Map", {}, {}, {Inst("Get Computer Map")}, "Computer Area Map", "Items/powerup pickup", true});

    const auto weapon = [](const Str& name, const Str& owned, const Str& ammoVar, const float ammoAmount, const Str& message) {
        std::vector<Dispatch> effects{Dp("Pick Up", SetVar(owned, 1))};
        if (!ammoVar.empty()) AddAmmo(effects, ammoVar, ammoAmount);
        MakePickup({"Weapons/Pickups", name, name, {}, effects, {}, message, "Weapons/weapon pickup"});
    };
    weapon("Chainsaw", "HasChainsaw", "", 0, "A chainsaw! Find some meat!");
    weapon("Pistol", "HasPistol", "Bullets", 20, "You got the pistol!");
    weapon("Shotgun", "HasShotgun", "Shells", 8, "You got the shotgun!");
    weapon("Super Shotgun", "HasSuperShotgun", "Shells", 8, "You got the super shotgun!");
    weapon("Minigun", "HasMinigun", "Bullets", 20, "You got the minigun!");
    weapon("Rocket Launcher", "HasRocketLauncher", "Rockets", 2, "You got the rocket launcher!");
    weapon("Plasma Rifle", "HasPlasmaRifle", "Cells", 40, "You got the plasma rifle!");
    weapon("SKAG 1337", "HasSKAG", "Cells", 40, "Oh yes. You got the SKAG 1337!");
}

// ── Decorations and hazards ─────────────────────────────────────────────────

inline void MakeDecorations() {
    // No collider: you walk through these.
    const std::set<Str> soft = {"Candle", "Skull Pile", "Blood Pool", "Small Blood Pool", "Gore Pile",
                                "Hanging Body", "Hanging Legs", "Hanging Torso", "Hanging Twitch", "Hanging Meat",
                                "Hanging Victim 1", "Hanging Victim 2", "Hanging Victim 3", "Hanging Victim 4",
                                "Hanging Victim 5", "Hanging Victim 6"};
    // Hang from the ceiling; every other decoration stands on the floor.
    const std::set<Str> hanging = {"Hanging Body", "Hanging Legs", "Hanging Torso", "Hanging Twitch", "Hanging Meat",
                                   "Hanging Victim 1", "Hanging Victim 2", "Hanging Victim 3", "Hanging Victim 4",
                                   "Hanging Victim 5", "Hanging Victim 6"};
    // Not decorations, or made by hand below.
    const std::set<Str> skip = {"Barrel"};

    for (const auto& [name, art] : gManifest["props"].items()) {
        if (art["path"].get<Str>().find("Sprites/Decorations") != 0 || skip.contains(name)) continue;

        std::vector<Frame> frames;
        for (const auto& [letter, rotated] : art["frames"].items()) frames.push_back(ArtFrame(art, letter, 0.14f));
        Str book;
        if (frames.size() > 1) book = Book("Animations/Decorations/" + name + ".fpk", frames, FlipbookLoopMode::Loop);

        MakePrefab("Prefabs/Decorations/" + name + ".prefab", false, [&](Level& level, Entity& e) {
            e.tagIds = {Tag("Ray Ignore")};
            // Height Mode holds them, so they ride lifts and follow floor edits.
            e.GetComponent<ComponentTransform>()->heightMode = hanging.contains(name) ? HeightMode::CEILING : HeightMode::FLOOR;
            auto* sprite = AddSprite(e, art["w"], art["h"], false);
            SetSpriteFrame(sprite, frames[0]);
            if (!book.empty()) e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;
            // A collider and no Rigidbody: it still blocks (a collider without
            // a body counts as static), and a Rigidbody would override the
            // Height Mode.
            if (!soft.contains(name)) {
                const float radius = std::clamp(art["w"].get<float>() * 0.25f * 0.4f, 2.0f, 6.0f);
                AddCapsule(level, e, radius, std::max(art["h"].get<float>() * 0.25f, 10.0f));
            }
        });
    }

    // Doom's dead bodies (things 10, 12, 15 and 18 to 22): the last picture of a death,
    // lying where it was put. Walked through, never shot, never raised, and drawn on
    // the monster's own canvas so it lies as that monster's corpse would. (Doom's dead
    // Lost Soul, thing 23, vanishes at once, so it has none.)
    const std::vector<std::array<Str, 4>> corpses = {
        {"Dead Zombie", "enemies", "Zombie", "L"},
        {"Dead Shotgun Zombie", "enemies", "Shotgun Zombie", "L"},
        {"Dead Serpentipede", "enemies", "Serpentipede", "M"},
        {"Dead Flesh Worm", "enemies", "Flesh Worm", "N"},
        {"Dead Trilobite", "enemies", "Trilobite", "L"},
        {"Dead Player", "props", "Player", "N"},
        {"Bloody Mess", "props", "Player", "W"},
    };
    for (const auto& [name, group, actor, letter] : corpses) {
        const json& art = Art(group, actor);
        MakePrefab("Prefabs/Decorations/" + name + ".prefab", false, [&](Level&, Entity& e) {
            e.tagIds = {Tag("Ray Ignore")};
            e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FLOOR;
            auto* sprite = AddSprite(e, art["w"], art["h"], false);
            SetSpriteFrame(sprite, ArtFrame(art, letter, 1.0f));
        });
    }

    // The barrel uses a Monster AI only so it can be hurt: it can't see, hear or walk.
    const json& art = Art("props", "Barrel");
    const auto frames = ArtFrames(art, "AB", 0.2f);
    const Str book = Book("Animations/Hazards/Barrel.fpk", frames, FlipbookLoopMode::Loop);
    MakePrefab("Prefabs/Hazards/Explosive Barrel.prefab", false, [&](Level& level, Entity& e) {
        // Kickable: QuickActions.lua frees it and shoves it instead of hurting it.
        e.tagIds = {Tag("Kickable")};
        auto* sprite = AddSprite(e, art["w"], art["h"], false);
        SetSpriteFrame(sprite, frames[0]);
        e.AddComponent<ComponentFlipbook>()->flipbookFileName = book;
        AddCapsule(level, e, 3.0f, 10.5f);
        AddBody(e, true)->friction = 170.0f;

        auto* ai = e.AddComponent<ComponentMonsterAI>();
        ai->health = 20.0f;
        ai->painChance = 0.0f;
        ai->sightFov = 0.0f;
        ai->sightRange = 0.01f;
        ai->nearRange = 0.0f;
        ai->hasMelee = false;
        ai->hasMissile = false;
        ai->hearing = false;
        ai->infights = false;
        ai->drivePathfinder = false;

        e.events.push_back(Ev(PayloadMonsterDied{}, {Self("Explode")}));
        e.dispatches.push_back(Dp("Explode", Spawn("Prefabs/Effects/Barrel Explosion.prefab")));
        e.dispatches.push_back(Dp("Explode", PayloadDispatchEntityDestroy{}));
    });
}

// ── Level logic ─────────────────────────────────────────────────────────────

inline void MakeLevelLogic() {
    // A flat picture of a switch that goes on a wall (Snap to Wall in the inspector).
    // You press it with Use, then something happens. Its collider is a trigger, so it doesn't
    // stick out of the wall: the Use ray hits one that has a Receive Ray event.
    // The picture is drawn at its true size (scale z is the drawn height, the width
    // follows the picture) and `raisePx` above the entity's feet; the box reaches from
    // the floor to the picture's top, so the switch is pressable wherever you aim at it.
    const auto useSwitch = [](const Str& name, const float widthPx, const float heightPx, const float raisePx,
                              const Str& offTexture, const Str& onTexture, const Str& sound,
                              const std::function<void(Entity&, std::vector<DirectCall>&)>& extra, const uint32_t maxTriggers) {
        MakePrefab("Prefabs/Level Logic/" + name + ".prefab", false, [&](Level& level, Entity& e) {
            auto* sprite = AddSprite(e, widthPx, heightPx, false);
            sprite->isStatic = true;
            sprite->textureFileNames.fill(offTexture);
            sprite->offset.y = raisePx * 0.25f;
            e.GetComponent<ComponentTransform>()->scale.y = (raisePx + heightPx) * 0.25f;

            const Vector3 scale = e.GetComponent<ComponentTransform>()->scale;
            auto* collider = AddCapsule(level, e, 1.0f, 1.0f, true);
            collider->type = COLLIDERTYPE_BOX;
            collider->scale = {widthPx * 0.25f / scale.x, (raisePx + heightPx) * 0.25f / scale.y, widthPx * 0.25f / scale.z};

            PayloadReceiveRay use;
            use.rayType = RayType::INTERACT;
            use.filter = Only("Player");

            std::vector<DirectCall> calls{Self("Press")};
            extra(e, calls);
            e.events.push_back(Ev(use, calls, {}, maxTriggers));

            PayloadDispatchEntitySetSprite on;
            on.textures.fill(onTexture);
            e.dispatches.push_back(Dp("Press", on));
            e.dispatches.push_back(Dp("Press", Play(sound)));
        });
    };

    // Just the switch plate from Doom's exit switch (Sprites/Switch Plates), at eye height.
    const Str exitOff = "Sprites/Switch Plates/Screen Panel Off.png", exitOn = "Sprites/Switch Plates/Screen Panel On.png";
    // LevelExit.lua's `level` says where the Intermission goes next (empty: the next
    // listed level). The secret ones are the same, named for the converter and the map.
    const auto exitTo = [](Entity& e, std::vector<DirectCall>& calls) {
        AddLua(e, "Scripts/Level Logic/LevelExit");
        e.dispatches.push_back(Dp("Exit", PayloadDispatchEntityCallFunction{"Exit"}));
        calls.push_back(Self("Exit"));
        calls.push_back(Tagged("Intermission", "Show"));
    };
    useSwitch("Exit Switch", 32, 32, 24, exitOff, exitOn, "World/switch exit", exitTo, 1);
    useSwitch("Secret Exit Switch", 32, 32, 24, exitOff, exitOn, "World/switch exit", exitTo, 1);
    useSwitch("End Game Switch", 32, 32, 24, exitOff, exitOn, "World/switch exit", [](Entity&, std::vector<DirectCall>& calls) {
        calls.push_back(Tagged("Victory", "Show"));
    }, 1);
    // Fires the event tag "Switch 1": anything that listens on it reacts.
    // Just the switch plate (Sprites/Switch Plates), at eye height.
    useSwitch("Switch", 32, 32, 24, "Sprites/Switch Plates/Panel Lever Off.png", "Sprites/Switch Plates/Panel Lever On.png",
              "World/switch on", [](Entity&, std::vector<DirectCall>&) {}, 0);
    {
        // Same as above, plus the link tag on its one event.
        const Str reference = "Prefabs/Level Logic/Switch.prefab";
        Level prefab;
        Str error;
        LevelSerialization::LoadPrefabFromFile(gAssets / reference, prefab, &error);
        prefab.entities[0].events[0].useTag = true;
        prefab.entities[0].events[0].tagId = LinkTag("Switch 1");
        LevelSerialization::SavePrefabToFile(gAssets / reference, prefab, &error);
        Prefab::Invalidate(reference);
    }

    // Invisible triggers. They show in the editor, not in the game.
    const auto trigger = [](const Str& name, const float radius, const float height,
                            const std::function<void(Entity&)>& fill) {
        MakePrefab("Prefabs/Level Logic/" + name + ".prefab", false, [&](Level& level, Entity& e) {
            e.GetComponent<ComponentTransform>()->scale = {1, 1, 1};
            AddCapsule(level, e, radius, height, true);
            AddBody(e, true);
            fill(e);
        });
    };

    PayloadEntityCollide playerTouch;
    playerTouch.filter = Only("Player");

    for (const Str name : {"Exit Trigger", "Secret Exit Trigger"}) {
        trigger(name, 16, 32, [&](Entity& e) {
            AddLua(e, "Scripts/Level Logic/LevelExit");
            e.events.push_back(Ev(playerTouch, {Self("Press"), Self("Exit"), Tagged("Intermission", "Show")}, {}, 1));
            e.dispatches.push_back(Dp("Press", Play("World/switch exit")));
            e.dispatches.push_back(Dp("Exit", PayloadDispatchEntityCallFunction{"Exit"}));
        });
    }
    // Secrets are a floor preset (Presets/Secret), made by LevelB::MakeSecret.
    trigger("Walk Over Trigger", 16, 32, [&](Entity& e) {
        // Fires the event tag "Trigger 1" once, when the player walks here.
        Event linked = Ev(playerTouch, {}, {}, 1);
        linked.useTag = true;
        linked.tagId = LinkTag("Trigger 1");
        e.events.push_back(linked);
    });
    trigger("Teleport Trigger", 8, 16, [&](Entity& e) {
        ComponentScript& teleporter = AddLua(e, "Scripts/Level Logic/Teleporter");
        teleporter.publicValues["fogPrefab"] = PrefabRef("Prefabs/Effects/Teleport Fog.prefab");
    });
    MakePrefab("Prefabs/Level Logic/Teleport Destination.prefab", false, [&](Level&, Entity& e) {
        e.GetComponent<ComponentTransform>()->scale = {1, 1, 1};
    });
    // Doom's A_BossDeath: a Lua Signal once every enemy of one kind is dead (BossDeath.lua).
    MakePrefab("Prefabs/Level Logic/Boss Death.prefab", false, [&](Level&, Entity& e) {
        e.GetComponent<ComponentTransform>()->scale = {1, 1, 1};
        AddLua(e, "Scripts/Level Logic/BossDeath");
    });
    // Doom's story text between episodes, on the "Text Screen" UI layout (TextScreen.lua).
    MakePrefab("Prefabs/Level Logic/Text Screen.prefab", false, [&](Level&, Entity& e) {
        e.GetComponent<ComponentTransform>()->scale = {1, 1, 1};
        AddLua(e, "Scripts/UI/TextScreen");
    });
}

// ── People ──────────────────────────────────────────────────────────────────

// Talks when the player presses Use on it: change its Talk dispatch's text.
inline void MakeNpc() {
    MakePrefab("Prefabs/NPCs/NPC.prefab", false, [&](Level& level, Entity& e) {
        auto* sprite = AddSprite(e, 72, 54, true);
        for (size_t side = 0; side < sprite->textureFileNames.size(); ++side)
            sprite->textureFileNames[side] = "Sprites/Player/Player/A" + std::to_string(side) + ".png";
        AddCapsule(level, e, 5.0f, 14.0f);
        // Only Use notices this one. In 3rd person the crosshair is beside and above the player,
        // and would miss the body of somebody standing right in front.
        AddCapsule(level, e, 8.0f, 24.0f, true);
        e.GetComponent<ComponentTransform>()->heightMode = HeightMode::FLOOR;

        PayloadReceiveRay use;
        use.rayType = RayType::INTERACT;
        use.filter = Only("Player");
        e.events.push_back(Ev(use, {Self("Talk")}));
        e.dispatches.push_back(Dp("Talk", Say("Hello, marine. I didn't expect to see anyone else alive down here. Watch your step!")));
    });
}

// ── The player ──────────────────────────────────────────────────────────────

inline void MakePlayer(const std::vector<Str>& weaponViews) {
    MakePrefab("Prefabs/Player/Player.prefab", false, [&](Level& level, Entity& e) {
        e.tagIds = {Tag("Player")};
        auto* transform = e.GetComponent<ComponentTransform>();
        transform->scale = {1, 1, 1};

        level.ActivateCamera(*AddCamera(e));
        auto* controller = e.AddComponent<ComponentPlayerController>();
        level.ActivatePlayerController(*controller);
        // Doom's pace at this kit's scale. doom_units.py then sets Doom's own
        // numbers; friction is per second, so it needs no scaling.
        controller->speed = 100.0f;
        controller->runningSpeed = 132.0f;
        controller->strafeSpeed = 96.0f;
        controller->runningStrafeSpeed = 105.6f;
        controller->canOnlyRunForwards = false;
        controller->stayOnSteps = false; // Doom falls off steps
        controller->alwaysRun = true; // runs without Shift; holding Shift walks
        controller->friction = 3.445f;
        controller->viewBob = true;
        controller->viewBobAmount = 2.0f; // Doom's 8 after doom_units.py
        controller->viewBobSpeed = 1.75f;
        controller->airControl = 0.25f;
        controller->eyeHeight = 10.25f;
        controller->useReach = 20.0f;
        controller->jumpPower = 40.0f; // Set to 0 for Doom's no jumping.

        AddCapsule(level, e, 4.0f, 14.0f);
        AddBody(e, false, 10.0f);

        AddLua(e, "Scripts/Combat/DamageRules");
        {
            ComponentScript& fx = AddLua(e, "Scripts/Combat/Fx");
            const auto effect = [](const Str& name) { return PrefabRef("Prefabs/Effects/" + name + ".prefab"); };
            fx.publicValues["bloodPrefab"] = effect("Blood");
            fx.publicValues["bloodBurstPrefab"] = effect("Blood Burst");
            fx.publicValues["gibPrefab"] = effect("Gib Chunks");
            fx.publicValues["puffPrefab"] = effect("Puff");
            fx.publicValues["debrisPrefab"] = effect("Explosion Debris");
            fx.publicValues["splashWaterPrefab"] = effect("Splash Water");
            fx.publicValues["splashNukagePrefab"] = effect("Splash Nukage");
            fx.publicValues["splashLavaPrefab"] = effect("Splash Lava");
        }
        AddLua(e, "Scripts/Player/PlayerHealth");
        AddLua(e, "Scripts/Player/Cheats");
        AddLua(e, "Scripts/Level Logic/SkillFilter"); // removes what the Easy/Normal/Hard tags leave out
        {
            auto& powerups = AddLua(e, "Scripts/Player/Powerups");
            powerups.publicValues["invulnerabilityShader"] = AssetRef("Shaders/Invulnerability.glsl");
            powerups.publicValues["invisibilityShader"] = AssetRef("Shaders/Partial Invisibility.glsl");
        }
        AddLua(e, "Scripts/Player/ViewFeel");
        AddLua(e, "Scripts/Level Logic/Teleported").publicValues["fogPrefab"] = PrefabRef("Prefabs/Effects/Teleport Fog.prefab");
        AddLua(e, "Scripts/World/LiquidSplashes");
        {
            // The boot and the throwing hand: six frames each, in UI/Actions.
            const auto action = [](const Str& name, const float seconds) {
                std::vector<Frame> frames;
                for (int i = 1; i <= 6; ++i) frames.push_back(Pic("UI/Actions/" + name + " " + std::to_string(i) + ".png", seconds));
                return AssetRef(Book("Animations/Actions/" + name + ".fpk", frames, FlipbookLoopMode::Once));
            };
            ComponentScript& quick = AddLua(e, "Scripts/Player/QuickActions");
            quick.publicValues["kickFlipbook"] = action("Kick", 0.06f);
            quick.publicValues["throwFlipbook"] = action("Throw", 0.07f);
            quick.publicValues["grenadePrefab"] = PrefabRef("Prefabs/Projectiles/Grenade.prefab");
        }
        ComponentScript& holder = AddLua(e, "Scripts/Weapons/WeaponHolder");
        for (size_t i = 0; i < weaponViews.size(); ++i)
            holder.publicValues["weapon" + std::to_string(i + 1)] = PrefabRef(weaponViews[i]);

        const auto add = [&](Dispatch d) { e.dispatches.push_back(std::move(d)); };

        // ── Every level start: forget what belongs to the last level ──
        e.events.push_back(Ev(PayloadOnStart{}, {Self("New Level")}));
        for (const char* v : {"Kills", "TotalKills", "Items", "TotalItems", "Secrets", "TotalSecrets", "Time", "MenuState",
                              "HasRedKey", "HasBlueKey", "HasYellowKey", "Berserk", "Invulnerable", "RadSuit", "Invisible", "LightAmp"})
            add(Dp("New Level", SetVar(v, 0)));

        // ── Dead last time, a new game, or Restart Level? Start again with a pistol ──
        // Restart Level sets PistolStart instead of Health: Health 0 would kill
        // the player (the Die event below) before the level reloads.
        e.events.push_back(Ev(PayloadOnStart{}, {Self("Pistol Start")}, If("Health", LE, 0)));
        e.events.push_back(Ev(PayloadOnStart{}, {Self("Pistol Start")}, If("PistolStart", EQ, 1)));
        const std::vector<std::pair<const char*, float>> fresh = {
            {"Health", 100}, {"Armor", 0}, {"ArmorType", 0}, {"Bullets", 50}, {"Shells", 0}, {"Rockets", 0}, {"Cells", 0}, {"Grenades", 2},
            {"MaxBullets", 200}, {"MaxShells", 50}, {"MaxRockets", 50}, {"MaxCells", 300}, {"MaxGrenades", 20}, {"HasBackpack", 0}, {"HasFist", 1},
            {"HasPistol", 1}, {"HasChainsaw", 0}, {"HasShotgun", 0}, {"HasSuperShotgun", 0}, {"HasMinigun", 0},
            {"HasRocketLauncher", 0}, {"HasPlasmaRifle", 0}, {"HasSKAG", 0}};
        for (const auto& [v, value] : fresh) add(Dp("Pistol Start", SetVar(v, value)));
        add(Dp("Pistol Start", SetVar("PistolStart", 0)));

        // ── Time on the intermission screen ──
        PayloadTimer second;
        second.interval = 1.0f;
        second.firstDelay = 1.0f;
        e.events.push_back(Ev(second, {Self("Tick")}));
        add(Dp("Tick", AddVar("Time", 1)));

        // ── Ammo can't go over its maximum ──
        for (const auto& [v, normal, backpack] : std::vector<std::tuple<Str, float, float>>{
                 {"Bullets", 200, 400}, {"Shells", 50, 100}, {"Rockets", 50, 100}, {"Cells", 300, 600}, {"Grenades", 20, 40}}) {
            e.events.push_back(Ev(PayloadConditionMet{}, {Self("Cap " + v)}, IfVars(v, GT, "Max" + v)));
            add(Dp("Cap " + v, SetVar(v, normal), 0.0f, {ThenIf(Self("Cap " + v + " Backpack"), If("HasBackpack", EQ, 1))}));
            add(Dp("Cap " + v + " Backpack", SetVar(v, backpack)));
        }

        // ── Called by health and armor pickups, so they stop at their limit ──
        add(Dp("Cap Health 100", SetVar("Health", 100)));
        add(Dp("Cap Health 200", SetVar("Health", 200)));
        add(Dp("Cap Armor 200", SetVar("Armor", 200)));
        add(Dp("Green Armor Type", SetVar("ArmorType", 1)));

        // ── Called by key pickups. The tag is what locked doors check ──
        for (const char* color : {"Red", "Blue", "Yellow"}) {
            PayloadDispatchChangeTag addTag;
            addTag.tag = Tag(Str(color) + "Key");
            add(Dp(Str("Get ") + color + " Key", addTag));
            add(Dp(Str("Get ") + color + " Key", SetVar(Str("Has") + color + "Key", 1)));
        }

        // ── Called by powerups: they run here because the pickup is gone by the time they end ──
        add(Dp("Get Invulnerability", SetVar("Invulnerable", 1), 0.0f, {Then(Self("End Invulnerability"), 30.0f)}));
        add(Dp("End Invulnerability", SetVar("Invulnerable", 0)));
        add(Dp("Get Radiation Suit", SetVar("RadSuit", 1), 0.0f, {Then(Self("End Radiation Suit"), 60.0f)}));
        add(Dp("End Radiation Suit", SetVar("RadSuit", 0)));
        // Doom's times: 60 s invisible, 120 s goggles. What they do is in Powerups.lua.
        add(Dp("Get Partial Invisibility", SetVar("Invisible", 1), 0.0f, {Then(Self("End Partial Invisibility"), 60.0f)}));
        add(Dp("End Partial Invisibility", SetVar("Invisible", 0)));
        add(Dp("Get Vision Goggles", SetVar("LightAmp", 1), 0.0f, {Then(Self("End Vision Goggles"), 120.0f)}));
        add(Dp("End Vision Goggles", SetVar("LightAmp", 0)));
        add(Dp("Get Computer Map", PayloadDispatchEntityCallFunction{"RevealMap"}));

        // ── Called by enemies and toxic floors. See PlayerHealth.lua ──
        add(Dp("Take Damage", PayloadDispatchEntityCallFunction{"TakeIncomingDamage"}));

        // ── Dying ──
        e.events.push_back(Ev(PayloadConditionMet{}, {Self("Die"), Tagged("Death Screen", "Show")}, If("Health", LE, 0)));
        add(Dp("Die", Play("Player/death")));
        add(Dp("Die", SetVar("MenuState", 2)));
        add(Dp("Die", SetF(FieldComponent::PLAYER_CONTROLLER, "speed", Num(0))));
        add(Dp("Die", SetF(FieldComponent::PLAYER_CONTROLLER, "runningSpeed", Num(0))));
        add(Dp("Die", SetF(FieldComponent::PLAYER_CONTROLLER, "strafeSpeed", Num(0))));
        add(Dp("Die", SetF(FieldComponent::PLAYER_CONTROLLER, "runningStrafeSpeed", Num(0))));
        add(Dp("Die", SetF(FieldComponent::PLAYER_CONTROLLER, "jumpPower", Num(0))));
        {
            auto sink = SetF(FieldComponent::PLAYER_CONTROLLER, "eyeHeight", Num(2.5f));
            sink.overTime = true;
            sink.speed = 12.0f;
            add(Dp("Die", sink));
        }
    });
}
