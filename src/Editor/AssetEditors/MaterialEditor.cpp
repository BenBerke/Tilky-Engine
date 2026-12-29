#include "Headers/Editor/AssetEditors/MaterialEditor.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <system_error>

#include <SDL3_image/SDL_image.h>

#include "imgui.h"

#include "EditorInternal.hpp"
#include "Headers/Editor/AssetBrowser/AssetBrowser.hpp"
#include "Headers/Editor/AssetBrowser/EditorTextureCache.hpp"
#include "Headers/Editor/Widgets/ImGuiDrawFunctions.hpp"
#include "Headers/Engine/Local/Local.hpp"
#include "Headers/Project/ProjectManager.hpp"
#include "External/tracy/profiler/src/profiler/IconsFontAwesome6.h"

namespace fs = std::filesystem;

namespace {
    using Localisation::Get;

    const ImVec4 MATERIAL_ERROR_COLOR = {0.95f, 0.35f, 0.30f, 1.0f};
    const ImVec4 MATERIAL_UNSAVED_COLOR = {0.95f, 0.80f, 0.35f, 1.0f};

    constexpr float PREVIEW_MIN = 96.0f;
    constexpr float PREVIEW_MAX = 256.0f;
    constexpr float CHECKER = 8.0f;
    constexpr int PREVIEW_CELLS = 128; // the lit preview's pixels each way
    constexpr float PREVIEW_LIGHT_HEIGHT = 0.35f; // of the preview's width, above it
    constexpr float PREVIEW_AMBIENT = 0.2f;
    constexpr float PREVIEW_EYE_HEIGHT = 0.5f; // a height map is seen from here, in the same units
    constexpr int PREVIEW_HEIGHT_STEPS = 24;

    void MaterialRow(const char* labelKey, const char* tooltipKey) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(Get(labelKey).c_str());
        ImGuiDrawFunctions::Tooltip(Get(tooltipKey).c_str());
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    // `id`: the window has several, and their Clear buttons are alike.
    bool PictureField(const char* id, std::string& texture) {
        ImGui::PushID(id);
        const bool changed = MapEditorInternal::DrawTextureThumbnailField(texture, 64.0f, nullptr, {});
        ImGui::PopID();
        return changed;
    }
}

void MaterialEditor::Open(const fs::path& absolutePath) {
    const fs::path path = absolutePath.lexically_normal();

    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != path) continue;
        document->focusRequested = true;
        return;
    }

    auto document = std::make_unique<Document>();
    document->id = nextDocumentId++;
    document->path = path;
    MaterialIO::Load(path, document->asset, &document->loadError);
    documents.push_back(std::move(document));
}

void MaterialEditor::Draw() {
    for (const std::unique_ptr<Document>& document : documents) DrawDocumentWindow(*document);

    std::erase_if(documents, [](const std::unique_ptr<Document>& document) {
        if (document->open) return false;
        // Not saved: everything goes back to the file.
        if (document->dirty) MaterialLibrary::Invalidate(ReferenceOf(*document));
        return true;
    });
}

void MaterialEditor::OnFileMoved(const fs::path& oldAbsolutePath, const fs::path& newAbsolutePath) {
    const fs::path oldPath = oldAbsolutePath.lexically_normal();
    for (const std::unique_ptr<Document>& document : documents) {
        if (document->path != oldPath) continue;
        document->path = newAbsolutePath.lexically_normal();
        if (document->dirty) MaterialLibrary::Set(ReferenceOf(*document), document->asset);
    }
}

void MaterialEditor::RenameTextureReference(const std::string& oldReference, const std::string& newReference) {
    for (const std::unique_ptr<Document>& document : documents) {
        if (!document->asset.RenamePicture(oldReference, newReference)) continue;
        if (document->dirty) MaterialLibrary::Set(ReferenceOf(*document), document->asset);
    }
}

std::string MaterialEditor::ReferenceOf(const Document& document) {
    return AssetBrowser::ToAssetReference(document.path, AssetKind::Texture);
}

