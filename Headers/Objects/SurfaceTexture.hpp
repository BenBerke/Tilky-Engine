#ifndef TILKY_ENGINE_SURFACE_TEXTURE_HPP
#define TILKY_ENGINE_SURFACE_TEXTURE_HPP

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../Math/Vector/Vector2.hpp"
#include "../Math/Vector/Vector4.hpp"

// How a surface's frames play once the last one is reached.
enum class TextureAnimationMode : int {
    Loop = 0,     // 1 2 3 1 2 3 ...
    PingPong = 1, // 1 2 3 2 1 2 ... (the end frames are not shown twice)
    Once = 2,     // 1 2 3, then stays on 3
};

struct TextureAnimationModeInfo {
    TextureAnimationMode mode;
    const char* name;     // level files and the Lua TextureAnimation table
    const char* labelKey; // editor label (localisation key)
    const char* tooltipKey;
};

inline constexpr std::array TEXTURE_ANIMATION_MODES = {
    TextureAnimationModeInfo{TextureAnimationMode::Loop, "Loop", "texture.animation.loop", "editor.tooltip.texture.animation.loop"},
    TextureAnimationModeInfo{TextureAnimationMode::PingPong, "PingPong", "texture.animation.ping_pong", "editor.tooltip.texture.animation.ping_pong"},
    TextureAnimationModeInfo{TextureAnimationMode::Once, "Once", "texture.animation.once", "editor.tooltip.texture.animation.once"},
};

inline const TextureAnimationModeInfo* FindTextureAnimationMode(const TextureAnimationMode mode) {
    for (const TextureAnimationModeInfo& info : TEXTURE_ANIMATION_MODES) if (info.mode == mode) return &info;
    return nullptr;
}

inline std::optional<TextureAnimationMode> FindTextureAnimationModeByName(const std::string_view name) {
    for (const TextureAnimationModeInfo& info : TEXTURE_ANIMATION_MODES) if (name == info.name) return info.mode;
    return std::nullopt;
}

inline std::optional<TextureAnimationMode> TextureAnimationModeFromInt(const int value) {
    for (const TextureAnimationModeInfo& info : TEXTURE_ANIMATION_MODES) if (static_cast<int>(info.mode) == value) return info.mode;
    return std::nullopt;
}

// One step of a surface animation: show `texture` for `duration` seconds,
// placed by its own offset, scale and flips, scrolling at its own speed,
// tinted by its own color.
struct TextureFrame {
    std::string texture;
    float duration = 0.5f;

    Vector2 textureOffset = {0.0f, 0.0f}; // map units
    Vector2 textureScale = {1.0f, 1.0f};  // repeats; 1 = the texture's own size
    bool flipTextureX = false;
    bool flipTextureY = false;
    Vector2 offsetPerSecond = {0.0f, 0.0f}; // map units per second while this frame shows
    // RGBA, not clamped. On a floor or ceiling it is the surface's color; on
    // a wall piece it multiplies the wall's color, and alpha 0 hides the
    // piece (the sky or what's behind shows there).
    Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f};

    // Exact compares: this spots whether an edit wrote a field.
    bool operator==(const TextureFrame& other) const {
        return texture == other.texture && duration == other.duration &&
               textureOffset.x == other.textureOffset.x && textureOffset.y == other.textureOffset.y &&
               textureScale.x == other.textureScale.x && textureScale.y == other.textureScale.y &&
               flipTextureX == other.flipTextureX && flipTextureY == other.flipTextureY &&
               offsetPerSecond.x == other.offsetPerSecond.x && offsetPerSecond.y == other.offsetPerSecond.y &&
               SameColor(color, other.color);
    }

    [[nodiscard]] static bool SameColor(const Vector4& a, const Vector4& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
    }

    [[nodiscard]] bool HasDefaultColor() const { return SameColor(color, {1.0f, 1.0f, 1.0f, 1.0f}); }

    // Copies the placement: everything but the texture, duration and color.
    void CopyPlacement(const TextureFrame& from) {
        textureOffset = from.textureOffset;
        textureScale = from.textureScale;
        flipTextureX = from.flipTextureX;
        flipTextureY = from.flipTextureY;
        offsetPerSecond = from.offsetPerSecond;
    }
};

