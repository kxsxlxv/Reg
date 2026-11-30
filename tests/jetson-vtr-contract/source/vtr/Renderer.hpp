#pragma once
#include "vtr/VtrBoxGeometry.hpp"
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace vision::vtr {
using reg::vtr::boxgeom::Point;
using reg::vtr::Catalog;
using reg::vtr::Output;
using reg::vtr::Color;
inline constexpr int tileSide=32;
inline constexpr std::size_t maxPrimitives=256,maxPoints=4096,maxRasterPixels=4*1024*1024;
// Payload in source-image pixels. The catalogue defines the geometry type.
// Raster is row-major U8 coverage (mask) or scalar [0,255] (heatmap).
// For bbox and raster, a,b are opposite corners; for ellipse/circle a
// is center and rx,ry are radii; for text/point a is the anchor.
struct Primitive {
    std::uint16_t outputId{};
    Point a{},b{};
    float rx{},ry{};
    std::vector<Point> points;
    std::string text; // already-resolved UTF-8; never a fabricated label
    unsigned rasterWidth{},rasterHeight{};
    std::vector<std::uint8_t> raster;
    bool drawGeometry{true},drawLabel{true};
};
// Cairo ARGB32 is native endian, premultiplied 0xAARRGGBB.
struct Tile {
    int x{},y{};
    std::uint32_t pixels[tileSide*tileSide]{};
};
struct Frame {
    int width{},height{};
    std::vector<Tile> tiles;
    unsigned rendered{},rejected{};
};
struct CairoProfile {
    double allocateMs{}, validateMs{}, paintMs{}, flushMs{}, tilesMs{};
    bool vectorizedScan{};
};
Frame render(const Catalog&,std::span<const Primitive>,int width,int height,CairoProfile* = nullptr);
void writePng(const Frame&,const std::filesystem::path&);
void blendCpu(const Frame&,std::span<std::uint8_t> rgba,std::size_t pitch);
} // namespace vision::vtr