void MaterialEditor::DrawDocumentWindow(Document& document) {
    ImGui::SetNextWindowSize(ImVec2(380.0f, 815.0f), ImGuiCond_FirstUseEver);

    if (document.focusRequested) {
        ImGui::SetNextWindowFocus();
        document.focusRequested = false;
    }

    const std::string title = Get("material_editor.title") + ": " + document.path.filename().string() + (document.dirty ? "*" : "") +
                              "###MaterialEditor" + std::to_string(document.id);
    bool windowOpen = true;

    if (ImGui::Begin(title.c_str(), &windowOpen)) {
        if (!document.loadError.empty()) {
            ImGui::TextColored(MATERIAL_ERROR_COLOR, "%s", Get("material_editor.load_failed").c_str());
            ImGui::TextWrapped("%s", document.loadError.c_str());
            if (ImGui::Button(Get("common.close").c_str())) document.open = false;
        }
        else {
            // The save button stands out while there's something to save.
            const bool dirty = document.dirty;
            ImFont* iconFont = MapEditorInternal::editorIconFont;
            if (dirty) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            if (iconFont != nullptr) ImGui::PushFont(iconFont, 0.0f);
            const bool savePressed = ImGui::Button(iconFont != nullptr ? ICON_FA_FLOPPY_DISK "##Save" : "S##Save",
                                                   ImVec2(ImGui::GetFrameHeight() * 1.4f, ImGui::GetFrameHeight()));
            if (iconFont != nullptr) ImGui::PopFont();
            if (dirty) ImGui::PopStyleColor();
            ImGuiDrawFunctions::Tooltip((Get("common.save") + " (Ctrl+S)").c_str());

            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ImGui::TextDisabled("%s", ReferenceOf(document).c_str());

            if (dirty) {
                const std::string unsaved = Get("flipbook_editor.unsaved");
                ImGui::SameLine();
                const float gap = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(unsaved.c_str()).x;
                if (gap > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + gap);
                ImGui::TextColored(MATERIAL_UNSAVED_COLOR, "%s", unsaved.c_str());
            }

            if (!document.saveError.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, MATERIAL_ERROR_COLOR);
                ImGui::TextWrapped("%s", document.saveError.c_str());
                ImGui::PopStyleColor();
            }

            ImGui::Separator();
            ImGui::Spacing();

            DrawPreview(document);
            ImGui::Spacing();
            DrawFields(document);

            ImGui::Spacing();
            ImGui::BeginDisabled(document.asset.texture.empty());
            if (ImGui::Button(Get("material_replace.button").c_str())) useEverywhere = ReferenceOf(document);
            ImGui::EndDisabled();
            ImGuiDrawFunctions::Tooltip(Get("material_replace.tooltip.button").c_str());

            if (savePressed || (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl &&
                                ImGui::IsKeyPressed(ImGuiKey_S, false)))
                Save(document);
        }
    }
    ImGui::End();

    if (!windowOpen) {
        if (document.dirty && document.loadError.empty()) document.closePromptRequested = true;
        else document.open = false;
    }

    DrawClosePrompt(document);
}

bool MaterialEditor::PreviewPicture::Update(const std::string& newName) {
    fs::file_time_type newTime = fs::file_time_type::min();
    const fs::path path = ProjectManager::GetAssetsPath() / fs::path(newName).lexically_normal();
    if (!newName.empty()) {
        std::error_code error;
        newTime = fs::last_write_time(path, error);
        if (error) newTime = fs::file_time_type::min();
    }
    if (newName == name && newTime == writeTime) return false;

    *this = {};
    name = newName;
    writeTime = newTime;
    if (newName.empty()) return true;

    SDL_Surface* loaded = IMG_Load(path.string().c_str());
    SDL_Surface* surface = loaded != nullptr ? SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_RGBA32) : nullptr;
    SDL_DestroySurface(loaded); // safe on nullptr
    if (surface == nullptr) return true;

    width = surface->w;
    height = surface->h;
    pixels.resize(static_cast<size_t>(PREVIEW_CELLS) * PREVIEW_CELLS * 4);

    // Each cell the mean of the pixels it covers.
    for (int y = 0; y < PREVIEW_CELLS; ++y) {
        const int y0 = y * height / PREVIEW_CELLS;
        const int y1 = std::max((y + 1) * height / PREVIEW_CELLS, y0 + 1);
        for (int x = 0; x < PREVIEW_CELLS; ++x) {
            const int x0 = x * width / PREVIEW_CELLS;
            const int x1 = std::max((x + 1) * width / PREVIEW_CELLS, x0 + 1);

            std::array<std::uint64_t, 4> sum{};
            for (int row = y0; row < y1; ++row) {
                const auto* from = static_cast<const unsigned char*>(surface->pixels) + static_cast<size_t>(row) * surface->pitch;
                for (int column = x0; column < x1; ++column)
                    for (int channel = 0; channel < 4; ++channel) sum[channel] += from[column * 4 + channel];
            }
            const auto count = static_cast<std::uint64_t>(y1 - y0) * (x1 - x0);
            for (int channel = 0; channel < 4; ++channel)
                pixels[(static_cast<size_t>(y) * PREVIEW_CELLS + x) * 4 + channel] = static_cast<unsigned char>(sum[channel] / count);
        }
    }
    SDL_DestroySurface(surface);
    return true;
}