// What a wall piece, floor or ceiling shows: one or more frames played in
// order. One frame is a plain, still texture. No frames (or only empty ones)
// means untextured; a frame with no texture still has a color, so an
// untextured surface can be tinted. Each frame carries its own placement, color and scroll speed;
// the scroll itself is one running value whose speed is the showing frame's,
// so changing frames never makes the texture jump.
//
// Timing comes from one clock per level (Level::surfaceClock), so every
// surface with the same frames shows the same frame at the same moment, and
// the scroll is worked out from that clock too. `phaseOffset` (saved) shifts
// one surface along that clock. Loop and PingPong always follow it; Once
// counts from when its frames were last set (ResetTiming), so a triggered
// one-shot still plays from frame 1.
//
// `frameTime`, the scroll and the start time are runtime state: never saved,
// ignored by ==, set by Sync from Level::UpdateSurfaceAnimations during Play
// and in the 3D editor view. Everything that only cares about "the" texture (the 2D
// canvas, tiling, stair building, same-texture selection) uses the first
// frame; the renderer and Lua's getters use the current one.
struct SurfaceTexture {
    std::vector<TextureFrame> frames;
    TextureAnimationMode animation = TextureAnimationMode::Loop;
    float phaseOffset = 0.0f; // seconds ahead (+) or behind (-) the level clock

    // Doubles, so hours of scrolling don't wear the precision down; the
    // renderer wraps the scroll by the texture's tile size before the GPU.
    double frameTime = 0.0;
    double scrollX = 0.0;
    double scrollY = 0.0;

    // The level clock time this surface's timeline started at: 0 (the
    // shared timeline) unless ResetTiming restarted a Once animation or a
    // script restarted it. A pending start takes the clock at the next Sync.
    double startTime = 0.0;
    bool startPending = false;

    // A new frame shows for at least this long, so a zero duration can't
    // make a frame vanish or the loop spin forever.
    static constexpr float MIN_FRAME_DURATION = 0.001f;
    static constexpr float DEFAULT_FRAME_DURATION = 0.5f;

    bool operator==(const SurfaceTexture& other) const {
        return frames == other.frames && animation == other.animation && phaseOffset == other.phaseOffset;
    }

    // The frame showing right now, or default placement with no texture.
    [[nodiscard]] const TextureFrame& Shown() const {
        static const TextureFrame NONE;
        if (frames.empty()) return NONE;
        return frames[static_cast<size_t>(CurrentFrameIndex())];
    }

    // The first frame, or default placement with no texture.
    [[nodiscard]] const TextureFrame& FirstFrame() const {
        static const TextureFrame NONE;
        return frames.empty() ? NONE : frames.front();
    }

    // The showing frame's color (white with no frames): what the renderer,
    // collision and Lua's getters use.
    [[nodiscard]] Vector4 ShownColor() const { return Shown().color; }

    // Writes `color` to every frame. An untextured surface without frames
    // gets one empty frame to hold it (a white one needs none).
    void SetColor(const Vector4& color) {
        if (frames.empty()) {
            if (TextureFrame::SameColor(color, {1.0f, 1.0f, 1.0f, 1.0f})) return;
            frames.emplace_back();
        }
        for (TextureFrame& frame : frames) frame.color = color;
    }

    // Runs `edit` on every frame: how a single value (an offset nudge, an
    // alignment, a script writing topTextureOffset) applies to them all.
    template<typename Edit>
    void ForEachFrame(Edit&& edit) {
        for (TextureFrame& frame : frames) edit(frame);
    }

