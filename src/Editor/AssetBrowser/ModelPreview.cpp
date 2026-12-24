#include "Headers/Editor/AssetBrowser/ModelPreview.hpp"

#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>

#include "Headers/Runtime/Renderer/ModelLoader.hpp"

namespace {
    struct Vec3 {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };

    Vec3 operator+(const Vec3 a, const Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    Vec3 operator-(const Vec3 a, const Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
    Vec3 operator*(const Vec3 a, const float s) { return {a.x * s, a.y * s, a.z * s}; }
    float Dot(const Vec3 a, const Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
    Vec3 Cross(const Vec3 a, const Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

    Vec3 Normalized(const Vec3 v) {
        const float length = std::sqrt(Dot(v, v));
        return length > 1e-12f ? v * (1.0f / length) : Vec3{};
    }

    // RGBA8, top row first (ModelLoader flips UVs so v = 0 is the top row).
    struct Image {
        int width = 0;
        int height = 0;
        std::vector<unsigned char> pixels;
    };

    std::optional<Image> FromSurface(SDL_Surface* surface) {
        if (surface == nullptr) return std::nullopt;

        SDL_Surface* rgba = surface->format == SDL_PIXELFORMAT_RGBA32 ? surface : SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
        std::optional<Image> image;

        if (rgba != nullptr && rgba->w > 0 && rgba->h > 0) {
            image.emplace();
            image->width = rgba->w;
            image->height = rgba->h;
            image->pixels.resize(static_cast<size_t>(rgba->w) * rgba->h * 4);

            for (int y = 0; y < rgba->h; ++y)
                std::memcpy(image->pixels.data() + static_cast<size_t>(y) * rgba->w * 4,
                            static_cast<const unsigned char*>(rgba->pixels) + static_cast<size_t>(y) * rgba->pitch,
                            static_cast<size_t>(rgba->w) * 4);
        }

        if (rgba != nullptr && rgba != surface) SDL_DestroySurface(rgba);
        SDL_DestroySurface(surface);
        return image;
    }

    std::optional<Image> DecodeTexture(const ModelLoader::ModelTextureSource& source) {
        if (!source.rgbaPixels.empty() && source.width > 0 && source.height > 0 &&
            source.rgbaPixels.size() >= static_cast<size_t>(source.width) * source.height * 4)
            return Image{source.width, source.height, source.rgbaPixels};

        if (!source.encodedData.empty()) {
            SDL_IOStream* stream = SDL_IOFromConstMem(source.encodedData.data(), source.encodedData.size());
            return stream != nullptr ? FromSurface(IMG_Load_IO(stream, true)) : std::nullopt;
        }

        if (!source.filePath.empty()) return FromSurface(IMG_Load(ModelLoader::PathToUtf8(source.filePath).c_str()));

        return std::nullopt;
    }

    struct PreviewVertex {
        float x = 0.0f, y = 0.0f; // pixels
        float depth = 0.0f;       // along the view direction, nearer is smaller
        Vec3 normal;              // world space, may be zero
        float u = 0.0f, v = 0.0f;
    };

    constexpr int SUPERSAMPLE = 2;
    constexpr float MARGIN = 0.06f; // of the picture, on every side
}

namespace ModelPreview {
    bool Render(const std::string& modelReference, const int size, std::vector<unsigned char>& outRGBA, std::string& errorMessage) {
        outRGBA.clear();
        if (size <= 0) return false;

        const std::optional<ModelLoader::ModelData> model = ModelLoader::Load(modelReference, errorMessage);
        if (!model.has_value()) return false;

        // Three-quarter view: from the front (+Z) turned 35 degrees to the
        // right, 25 degrees above. Orthographic, so the model fills the tile
        // whatever its proportions.
        constexpr float YAW = 35.0f * 3.14159265f / 180.0f;
        constexpr float PITCH = 25.0f * 3.14159265f / 180.0f;

        const Vec3 toCamera = {std::sin(YAW) * std::cos(PITCH), std::sin(PITCH), std::cos(YAW) * std::cos(PITCH)};
        const Vec3 forward = toCamera * -1.0f;
        const Vec3 right = Normalized(Cross(forward, {0.0f, 1.0f, 0.0f}));
        const Vec3 up = Cross(right, forward);
        const Vec3 light = Normalized(right * -0.35f + up * 0.75f + toCamera * 0.55f);

        // Every triangle in world space, placed by its draw's transform.
        struct Triangle {
            PreviewVertex corners[3];
            Vec3 faceNormal;
            unsigned materialIndex = 0;
        };

        std::vector<Triangle> triangles;
        float minX = std::numeric_limits<float>::max(), minY = minX;
        float maxX = std::numeric_limits<float>::lowest(), maxY = maxX;

        for (const ModelLoader::ModelDraw& draw : model->draws) {
            if (draw.meshIndex >= model->meshes.size()) continue;

            const ModelLoader::ModelMesh& mesh = model->meshes[draw.meshIndex];
            const auto& m = draw.localTransform.m;

            std::vector<PreviewVertex> vertices(mesh.vertices.size());
            std::vector<Vec3> positions(mesh.vertices.size());

            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                const ModelLoader::ModelVertex& source = mesh.vertices[i];
                const float* p = source.position;
                const float* n = source.normal;

                const Vec3 world = {
                    m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3],
                    m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3],
                    m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3]
                };

                PreviewVertex& vertex = vertices[i];
                positions[i] = world;
                vertex.x = Dot(world, right);
                vertex.y = Dot(world, up);
                vertex.depth = Dot(world, forward);
                vertex.normal = Normalized({
                    m[0][0] * n[0] + m[0][1] * n[1] + m[0][2] * n[2],
                    m[1][0] * n[0] + m[1][1] * n[1] + m[1][2] * n[2],
                    m[2][0] * n[0] + m[2][1] * n[1] + m[2][2] * n[2]
                });
                vertex.u = source.uv[0];
                vertex.v = source.uv[1];
            }

            for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                const std::uint32_t a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
                if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) continue;

                Triangle& triangle = triangles.emplace_back();
                triangle.corners[0] = vertices[a];
                triangle.corners[1] = vertices[b];
                triangle.corners[2] = vertices[c];
                triangle.faceNormal = Normalized(Cross(positions[b] - positions[a], positions[c] - positions[a]));
                triangle.materialIndex = mesh.materialIndex;

                for (const PreviewVertex& corner : triangle.corners) {
                    minX = std::min(minX, corner.x);
                    maxX = std::max(maxX, corner.x);
                    minY = std::min(minY, corner.y);
                    maxY = std::max(maxY, corner.y);
                }
            }
        }

        if (triangles.empty()) {
            errorMessage = "the model has no triangles";
            return false;
        }

        // Fit the projected model into the picture, centred.
        const int resolution = size * SUPERSAMPLE;
        const float extent = std::max({maxX - minX, maxY - minY, 1e-6f});
        const float scale = static_cast<float>(resolution) * (1.0f - 2.0f * MARGIN) / extent;
        const float centreX = (minX + maxX) * 0.5f;
        const float centreY = (minY + maxY) * 0.5f;
        const float half = static_cast<float>(resolution) * 0.5f;

        for (Triangle& triangle : triangles)
            for (PreviewVertex& corner : triangle.corners) {
                corner.x = half + (corner.x - centreX) * scale;
                corner.y = half - (corner.y - centreY) * scale;
            }

        // Textures, decoded the first time a triangle needs one.
        std::vector<std::optional<Image>> textures(model->textures.size());
        std::vector<bool> decoded(model->textures.size(), false);

        const auto textureOf = [&](const int index) -> const Image* {
            if (index < 0 || index >= static_cast<int>(textures.size())) return nullptr;
            if (!decoded[index]) {
                textures[index] = DecodeTexture(model->textures[index]);
                decoded[index] = true;
            }
            return textures[index].has_value() ? &*textures[index] : nullptr;
        };

        const size_t pixelCount = static_cast<size_t>(resolution) * resolution;
        std::vector<float> depthBuffer(pixelCount, std::numeric_limits<float>::max());
        std::vector<float> colour(pixelCount * 4, 0.0f); // RGB + coverage

        for (const Triangle& triangle : triangles) {
            const PreviewVertex& a = triangle.corners[0];
            const PreviewVertex& b = triangle.corners[1];
            const PreviewVertex& c = triangle.corners[2];

            const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
            if (std::abs(area) < 1e-8f) continue;
            const float inverseArea = 1.0f / area;

            const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
            const int x1 = std::min(resolution - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
            const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
            const int y1 = std::min(resolution - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
            if (x0 > x1 || y0 > y1) continue;

            ModelLoader::ModelMaterial material;
            if (triangle.materialIndex < model->materials.size()) material = model->materials[triangle.materialIndex];
            const Image* texture = textureOf(material.textureIndex);

            // Smooth normals when the model has them, else the face's.
            const bool smooth = Dot(a.normal, a.normal) > 0.5f && Dot(b.normal, b.normal) > 0.5f && Dot(c.normal, c.normal) > 0.5f;

            for (int y = y0; y <= y1; ++y) {
                const float py = static_cast<float>(y) + 0.5f;

                for (int x = x0; x <= x1; ++x) {
                    const float px = static_cast<float>(x) + 0.5f;

                    // Barycentric weights; either winding is drawn (no culling).
                    const float wa = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) * inverseArea;
                    const float wb = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) * inverseArea;
                    const float wc = 1.0f - wa - wb;
                    if (wa < 0.0f || wb < 0.0f || wc < 0.0f) continue;

                    const size_t pixel = static_cast<size_t>(y) * resolution + x;
                    const float depth = wa * a.depth + wb * b.depth + wc * c.depth;
                    if (depth >= depthBuffer[pixel]) continue;

                    float r = material.baseColor.x, g = material.baseColor.y, bl = material.baseColor.z;

                    if (texture != nullptr) {
                        float u = wa * a.u + wb * b.u + wc * c.u;
                        float v = wa * a.v + wb * b.v + wc * c.v;
                        u -= std::floor(u);
                        v -= std::floor(v);

                        const int tx = std::clamp(static_cast<int>(u * static_cast<float>(texture->width)), 0, texture->width - 1);
                        const int ty = std::clamp(static_cast<int>(v * static_cast<float>(texture->height)), 0, texture->height - 1);
                        const unsigned char* texel = texture->pixels.data() + (static_cast<size_t>(ty) * texture->width + tx) * 4;

                        if (texel[3] < 128) continue; // cut-out, as alpha-tested
                        r *= static_cast<float>(texel[0]) / 255.0f;
                        g *= static_cast<float>(texel[1]) / 255.0f;
                        bl *= static_cast<float>(texel[2]) / 255.0f;
                    }

                    Vec3 normal = smooth ? Normalized(a.normal * wa + b.normal * wb + c.normal * wc) : triangle.faceNormal;
                    if (Dot(normal, toCamera) < 0.0f) normal = normal * -1.0f; // two-sided

                    const float lighting = 0.38f + 0.62f * std::max(0.0f, Dot(normal, light));

                    depthBuffer[pixel] = depth;
                    colour[pixel * 4 + 0] = r * lighting;
                    colour[pixel * 4 + 1] = g * lighting;
                    colour[pixel * 4 + 2] = bl * lighting;
                    colour[pixel * 4 + 3] = 1.0f;
                }
            }
        }

        // Average each SUPERSAMPLE x SUPERSAMPLE block; alpha is how much of it was covered.
        outRGBA.assign(static_cast<size_t>(size) * size * 4, 0);

        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                float sum[4] = {};

                for (int sy = 0; sy < SUPERSAMPLE; ++sy)
                    for (int sx = 0; sx < SUPERSAMPLE; ++sx) {
                        const size_t pixel = static_cast<size_t>(y * SUPERSAMPLE + sy) * resolution + (x * SUPERSAMPLE + sx);
                        for (int i = 0; i < 4; ++i) sum[i] += colour[pixel * 4 + i];
                    }

                if (sum[3] <= 0.0f) continue;

                unsigned char* out = outRGBA.data() + (static_cast<size_t>(y) * size + x) * 4;
                for (int i = 0; i < 3; ++i)
                    out[i] = static_cast<unsigned char>(std::clamp(sum[i] / sum[3], 0.0f, 1.0f) * 255.0f + 0.5f);
                out[3] = static_cast<unsigned char>(sum[3] / static_cast<float>(SUPERSAMPLE * SUPERSAMPLE) * 255.0f + 0.5f);
            }

        return true;
    }
}
