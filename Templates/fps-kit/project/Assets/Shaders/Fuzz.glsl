// Shaders/Fuzz.glsl
//
// Doom's spectre look: a monster you can only see as a shimmer of darkened
// pixels, because what you see through it is the room behind, jiggled.
//
// ── How it is wired in the kit ───────────────────────────────────────────────
//
// 1. The Stealth Worm prefab has Shader Mask 7 and "Draw Only To Mask" ticked
//    (inspector > Information). So the engine doesn't paint the worm at all;
//    it only marks its shape with the number 7 in the shader mask, a hidden
//    picture holding one number per pixel.
// 2. This shader is in Project Settings > Default Assets > Post Shaders, so it
//    runs on every level, after the world is drawn and before the HUD.
// 3. Below, every pixel marked 7 shows the room behind it, moved one fuzz pixel
//    up or down at random and a little darker. The pattern changes 35 times a
//    second, Doom's speed, so the shape shimmers.
//
// To make anything else fuzzy (a ghost, a cloaked door, a sector's floor),
// give it Shader Mask 7 and tick Draw Only To Mask, the same as the worm.
// Without the tick it is drawn as usual and the fuzz moves its own colours.
//
// Careful: a Draw Only To Mask object is invisible while no post shader reads
// its mask. Remove this shader from the project and the Stealth Worms vanish
// completely (the editor still shows them faded, so you can find them).
//
// ── What the engine gives every post shader ──────────────────────────────────
//
// You never declare these; the engine adds them. The full list is in a new
// post shader (Asset Browser > Create File > Shader > Fragment (Post) Shader).
//   uScene         the picture drawn so far (read it with texture(uScene, uv))
//   vUV            this pixel's place on screen: (0, 0) bottom left, (1, 1) top right
//   FragColor      what this pixel becomes; every shader must set it
//   uResolution    the picture's size in pixels
//   uTime          seconds since the level started
//   SurfaceMask(uv) the Shader Mask number of whatever was drawn at uv (0 = none)

// ── Settings ─────────────────────────────────────────────────────────────────
// Change them in the shader's preview, or from Lua while the game runs, e.g.
//     Renderer.SetShaderParam("Shaders/Fuzz.glsl", "darkness", 0.5)

// The Shader Mask number this shader fuzzes. Must match the objects' mask.
// (The weapon's Partial Invisibility fuzz uses 8, in its own shader.)
uniform int mask = 7;

// How much darker the fuzz is than the room behind: 0 = not at all, 1 = black.
// Doom used its light table 6 of 32, about 0.2, but that is hard to see in a
// dark room on a modern screen; 0.35 shows the shape better.
uniform float darkness = 0.35;

// The size of one fuzz pixel, in screen pixels. 0 = Doom's: its screen was
// 200 pixels high, so one fuzz pixel is the screen height / 200.
uniform float pixelSize = 0.0;

// How often the pattern changes, per second. Doom: 35 (its tic rate).
uniform float speed = 35.0;

// ── The shader ───────────────────────────────────────────────────────────────

// A number from 0 to 1 that looks random but is always the same for the same
// point: the usual trick of taking the fraction of a big sine.
float Hash(vec2 point) {
    return fract(sin(dot(point, vec2(12.9898, 78.233))) * 43758.5453);
}

void main() {
    // The colour already here: what the world, sprites and models drew.
    vec4 scene = texture(uScene, vUV);

    // Not one of ours: leave the pixel as it is. Almost every pixel takes this
    // way out, so the shader costs very little when there's no spectre in view.
    if (SurfaceMask(vUV) != mask) {
        FragColor = scene;
        return;
    }

    // Which fuzz pixel this screen pixel belongs to. Fuzz pixels are square
    // blocks of screen pixels, so the noise looks chunky like Doom's 320x200.
    float size = pixelSize > 0.0 ? pixelSize : max(1.0, uResolution.y / 200.0);
    vec2 cell = floor(vUV * uResolution / size);

    // Which step of the animation we're on: a whole number that goes up
    // `speed` times a second.
    float frame = floor(uTime * speed);

    // Up or down by one fuzz pixel, picked again for each fuzz pixel and frame.
    // (Doom walked a fixed table of 50 ups and downs; random looks the same.)
    float shift = Hash(cell + vec2(frame * 7.13, frame * 3.71)) < 0.5 ? -1.0 : 1.0;

    // The room behind, one fuzz pixel up or down. vUV runs 0 to 1 over the
    // screen, so one fuzz pixel is size / screen height in those units.
    vec3 behind = texture(uScene, vUV + vec2(0.0, shift * size / uResolution.y)).rgb;

    FragColor = vec4(behind * (1.0 - darkness), 1.0);
}
