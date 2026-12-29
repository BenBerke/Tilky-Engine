#version 430 core
// The automap's seen pass (OpenGLUpdate.cpp / VulkanScene.cpp,
// DrawWallSeenPass): the view's walls drawn again with Rendering.vs.glsl
// over the finished picture, no colour written. The depth test runs before
// this shader, so only pixels of a wall piece that ended up on screen get
// here, and they flag their level wall (one flag per wall) as seen.

layout(early_fragment_tests) in;

flat in int vWallIndex;

// Unused: Rendering.vs.glsl's other outputs, declared so the stages match
// (Vulkan validation flags an output nothing reads).
in vec2 vSpriteUV;
flat in int vSpriteTextureIndex;
in vec2 vWallUV;
in vec2 vFlatUV;
flat in int vTextureIndex;
flat in int vFlatTextureIndex;
flat in vec4 vColor;
in vec4 vHookColor;
flat in int vSurfaceMetaData;
flat in int vShaderMask;
in vec3 vWorldPos;
in vec2 vSurfaceCoord;
flat in vec2 vSurfaceSize;
in vec3 vModelNormal;
in vec2 vModelUV;
flat in vec2 vSpriteFace;
flat in vec4 vLightNormal;
in vec3 vLightTint;

layout(std430, binding = 13) buffer WallSeenBuffer {
    uint wallSeen[];
};

out vec4 FragColor;

void main() {
    // Read first: the buffer is in the CPU's memory, where a write per pixel is slow.
    if (wallSeen[vWallIndex] == 0u) wallSeen[vWallIndex] = 1u;
    FragColor = vec4(0.0);
}
