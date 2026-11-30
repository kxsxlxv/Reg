#pragma once
#include "media/FrameIdentity.hpp"
#include "vtr/VtrCatalog.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace reg::vtr {
// In-memory scene contract, not a wire format. Coordinates are source pixels,
// with the origin at the top-left and half-open raster cell boundaries.
// Styles live exclusively in the catalogue. A scene owns its resource bytes.
struct ScenePoint { float x{}, y{}; };
struct SceneBox { ScenePoint min,max; std::string label; };
struct ScenePath { std::vector<ScenePoint> points; };
struct SceneEllipse { ScenePoint center; float rx{},ry{}; };
struct SceneMarker { ScenePoint center; };
struct SceneText { ScenePoint anchor; std::string text; };
struct SceneRaster {
    std::uint32_t width{},height{};
    // Full-frame, tightly packed row-major U8 coverage/intensity.
    // 0 is transparent, 255 is full configured opacity. No palette or pitch.
    std::vector<std::uint8_t> samples;
};
using SceneGeometry=std::variant<SceneBox,ScenePath,SceneEllipse,SceneMarker,SceneText,SceneRaster>;
struct SceneItem { std::uint16_t outputId{}; SceneGeometry geometry; };
struct Scene {
    media::FrameKey key{};
    std::uint64_t catalogHash{};
    std::uint32_t width{},height{};
    std::vector<SceneItem> items;
};
inline constexpr std::size_t kSceneMaxItems=1024;
inline constexpr std::size_t kSceneMaxPoints=4096;
inline constexpr std::size_t kSceneMaxTotalPoints=65536;
inline constexpr std::size_t kSceneMaxRasterBytes=16U*1024U*1024U;
inline constexpr std::size_t kSceneMaxTextBytes=512;
inline constexpr std::uint32_t kSceneMaxDimension=8192;

struct SceneDrawEntry { std::size_t itemIndex{},outputIndex{}; };
using SceneDrawPlan=std::vector<SceneDrawEntry>;

// Validate before producing any draw commands. A mismatch never falls back to
// a neighbouring frame or dictionary. Even hidden payloads must be valid.
// Entries borrow indices into unchanged scene/catalogue; equal ID preserves
// item insertion order, independent of catalogue or input layer order.
inline std::optional<SceneDrawPlan> planScene(const Scene& scene,const Catalog& catalog,
                                             media::FrameKey expected) {
    if(scene.key!=expected || scene.catalogHash!=catalog.hash ||
       !scene.width || !scene.height || scene.width>kSceneMaxDimension ||
       scene.height>kSceneMaxDimension || scene.items.size()>kSceneMaxItems ||
       catalog.outputs.size()>128) return std::nullopt;
    const float limit=4.0F*static_cast<float>(std::max(scene.width,scene.height));
    const auto point=[&](ScenePoint p) {
        return std::isfinite(p.x)&&std::isfinite(p.y)&&
            std::abs(p.x)<=limit&&std::abs(p.y)<=limit;
    };
    const auto text=[](const std::string& s) {
        return s.size()<=kSceneMaxTextBytes && s.find('\0')==std::string::npos;
    };
    // Catalogue normally comes from the strict parser; also protect callers
    // constructing an in-memory catalogue (preview, tests).
    for(std::size_t i=0;i<catalog.outputs.size();++i) {
        if(!catalog.outputs[i].id) return std::nullopt;
        for(std::size_t j=0;j<i;++j)
            if(catalog.outputs[i].id==catalog.outputs[j].id) return std::nullopt;
    }
    std::size_t rasterBytes=0,totalPoints=0;
    SceneDrawPlan result;
    result.reserve(scene.items.size());
    for(std::size_t i=0;i<scene.items.size();++i) {
        const auto& item=scene.items[i];
        const auto it=std::find_if(catalog.outputs.begin(),catalog.outputs.end(),
            [&](const Output& o){return o.id==item.outputId;});
        if(it==catalog.outputs.end()) return std::nullopt;
        const auto& g=it->geometry;
        bool valid=false;
        if(const auto* b=std::get_if<SceneBox>(&item.geometry)) {
            valid=g=="bbox"&&point(b->min)&&point(b->max)&&
                b->min.x<b->max.x&&b->min.y<b->max.y&&text(b->label);
        } else if(const auto* p=std::get_if<ScenePath>(&item.geometry)) {
            const auto n=p->points.size();
            valid=((g=="line"||g=="arrow")?n==2:
                   g=="polyline"?n>=2:g=="polygon"?n>=3:false)&&
                n<=kSceneMaxPoints&&n<=kSceneMaxTotalPoints-totalPoints&&
                std::all_of(p->points.begin(),p->points.end(),point);
            if(valid) totalPoints+=n;
        } else if(const auto* e=std::get_if<SceneEllipse>(&item.geometry)) {
            valid=(g=="circle"||g=="ellipse")&&point(e->center)&&
                std::isfinite(e->rx)&&std::isfinite(e->ry)&&e->rx>0&&e->ry>0&&
                e->rx<=limit&&e->ry<=limit&&(g!="circle"||e->rx==e->ry);
        } else if(const auto* m=std::get_if<SceneMarker>(&item.geometry)) {
            valid=g=="point"&&point(m->center);
        } else if(const auto* t=std::get_if<SceneText>(&item.geometry)) {
            valid=g=="text"&&point(t->anchor)&&text(t->text);
        } else if(const auto* r=std::get_if<SceneRaster>(&item.geometry)) {
            const auto bytes=static_cast<std::uint64_t>(r->width)*r->height;
            valid=isRasterGeometry(g)&&r->width>0&&r->height>0&&
                r->width<=kSceneMaxDimension&&r->height<=kSceneMaxDimension&&
                bytes==r->samples.size()&&bytes<=kSceneMaxRasterBytes-rasterBytes;
            if(valid) rasterBytes+=r->samples.size();
        }
        if(!valid) return std::nullopt;
        if(it->visible) result.push_back({i,static_cast<std::size_t>(it-catalog.outputs.begin())});
    }
    std::stable_sort(result.begin(),result.end(),[&](const auto& a,const auto& b) {
        const auto& x=catalog.outputs[a.outputIndex];const auto& y=catalog.outputs[b.outputIndex];
        if(x.zOrder!=y.zOrder) return x.zOrder<y.zOrder;
        return x.id<y.id;
    });
    return result;
}
} // namespace reg::vtr
