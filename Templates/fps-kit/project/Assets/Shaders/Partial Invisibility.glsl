// Shaders/Partial Invisibility.glsl
//
// Doom's Partial Invisibility look on your own weapon: while the power-up
// lasts, the gun in your hands turns into the same darkened shimmer as a
// spectre (Shaders/Fuzz.glsl), showing the room behind it, jiggled.
//
// ── How it is wired in the kit ───────────────────────────────────────────────
//
// The Powerups script on the Player does it, only while the Invisible variable
// isn't 0 (the "Get Partial Invisibility" dispatch sets it for 60 seconds):
//   - It gives the HUD's Weapon View and Action View (the kick and the throwing
//     hand) Shader Mask 8 and ticks Draw Only To Mask, so the weapon is not
//     painted, only marked with 8 in the shader mask.
//   - It adds this shader to the post shaders, and sets its `mask` to the
//     script's Invisible Mask (8), so the two always agree.
// When the power-up ends it takes both away again.
//
// The Weapon View and Action View have "Affected by Post Shaders" ticked:
// that draws them before the post shaders run, so they can be in the mask at
// all. HUD images without that tick are drawn on top afterwards, and can't be.
//
// Why a shader of its own instead of Fuzz.glsl with mask 8? Fuzz.glsl runs all
// the time for the spectres; this one runs only while you're invisible, and
// the two can be tuned apart (a stronger fuzz on the weapon, for example).
// Monsters aren't affected: they still see you and aim at you normally.
//
// ── What the engine gives every post shader ──────────────────────────────────
//
//   uScene          the picture drawn so far (read it with texture(uScene, uv))
//   vUV             this pixel's place on screen: (0, 0) bottom left, (1, 1) top right
//   FragColor       what this pixel becomes; every shader must set it
//   uResolution     the picture's size in pixels
//   uTime           seconds since the level started
//   SurfaceMask(uv) the Shader Mask number of whatever was drawn at uv (0 = none)

// ── Settings ─────────────────────────────────────────────────────────────────

// The Shader Mask number of the weapon. The Powerups script sets it to its
// Invisible Mask every time it adds this shader, so change it there.
uniform int mask = 8;

// How much darker the fuzz is than the room behind: 0 = not at all, 1 = black.
// Doom used its light table 6 of 32, about 0.2, but that is hard to see in a
// dark room on a modern screen; 0.35 shows the shape better.
uniform float darkness = 0.35;

// One fuzz pixel in screen pixels. 0 = Doom's (the screen height / 200).
uniform float pixelSize = 0.0;

// New patterns per second. Doom: 35.
uniform float speed = 35.0;

// ── The shader ───────────────────────────────────────────────────────────────

// A number from 0 to 1 that looks random but is always the same for the same point.
float Hash(vec2 point) {
    return fract(sin(dot(point, vec2(12.9898, 78.233))) * 43758.5453);
}

void main() {
    vec4 scene = texture(uScene, vUV);

    // Everything that isn't the weapon stays as it is.
    if (SurfaceMask(vUV) != mask) {
        FragColor = scene;
        return;
    }

    // Square fuzz pixels, as big as Doom's at this screen height.
    float size = pixelSize > 0.0 ? pixelSize : max(1.0, uResolution.y / 200.0);
    vec2 cell = floor(vUV * uResolution / size);
    float frame = floor(uTime * speed);

    // One fuzz pixel up or down, a new random pick for every fuzz pixel and frame.
    // The extra 31.7 makes the weapon's pattern differ from a spectre's.
    float shift = Hash(cell + vec2(frame * 7.13 + 31.7, frame * 3.71)) < 0.5 ? -1.0 : 1.0;
    vec3 behind = texture(uScene, vUV + vec2(0.0, shift * size / uResolution.y)).rgb;

    FragColor = vec4(behind * (1.0 - darkness), 1.0);
}
