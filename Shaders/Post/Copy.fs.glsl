#version 430 core

// Copies a picture onto the current target: Vulkan's post shaders use it to
// put their result back under what's drawn after them, and onto the real
// target at the end of the frame (OpenGL blits instead).

in vec2 vUV;
out vec4 FragColor;

uniform sampler2D uScene;

void main() {
#ifdef TILKY_VULKAN
    // A rendered picture is stored top row first on Vulkan.
    FragColor = texture(uScene, vec2(vUV.x, 1.0 - vUV.y));
#else
    FragColor = texture(uScene, vUV);
#endif
}