    // Field by field, frame by frame: what changed between `before` and
    // `after` is written to `target`, so an edit to one frame's offset on
    // one surface doesn't also copy its textures onto every other one. A
    // change in frame count (or a target with a different count) copies
    // all the frames. Returns true if anything was written.
    static bool ApplyChange(const SurfaceTexture& before, const SurfaceTexture& after, SurfaceTexture& target) {
        if (before == after) return false;

        bool wrote = false;

        if (after.animation != before.animation) {
            target.animation = after.animation;
            target.ResetTiming();
            wrote = true;
        }

        if (after.phaseOffset != before.phaseOffset) {
            target.phaseOffset = after.phaseOffset;
            wrote = true;
        }

        if (after.frames.size() != before.frames.size() || target.frames.size() != before.frames.size()) {
            if (!(after.frames == before.frames)) {
                target.frames = after.frames;
                target.ResetTiming();
                wrote = true;
            }
            return wrote;
        }

        for (size_t i = 0; i < after.frames.size(); ++i) {
            const TextureFrame& a = after.frames[i];
            const TextureFrame& b = before.frames[i];
            TextureFrame& t = target.frames[i];

            if (a.texture != b.texture) { t.texture = a.texture; wrote = true; }
            if (a.duration != b.duration) { t.duration = a.duration; wrote = true; }
            if (a.textureOffset.x != b.textureOffset.x || a.textureOffset.y != b.textureOffset.y) { t.textureOffset = a.textureOffset; wrote = true; }
            if (a.textureScale.x != b.textureScale.x || a.textureScale.y != b.textureScale.y) { t.textureScale = a.textureScale; wrote = true; }
            if (a.flipTextureX != b.flipTextureX) { t.flipTextureX = a.flipTextureX; wrote = true; }
            if (a.flipTextureY != b.flipTextureY) { t.flipTextureY = a.flipTextureY; wrote = true; }
            if (a.offsetPerSecond.x != b.offsetPerSecond.x || a.offsetPerSecond.y != b.offsetPerSecond.y) { t.offsetPerSecond = a.offsetPerSecond; wrote = true; }
            if (!TextureFrame::SameColor(a.color, b.color)) { t.color = a.color; wrote = true; }
        }

        return wrote;
    }

    // The first frame's texture: what the surface "is" outside Play.
    [[nodiscard]] const std::string& First() const {
        static const std::string NONE;
        return frames.empty() ? NONE : frames.front().texture;
    }

    // A still surface showing `texture` (none if it is empty).
    [[nodiscard]] static SurfaceTexture Single(std::string texture) {
        SurfaceTexture result;
        result.Set(std::move(texture));
        return result;
    }

    // True if no frame has a texture.
    [[nodiscard]] bool Empty() const {
        return std::ranges::all_of(frames, [](const TextureFrame& frame) { return frame.texture.empty(); });
    }

    // Only the first frame, or any frame, uses `texture`.
    [[nodiscard]] bool Uses(const std::string& texture) const {
        return std::ranges::any_of(frames, [&](const TextureFrame& frame) { return frame.texture == texture; });
    }

    // Replaces every frame with one still frame of `texture` (none if it is
    // empty). It keeps the first frame's duration, placement, color and
    // scroll speed, so a scrolling surface keeps scrolling with its new
    // texture. Clearing the texture keeps an empty frame only to hold a
    // color that isn't white.
    void Set(std::string texture) {
        TextureFrame frame = FirstFrame();
        frames.clear();
        frame.texture = std::move(texture);
        if (!frame.texture.empty() || !frame.HasDefaultColor()) frames.push_back(std::move(frame));
        ResetTiming();
    }

    // Takes `from`'s frames (textures, durations), animation and phase offset, but keeps
    // this surface's own placement: frame i keeps the offset, scale, flips
    // scroll speed and color of this surface's frame i (its last one past the end).
    // An untextured surface has the default placement (offset 0, scale 1,
    // no flip, white), not `from`'s. What a texture-only paste does.
    void PasteFramesKeepingPlacement(const SurfaceTexture& from) {
        static const TextureFrame DEFAULT_PLACEMENT;

        std::vector<TextureFrame> pasted = from.frames;
        for (size_t i = 0; i < pasted.size(); ++i) {
            const TextureFrame& own = frames.empty() ? DEFAULT_PLACEMENT : frames[std::min(i, frames.size() - 1)];
            pasted[i].CopyPlacement(own);
            pasted[i].color = own.color;
        }
        frames = std::move(pasted);
        animation = from.animation;
        phaseOffset = from.phaseOffset;
        ResetTiming();
    }