// The picture as a Light over it would show it, shaded as Rendering.fs.glsl's
// ShiftByHeight, ReadLook, AddLights and ApplyGlow do for a wall looked at straight on.
void MaterialEditor::DrawLitPicture(Document& document, const float x, const float y, const float width, const float height) {
    const MaterialAsset& asset = document.asset;
    bool changed = document.normalMap.Update(asset.normalMap);
    changed |= document.specularMap.Update(asset.specularMap);
    changed |= document.glowMap.Update(asset.glowMap);
    changed |= document.heightMap.Update(asset.heightMap);

    if (changed || document.lit.empty() || !(document.litAsset == asset) || document.litX != document.lightX || document.litY != document.lightY) {
        document.litAsset = asset;
        document.litX = document.lightX;
        document.litY = document.lightY;
        document.lit.resize(static_cast<size_t>(PREVIEW_CELLS) * PREVIEW_CELLS);

        const bool bumped = !document.normalMap.pixels.empty() && asset.normalStrength > 0.0f;
        const float exponent = asset.SpecularExponent();
        const bool shines = asset.specularStrength > 0.0f && (asset.specularMap.empty() || !document.specularMap.pixels.empty());
        const float color[3] = {asset.color.x, asset.color.y, asset.color.z};
        const bool glows = asset.glowStrength > 0.0f && (asset.glowMap.empty() || !document.glowMap.pixels.empty());

        // A height map alone needs no light.
        const bool lightOver = !asset.normalMap.empty() || asset.specularStrength > 0.0f || asset.glowStrength > 0.0f;

        // How far into the picture its deepest goes, as a part of the picture's size.
        const bool deep = !document.heightMap.pixels.empty() && asset.heightDepth > 0.0f;
        const float texels = asset.heightDepth * ProjectManager::GetTexelsPerUnit();
        const float depthX = texels / static_cast<float>(std::max(document.picture.width, 1));
        const float depthY = texels / static_cast<float>(std::max(document.picture.height, 1));

        for (int row = 0; row < PREVIEW_CELLS; ++row)
            for (int column = 0; column < PREVIEW_CELLS; ++column) {
                size_t cell = static_cast<size_t>(row) * PREVIEW_CELLS + column;

                // As ShiftByHeight, seen from where the mouse is.
                if (deep) {
                    const float across = (static_cast<float>(column) + 0.5f) / PREVIEW_CELLS;
                    const float down = (static_cast<float>(row) + 0.5f) / PREVIEW_CELLS;
                    const float travelX = (across - document.lightX) / PREVIEW_EYE_HEIGHT * depthX;
                    const float travelY = (down - document.lightY) / PREVIEW_EYE_HEIGHT * depthY;
                    const auto wrapped = [](const float place) {
                        return std::clamp(static_cast<int>((place - std::floor(place)) * PREVIEW_CELLS), 0, PREVIEW_CELLS - 1);
                    };
                    for (int step = 0; step <= PREVIEW_HEIGHT_STEPS; ++step) {
                        const float t = static_cast<float>(step) / PREVIEW_HEIGHT_STEPS;
                        cell = static_cast<size_t>(wrapped(down + travelY * t)) * PREVIEW_CELLS + wrapped(across + travelX * t);
                        if (1.0f - static_cast<float>(document.heightMap.pixels[cell * 4]) / 255.0f <= t) break;
                    }
                }

                float nx = 0.0f, ny = 0.0f, nz = 1.0f; // right, up, out
                if (bumped) {
                    const unsigned char* normal = &document.normalMap.pixels[cell * 4];
                    nx = std::max((static_cast<float>(normal[0]) - 128.0f) / 127.0f, -1.0f);
                    ny = std::max((static_cast<float>(normal[1]) - 128.0f) / 127.0f, -1.0f);
                    nz = std::sqrt(std::max(1.0f - nx * nx - ny * ny, 0.0025f));
                    nx *= asset.normalStrength;
                    ny *= asset.normalFlipY ? -asset.normalStrength : asset.normalStrength;
                    const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
                    nx /= length;
                    ny /= length;
                    nz /= length;
                }

                float lx = document.lightX - (static_cast<float>(column) + 0.5f) / PREVIEW_CELLS;
                float ly = (static_cast<float>(row) + 0.5f) / PREVIEW_CELLS - document.lightY;
                float lz = PREVIEW_LIGHT_HEIGHT;
                const float distance = std::sqrt(lx * lx + ly * ly + lz * lz);
                lx /= distance;
                ly /= distance;
                lz /= distance;

                const float direct = std::max(nx * lx + ny * ly + nz * lz, 0.0f);
                float highlight = 0.0f;
                if (shines && direct > 0.0f) {
                    const float halfZ = lz + 1.0f; // the camera is straight ahead
                    const float halfLength = std::sqrt(lx * lx + ly * ly + halfZ * halfZ);
                    const float aligned = std::max((nx * lx + ny * ly + nz * halfZ) / halfLength, 0.0f);
                    highlight = std::pow(aligned, exponent) * asset.specularStrength * std::min(direct * 8.0f, 1.0f);
                }

                const unsigned char* pixel = &document.picture.pixels[cell * 4];
                const unsigned char* shinePixel = shines && !asset.specularMap.empty() ? &document.specularMap.pixels[cell * 4] : nullptr;
                const unsigned char* glowPixel = glows && !asset.glowMap.empty() ? &document.glowMap.pixels[cell * 4] : nullptr;
                int out[3];
                for (int channel = 0; channel < 3; ++channel) {
                    const float surface = static_cast<float>(pixel[channel]) / 255.0f * color[channel];
                    const float shine = shinePixel != nullptr ? static_cast<float>(shinePixel[channel]) * static_cast<float>(shinePixel[3]) / (255.0f * 255.0f) : 1.0f;
                    float lit = lightOver ? surface * (PREVIEW_AMBIENT + direct) + highlight * shine : surface;
                    if (glows) {
                        const float glow = glowPixel != nullptr ? static_cast<float>(glowPixel[channel]) * static_cast<float>(glowPixel[3]) / (255.0f * 255.0f) : surface;
                        lit = std::max(lit, glow * asset.glowStrength);
                    }
                    out[channel] = static_cast<int>(std::clamp(lit, 0.0f, 1.0f) * 255.0f + 0.5f);
                }
                document.lit[static_cast<size_t>(row) * PREVIEW_CELLS + column] = IM_COL32(out[0], out[1], out[2], pixel[3]);
            }
    }

    // Edges on whole pixels, or the seams between cells would show.
    std::array<float, PREVIEW_CELLS + 1> xs{}, ys{};
    for (int i = 0; i <= PREVIEW_CELLS; ++i) {
        xs[i] = std::floor(x + width * static_cast<float>(i) / PREVIEW_CELLS);
        ys[i] = std::floor(y + height * static_cast<float>(i) / PREVIEW_CELLS);
    }

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    for (int row = 0; row < PREVIEW_CELLS; ++row) {
        if (ys[row] == ys[row + 1]) continue;
        drawList->PrimReserve(PREVIEW_CELLS * 6, PREVIEW_CELLS * 4);
        for (int column = 0; column < PREVIEW_CELLS; ++column)
            drawList->PrimRect(ImVec2(xs[column], ys[row]), ImVec2(xs[column + 1], ys[row + 1]),
                               document.lit[static_cast<size_t>(row) * PREVIEW_CELLS + column]);
    }
}

