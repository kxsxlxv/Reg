#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace reg::vtr {

// Public, renderer-independent description shared by VTR senders and REG.
// The file is a catalogue of output channels, NOT an algorithm configuration.
struct Color {
    float r{1.0F}, g{1.0F}, b{1.0F};
};
struct Stroke {
    Color color{};
    float width{2.0F};
    std::string pattern{"solid"}; // none, solid, dashed, dash_dot
};
struct Box {
    Stroke stroke{};
    std::string corners{"none"};
    std::string diagonals{"none"};
    float cornerPx{16.0F};
    float cornerWidth{2.0F};
    float diagonalWidth{2.0F};
    int cornerLayers{1};
    int frameLayers{1};
    float layerGapPx{4.0F};
    std::string edgeMarkers{"none"}; // none, center, outside
    float markerWidth{3.0F};
    float markerPx{12.0F};
    float roundingPx{0.0F};
    float outlineWidth{0.0F}; // extra border on each side
    Color outlineColor{12.0F/255.0F,16.0F/255.0F,20.0F/255.0F};
    float outlineAlpha{1.0F};
    // Zero selects the legacy pattern-specific default.
    float dashPx{0},gapPx{0},dotPx{0};
    bool adaptive{false};
    float edgeAlpha{1},cornerAlpha{1},markerAlpha{1};
    std::optional<Color> cornerColor,markerColor;
    Color fill{};
    float fillAlpha{0.0F};
};
struct Label {
    bool show{false};
    std::string text;
    std::string place{"top_left_outside"};
    Color color{};
    Color background{0.0F, 0.0F, 0.0F};
    float backgroundAlpha{0.70F};
    float fontPx{14.0F};
    float paddingPx{4.0F};
    float gapPx{3.0F};
    float roundingPx{3.0F};
    float maxWidthPx{0}; // 0 = unconstrained, except viewport
    bool autoColor{false};
    bool boxBackground{false};
};
struct Osd {
    Stroke stroke{};
    float alpha{1.0F};
    float outlineWidth{0},outlineAlpha{1};
    Color outlineColor{12.0F/255,16.0F/255,20.0F/255};
    float dashPx{0},gapPx{0},dotPx{0};
    std::optional<Color> fill;
    float fillAlpha{0.22F};
    float pointRadiusPx{7},arrowHeadPx{14};
};
struct Output {
    std::uint16_t id{};
    std::string key;
    std::string semantic;
    std::string geometry;
    std::string benchmark{"none"};
    bool visible{true};
    int zOrder{0};
    Box box{};
    Label label{};
    Osd osd{};
};
struct Catalog {
    std::uint64_t hash{}; // FNV-1a 64 of exact TOML bytes; NOT a security checksum
    std::vector<Output> outputs;
};

// Shared compositor policy. Raster outputs use the existing osd.color
// and osd.alpha fields, not box fill or vector stroke width.
inline bool isRasterGeometry(std::string_view geometry) noexcept {
    return geometry == "mask" || geometry == "heatmap";
}
// Borrowed pointers remain valid only while the input vector is unchanged.
// Low z_order is drawn first; equal z_order uses ascending output ID,
// independently of input order. Hidden outputs are excluded.
inline std::vector<const Output*> visibleOutputsInDrawOrder(const std::vector<Output>& outputs) {
    std::vector<const Output*> ordered;
    ordered.reserve(outputs.size());
    for (const auto& output : outputs)
        if (output.visible) ordered.push_back(&output);
    std::stable_sort(ordered.begin(), ordered.end(), [](const Output* a, const Output* b) {
        if (a->zOrder != b->zOrder) return a->zOrder < b->zOrder;
        return a->id < b->id;
    });
    return ordered;
}

// Throws on invalid TOML, unknown geometry, duplicate IDs or unsupported format.
// Consumers should keep the last valid snapshot on a failed manual reload.
Catalog readCatalog(const std::filesystem::path& path);
Catalog parseCatalog(const std::string& bytes,const std::filesystem::path& path="embedded");
std::string readCatalogBytes(const std::filesystem::path& path);
Catalog factoryCatalog();
// Never overwrites an existing user file, including invalid files.
bool seedFactoryCatalog(const std::filesystem::path& path);
// Preserve unknown TOML values and output identity; refuse stale edits.
// Writes validated temporary file, keeps original as .bak, then replaces.
Catalog saveOutputStyle(const std::filesystem::path& path,std::uint64_t expectedHash,
                        const Output& style);
std::string hashHex(std::uint64_t hash);
inline Color contrastingText(Color background) {
    const auto linear = [](float x) {
        return x <= 0.04045F ? x / 12.92F : std::pow((x+0.055F)/1.055F,2.4F);
    };
    const float lum = 0.2126F*linear(background.r) +
        0.7152F*linear(background.g) + 0.0722F*linear(background.b);
    // Compare WCAG contrast ratios against black and white.
    return (lum+0.05F)/0.05F >= 1.05F/(lum+0.05F)
        ? Color{0,0,0} : Color{1,1,1};
}
} // namespace reg::vtr