    // A new last frame, placed like the current last one.
    void AddFrame(std::string texture, const float duration = DEFAULT_FRAME_DURATION) {
        TextureFrame frame = frames.empty() ? TextureFrame{} : frames.back();
        frame.texture = std::move(texture);
        frame.duration = duration;
        frames.push_back(std::move(frame));
    }

    void Clear() {
        frames.clear();
        ResetTiming();
    }

    // After the frames or the animation mode changed: Loop and PingPong go
    // back on the shared level timeline, Once starts again from frame 1.
    void ResetTiming() {
        if (animation == TextureAnimationMode::Once) startPending = true;
        else {
            startTime = 0.0;
            startPending = false;
        }
    }

    // From frame 1 now, whatever the mode (a script's Restart...Animation).
    // The surface then runs that far behind the shared timeline until the
    // next level load or Play; its scroll starts over with it.
    void RestartFromFirstFrame() { startPending = true; }

    // Back on the shared timeline at its start (level load, Play).
    void ResetToLevelStart() {
        startTime = 0.0;
        startPending = false;
        frameTime = 0.0;
        scrollX = 0.0;
        scrollY = 0.0;
    }

    // Renames `from` to `to` in every frame. Returns true if one changed.
    bool ReplaceTexture(const std::string& from, const std::string& to) {
        bool changed = false;
        for (TextureFrame& frame : frames) {
            if (frame.texture != from) continue;
            frame.texture = to;
            changed = true;
        }
        return changed;
    }

    // Puts the frame and the scroll where the level clock (seconds since
    // the level started) says they are.
    void Sync(const double clock) {
        if (startPending) {
            startTime = clock;
            startPending = false;
        }

        const double t = clock - startTime + static_cast<double>(phaseOffset);
        scrollX = scrollY = 0.0;

        if (frames.size() <= 1) {
            frameTime = 0.0;
            if (!frames.empty()) ScrollFor(0, t);
            return;
        }

        if (animation == TextureAnimationMode::Once) {
            const double total = TotalDuration();
            frameTime = std::clamp(t, 0.0, total);

            // Before the start it scrolls (backwards in time) at frame 1's
            // speed; past the end at the last frame's, which stays.
            if (t <= 0.0) ScrollFor(0, t);
            else {
                ScrollThrough(std::min(t, total), false);
                if (t > total) ScrollFor(static_cast<int>(frames.size()) - 1, t - total);
            }
            return;
        }

        const double cycle = CycleLength();
        const double cycles = std::floor(t / cycle);
        frameTime = std::clamp(t - cycles * cycle, 0.0, cycle);

        // Whole cycles at one cycle's travel each, then the part cycle.
        ScrollThrough(cycle, true);
        const double perCycleX = scrollX, perCycleY = scrollY;

        scrollX = scrollY = 0.0;
        ScrollThrough(frameTime, true);
        scrollX += perCycleX * cycles;
        scrollY += perCycleY * cycles;
    }

    // The scroll so far, wrapped into one repeat of a `tileSize` texture.
    [[nodiscard]] Vector2 WrappedScroll(const Vector2 tileSize) const {
        const auto wrap = [](const double value, const float tile) {
            return tile > 0.0f ? static_cast<float>(std::fmod(value, static_cast<double>(tile))) : static_cast<float>(value);
        };
        return {wrap(scrollX, tileSize.x), wrap(scrollY, tileSize.y)};
    }

    // Zero-based index of the frame showing at `frameTime`.
    [[nodiscard]] int CurrentFrameIndex() const {
        const int count = static_cast<int>(frames.size());
        if (count <= 1) return 0;

        double t = frameTime;

        if (animation == TextureAnimationMode::Once) {
            for (int i = 0; i < count; ++i) {
                t -= Duration(i);
                if (t < 0.0) return i;
            }
            return count - 1;
        }

        const double cycle = CycleLength();
        if (cycle > 0.0) t = std::fmod(std::max(t, 0.0), cycle);

        // Forward through every frame...
        for (int i = 0; i < count; ++i) {
            t -= Duration(i);
            if (t < 0.0) return i;
        }

        // ...then, for ping-pong, back through the inner ones.
        if (animation == TextureAnimationMode::PingPong) {
            for (int i = count - 2; i >= 1; --i) {
                t -= Duration(i);
                if (t < 0.0) return i;
            }
            return 0;
        }

        return count - 1;
    }