void MaterialEditor::DrawPreview(Document& document) {
    const float size = std::clamp(ImGui::GetContentRegionAvail().x, PREVIEW_MIN, PREVIEW_MAX);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x - size) * 0.5f));

    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + size, min.y + size);
    ImGui::Dummy(ImVec2(size, size));

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(min, max, true);
    drawList->AddRectFilled(min, max, IM_COL32(48, 48, 54, 255));
    int row = 0;
    for (float y = min.y; y < max.y; y += CHECKER, ++row)
        for (float x = min.x + static_cast<float>(row % 2) * CHECKER; x < max.x; x += CHECKER * 2.0f)
            drawList->AddRectFilled(ImVec2(x, y), ImVec2(x + CHECKER, y + CHECKER), IM_COL32(62, 62, 70, 255));
    drawList->PopClipRect();

    // Bumps and highlights only show under a light, a glow in the dark, and
    // depth from the side, so then the mouse moves the light and the eye.
    const bool lightOver = !document.asset.normalMap.empty() || document.asset.specularStrength > 0.0f || document.asset.glowStrength > 0.0f;
    const bool lit = lightOver || !document.asset.heightMap.empty();
    if (lit && document.picture.Update(document.asset.texture)) document.lit.clear();

    const EditorTextureCache::Texture* picture =
        document.asset.texture.empty() ? nullptr : MapEditorInternal::GetEditorTexture(document.asset.texture);

    if (lit && !document.picture.pixels.empty()) {
        const float scale = size / static_cast<float>(std::max(document.picture.width, document.picture.height));
        const ImVec2 fitted(static_cast<float>(document.picture.width) * scale, static_cast<float>(document.picture.height) * scale);
        const ImVec2 at(min.x + (size - fitted.x) * 0.5f, min.y + (size - fitted.y) * 0.5f);
        if (ImGui::IsItemHovered()) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            document.lightX = (mouse.x - at.x) / fitted.x;
            document.lightY = (mouse.y - at.y) / fitted.y;
        }
        DrawLitPicture(document, at.x, at.y, fitted.x, fitted.y);
    }
    else if (picture != nullptr && picture->width > 0 && picture->height > 0) {
        const float scale = size / static_cast<float>(std::max(picture->width, picture->height));
        const ImVec2 fitted(static_cast<float>(picture->width) * scale, static_cast<float>(picture->height) * scale);
        const ImVec2 at(min.x + (size - fitted.x) * 0.5f, min.y + (size - fitted.y) * 0.5f);
        const Vector3& color = document.asset.color;
        drawList->AddImage(picture->imguiID, at, ImVec2(at.x + fitted.x, at.y + fitted.y), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f),
                           ImGui::GetColorU32(ImVec4(color.x, color.y, color.z, 1.0f)));
    }
    else {
        const std::string text = Get(document.asset.texture.empty() ? "material_editor.no_texture" : "material_editor.texture_missing");
        const ImVec2 textSize = ImGui::CalcTextSize(text.c_str(), nullptr, false, size - 16.0f);
        drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(min.x + (size - textSize.x) * 0.5f, min.y + (size - textSize.y) * 0.5f),
                          ImGui::GetColorU32(ImGuiCol_TextDisabled), text.c_str(), nullptr, size - 16.0f);
    }
    drawList->AddRect(min, max, ImGui::GetColorU32(ImGuiCol_Border));

    if (lit) {
        const std::string& hint = Get(document.asset.heightMap.empty() ? "material_editor.preview_light" : lightOver ? "material_editor.preview_both" : "material_editor.preview_side");
        const float gap = (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(hint.c_str()).x) * 0.5f;
        if (gap > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + gap);
        ImGui::TextDisabled("%s", hint.c_str());
    }
}

