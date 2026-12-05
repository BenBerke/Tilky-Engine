#version 430 core

// Put in front of every user post shader (a project's .glsl) before it is
// compiled, so the file itself holds only the user's own code. Keep the names
// in step with PostShaders::BuiltInNames() and the new-shader template.

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uScene;
uniform sampler2D uDepth;

uniform vec2 uResolution;
uniform float uTime;
uniform float uDeltaTime;

uniform vec3 uCameraPosition;
uniform vec3 uCameraForward;
uniform float uFov;

uniform mat4 uView;
uniform mat4 uProjection;
uniform mat4 uInverseView;
uniform mat4 uInverseProjection;

float SceneDepth(vec2 uv) {
    return texture(uDepth, uv).r;
}

vec3 ViewPosition(vec2 uv) {
    // Reverse Z with a 0..1 depth range: the stored depth is NDC z as is.
    vec4 view = uInverseProjection * vec4(uv * 2.0 - 1.0, SceneDepth(uv), 1.0);
    return view.xyz / view.w;
}

float LinearDepth(vec2 uv) {
    return -ViewPosition(uv).z;
}

vec3 WorldPosition(vec2 uv) {
    return (uInverseView * vec4(ViewPosition(uv), 1.0)).xyz;
}