    // The texture showing right now.
    [[nodiscard]] const std::string& Current() const {
        static const std::string NONE;
        if (frames.empty()) return NONE;
        return frames[static_cast<size_t>(CurrentFrameIndex())].texture;
    }

private:
    // Adds frame `index`'s speed for `seconds` to the scroll.
    void ScrollFor(const int index, const double seconds) {
        const Vector2 speed = frames[static_cast<size_t>(index)].offsetPerSecond;
        scrollX += static_cast<double>(speed.x) * seconds;
        scrollY += static_cast<double>(speed.y) * seconds;
    }

    // Adds the scroll over the first `seconds` of one pass: every frame,
    // then (ping-pong, `wholeCycle`) the way back through the inner ones.
    void ScrollThrough(double seconds, const bool wholeCycle) {
        const auto step = [&](const int index) {
            if (seconds <= 0.0) return;
            const double spent = std::min(seconds, Duration(index));
            ScrollFor(index, spent);
            seconds -= spent;
        };

        const int count = static_cast<int>(frames.size());
        for (int i = 0; i < count; ++i) step(i);
        if (wholeCycle && animation == TextureAnimationMode::PingPong)
            for (int i = count - 2; i >= 1; --i) step(i);
    }

    [[nodiscard]] double Duration(const int index) const {
        return std::max(frames[static_cast<size_t>(index)].duration, MIN_FRAME_DURATION);
    }

    [[nodiscard]] double TotalDuration() const {
        double total = 0.0;
        for (int i = 0; i < static_cast<int>(frames.size()); ++i) total += Duration(i);
        return total;
    }

    // One full pass: every frame, plus the way back for ping-pong.
    [[nodiscard]] double CycleLength() const {
        double cycle = TotalDuration();
        if (animation == TextureAnimationMode::PingPong)
            for (int i = 1; i + 1 < static_cast<int>(frames.size()); ++i) cycle += Duration(i);
        return cycle;
    }
};

// How a sky surface wraps its texture around the camera.
enum class SurfaceSkyProjection : int {
    Cylinder = 0,        // DOOM's sky, like World Settings' Cylinder sky
    Equirectangular = 1, // one 360 x 180 degree image
};

struct SurfaceSkyProjectionInfo {
    SurfaceSkyProjection projection;
    const char* name;     // level files and the Lua SkyProjection table
    const char* labelKey; // editor label (localisation key)
    const char* tooltipKey;
};

inline constexpr std::array SURFACE_SKY_PROJECTIONS = {
    SurfaceSkyProjectionInfo{SurfaceSkyProjection::Cylinder, "Cylinder", "surface.sky_projection.cylinder", "editor.tooltip.surface.sky_projection.cylinder"},
    SurfaceSkyProjectionInfo{SurfaceSkyProjection::Equirectangular, "Equirectangular", "surface.sky_projection.equirectangular", "editor.tooltip.surface.sky_projection.equirectangular"},
};

inline const SurfaceSkyProjectionInfo* FindSurfaceSkyProjection(const SurfaceSkyProjection projection) {
    for (const SurfaceSkyProjectionInfo& info : SURFACE_SKY_PROJECTIONS) if (info.projection == projection) return &info;
    return nullptr;
}

inline std::optional<SurfaceSkyProjection> FindSurfaceSkyProjectionByName(const std::string_view name) {
    for (const SurfaceSkyProjectionInfo& info : SURFACE_SKY_PROJECTIONS) if (name == info.name) return info.projection;
    return std::nullopt;
}

// A floor, ceiling or wall piece drawn as a sky (DOOM's F_SKY1): whatever
// texture it holds is wrapped around the camera at infinite distance, so
// it shows a sky instead of a flat picture, unlit. The surface still hides
// what's behind it. The projection is kept while the tick is off.
struct SurfaceSky {
    bool enabled = false;
    SurfaceSkyProjection projection = SurfaceSkyProjection::Cylinder;

    bool operator==(const SurfaceSky&) const = default;
};

#endif //TILKY_ENGINE_SURFACE_TEXTURE_HPP