void MaterialEditor::DrawFields(Document& document) {
    if (!ImGui::BeginTable("MaterialFields", 2, ImGuiTableFlags_SizingFixedFit)) return;
    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);

    bool changed = false;

    MaterialRow("material_editor.texture", "material_editor.tooltip.texture");
    if (std::string texture = document.asset.texture; PictureField("Texture", texture)) {
        // Another material dropped here gives its picture.
        document.asset.texture = MaterialLibrary::PictureOf(texture);
        changed = true;
    }

    MaterialRow("material_editor.color", "material_editor.tooltip.color");
    float color[3] = {document.asset.color.x, document.asset.color.y, document.asset.color.z};
    if (ImGui::ColorEdit3("##Color", color)) {
        document.asset.color = {std::clamp(color[0], 0.0f, 1.0f), std::clamp(color[1], 0.0f, 1.0f), std::clamp(color[2], 0.0f, 1.0f)};
        changed = true;
    }

    MaterialAsset& asset = document.asset;

    MaterialRow("material_editor.normal_map", "material_editor.tooltip.normal_map");
    if (std::string texture = asset.normalMap; PictureField("NormalMap", texture)) {
        // Another material dropped here gives its own.
        if (MaterialIO::IsMaterial(texture)) {
            const std::optional<MaterialAsset> other = MaterialLibrary::Get(texture);
            texture = other ? other->normalMap : std::string{};
        }
        asset.normalMap = texture;
        changed = true;
    }

    ImGui::BeginDisabled(asset.normalMap.empty());
    MaterialRow("material_editor.normal_strength", "material_editor.tooltip.normal_strength");
    changed |= ImGui::SliderFloat("##NormalStrength", &asset.normalStrength, 0.0f, MaterialAsset::MAX_NORMAL_STRENGTH, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    MaterialRow("material_editor.normal_flip", "material_editor.tooltip.normal_flip");
    changed |= ImGui::Checkbox("##NormalFlip", &asset.normalFlipY);
    ImGui::EndDisabled();

    MaterialRow("material_editor.specular_map", "material_editor.tooltip.specular_map");
    if (std::string texture = asset.specularMap; PictureField("SpecularMap", texture)) {
        if (MaterialIO::IsMaterial(texture)) {
            const std::optional<MaterialAsset> other = MaterialLibrary::Get(texture);
            texture = other ? other->specularMap : std::string{};
        }
        // The first one shows at once.
        if (asset.specularMap.empty() && !texture.empty() && asset.specularStrength <= 0.0f) asset.specularStrength = 1.0f;
        asset.specularMap = texture;
        changed = true;
    }

    MaterialRow("material_editor.specular_strength", "material_editor.tooltip.specular_strength");
    changed |= ImGui::SliderFloat("##SpecularStrength", &asset.specularStrength, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);

    ImGui::BeginDisabled(asset.specularStrength <= 0.0f);
    MaterialRow("material_editor.shininess", "material_editor.tooltip.shininess");
    changed |= ImGui::SliderFloat("##Shininess", &asset.shininess, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();

    MaterialRow("material_editor.glow_map", "material_editor.tooltip.glow_map");
    if (std::string texture = asset.glowMap; PictureField("GlowMap", texture)) {
        if (MaterialIO::IsMaterial(texture)) {
            const std::optional<MaterialAsset> other = MaterialLibrary::Get(texture);
            texture = other ? other->glowMap : std::string{};
        }
        // The first one shows at once.
        if (asset.glowMap.empty() && !texture.empty() && asset.glowStrength <= 0.0f) asset.glowStrength = 1.0f;
        // Taken away, all of the texture would glow instead.
        if (texture.empty()) asset.glowStrength = 0.0f;
        asset.glowMap = texture;
        changed = true;
    }

    MaterialRow("material_editor.glow_strength", "material_editor.tooltip.glow_strength");
    changed |= ImGui::SliderFloat("##GlowStrength", &asset.glowStrength, 0.0f, MaterialAsset::MAX_GLOW_STRENGTH, "%.2f", ImGuiSliderFlags_AlwaysClamp);

    MaterialRow("material_editor.height_map", "material_editor.tooltip.height_map");
    if (std::string texture = asset.heightMap; PictureField("HeightMap", texture)) {
        if (MaterialIO::IsMaterial(texture)) {
            const std::optional<MaterialAsset> other = MaterialLibrary::Get(texture);
            texture = other ? other->heightMap : std::string{};
        }
        asset.heightMap = texture;
        changed = true;
    }

    ImGui::BeginDisabled(asset.heightMap.empty());
    MaterialRow("material_editor.height_depth", "material_editor.tooltip.height_depth");
    changed |= ImGui::SliderFloat("##HeightDepth", &asset.heightDepth, 0.0f, MaterialAsset::MAX_HEIGHT_DEPTH, "%.1f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();

    ImGui::EndTable();

    if (!changed) return;
    document.dirty = true;
    MaterialLibrary::Set(ReferenceOf(document), document.asset);
}

void MaterialEditor::DrawClosePrompt(Document& document) {
    const std::string popupId = Get("material_editor.close_title") + "##MaterialClose" + std::to_string(document.id);

    if (document.closePromptRequested) {
        ImGui::OpenPopup(popupId.c_str());
        document.closePromptRequested = false;
    }
    if (!ImGui::BeginPopupModal(popupId.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

    ImGui::TextUnformatted(Get("material_editor.close_prompt").c_str());
    ImGui::TextDisabled("%s", ReferenceOf(document).c_str());
    ImGui::Spacing();

    if (ImGui::Button(Get("common.save").c_str())) {
        // A failed save keeps the window open so the error can be read.
        if (Save(document)) document.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Get("flipbook_editor.discard").c_str())) {
        document.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(Get("common.cancel").c_str())) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

bool MaterialEditor::Save(Document& document) {
    if (std::string error; !MaterialIO::Save(document.path, document.asset, &error)) {
        document.saveError = error;
        return false;
    }

    document.saveError.clear();
    document.dirty = false;
    MaterialLibrary::Invalidate(ReferenceOf(document));
    return true;
}
