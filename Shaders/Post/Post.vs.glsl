#version 430 core

// Full-screen triangle for the user's post shaders (PostShaders.hpp).
// vUV is the pixel's place on screen, 0..1, (0, 0) at the bottom left.
out vec2 vUV;

void main() {
    const vec2 positions[3] = vec2[3](
    vec2(-1.0, -1.0),
    vec2( 3.0, -1.0),
    vec2(-1.0,  3.0)
    );

    gl_Position = vec4(positions[gl_VertexID], 0.0, 1.0);
    vUV = positions[gl_VertexID] * 0.5 + 0.5;
}
