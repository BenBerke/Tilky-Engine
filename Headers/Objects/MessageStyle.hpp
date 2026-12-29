#ifndef TILKY_ENGINE_MESSAGESTYLE_HPP
#define TILKY_ENGINE_MESSAGESTYLE_HPP

#include <cstdint>
#include <string>

#include "Headers/Math/Vector/Vector2.hpp"
#include "Headers/Math/Vector/Vector4.hpp"

// Names one of the project's message templates (MessageTemplates). In a
// dispatch, 0 is the level's own pick (WorldSettings::messageTemplate).
using MessageTemplateID = uint32_t;
inline constexpr MessageTemplateID LEVEL_MESSAGE_TEMPLATE = 0;
inline constexpr MessageTemplateID DEFAULT_MESSAGE_TEMPLATE_ID = 1; // always exists

// Where Show Message text sits on screen.
enum class MessageAnchor : uint8_t {
    TOP_LEFT, TOP_CENTER, TOP_RIGHT,
    MIDDLE_LEFT, CENTER, MIDDLE_RIGHT,
    BOTTOM_LEFT, BOTTOM_CENTER, BOTTOM_RIGHT
};

enum class MessageTextAlign : uint8_t { LEFT, CENTER, RIGHT };

// How a message template's messages look (MessageTemplates). Sizes are pixels at the project's UI Reference Height,
// scaled with the window like UI Text's Font Size.
struct MessageStyle {
    std::string font; // relative to Assets, with its extension; empty = the default font
    float fontSize = 36.0f;

    MessageAnchor anchor = MessageAnchor::TOP_CENTER;
    Vector2 offset = {0.0f, 100.0f}; // from the anchor, +x right, +y down
    MessageTextAlign align = MessageTextAlign::CENTER; // the lines inside the box
    float wrapWidth = 0.0f; // lines longer than this wrap between words; 0 = no wrapping

    bool background = false;
    Vector4 backgroundColor = {0.0f, 0.0f, 0.0f, 0.6f}; // RGBA 0..1, tints the texture
    std::string backgroundTexture; // stretched over the box; empty = a solid box
    Vector2 padding = {16.0f, 8.0f}; // between the text and the box's edges

    bool shadow = false;
    Vector4 shadowColor = {0.0f, 0.0f, 0.0f, 0.75f};
    Vector2 shadowOffset = {2.0f, 2.0f};

    bool outline = false;
    Vector4 outlineColor = {0.0f, 0.0f, 0.0f, 1.0f};
    float outlineThickness = 2.0f;

    // Seconds, inside the message's duration (shortened together if they
    // don't fit in it).
    float fadeIn = 0.0f;
    float fadeOut = 0.0f;

    // The text appears letter by letter, and the message's duration starts
    // once all of it is there. Delays are seconds after the character; the
    // pauses come on top, where a word ends in . ! ? or in , ; :
    bool typewriter = false;
    float letterDelay = 0.03f;
    float spaceDelay = 0.03f;
    float sentencePause = 0.3f;
    float commaPause = 0.15f;
    std::string typingSound; // relative to Assets, with its extension; empty = silent
    float typingSoundVolume = 1.0f;
    int typingSoundInterval = 2; // played every this many letters
    float typingSoundPitchVariation = 0.05f; // each one's pitch is 1 +- up to this

    // Off: a new message replaces the shown one. On: messages stack, newest
    // at the top, `spacing` apart, the oldest going once there are more
    // than `maxMessages`.
    bool stack = false;
    int maxMessages = 5;
    float spacing = 8.0f;

    bool operator==(const MessageStyle&) const = default;
};

#endif
