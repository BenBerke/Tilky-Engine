#version 430 core

layout(location = 0) in vec2 aLocalPos;
layout(location = 1) in vec2 aUV;

uniform vec2 uScreenSize;
uniform vec2 uPosition;
uniform vec2 uSize;

uniform float rotation;

out vec2 vUV;
out vec2 vScreen; // -1..1 across the screen, y up

void main() {
    float s = sin(rotation);
    float c = cos(rotation);

    // Turned in pixels, around the rectangle's centre: turning the unit
    // square and stretching it afterwards would skew anything not square.
    vec2 fromCenter = aLocalPos * uSize;
    vec2 pixelPos = uPosition + uSize * 0.5 + vec2(fromCenter.x * c - fromCenter.y * s, fromCenter.x * s + fromCenter.y * c);

    vec2 ndc;
    ndc.x = (pixelPos.x / uScreenSize.x) * 2.0 - 1.0;
    ndc.y = 1.0 - (pixelPos.y / uScreenSize.y) * 2.0;

    gl_Position = vec4(ndc, 0.0, 1.0);
    vScreen = ndc;

    vUV = vec2(aUV.x, 1.0 - aUV.y);
}