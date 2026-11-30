#pragma once
#include "vtr/VtrScene.hpp"
#include "vtr/VtrDraw.hpp"

namespace reg::vtr::draw {
// Offline/reference raster adapter. Explicitly bounded: full-resolution
// production raster resources need a texture/GPU adapter, never per-cell ImGui.
inline constexpr std::size_t kReferenceRasterMaxCells=4096;
inline bool sceneReference(ImDrawList* d,const Scene& scene,const Catalog& catalog,
                           media::FrameKey expected,ImVec2 min,ImVec2 max) {
    const auto plan=planScene(scene,catalog,expected);
    if(!d||!plan||!std::isfinite(min.x)||!std::isfinite(min.y)||
       !std::isfinite(max.x)||!std::isfinite(max.y)||max.x<=min.x||max.y<=min.y||
       !std::isfinite(max.x-min.x)||!std::isfinite(max.y-min.y)) return false;
    // Preflight all visible resources: failure leaves the draw list untouched.
    std::size_t cells=0;
    for(const auto& entry:*plan) {
        if(const auto* r=std::get_if<SceneRaster>(&scene.items[entry.itemIndex].geometry)) {
            if(r->samples.size()>kReferenceRasterMaxCells-cells) return false;
            cells+=r->samples.size();
        }
    }
    const float sx=(max.x-min.x)/static_cast<float>(scene.width);
    const float sy=(max.y-min.y)/static_cast<float>(scene.height);
    const auto map=[&](ScenePoint p){return ImVec2{min.x+p.x*sx,min.y+p.y*sy};};
    d->PushClipRect(min,max,true);
    for(const auto& entry:*plan) {
        const auto& o=catalog.outputs[entry.outputIndex];
        const auto& geometry=scene.items[entry.itemIndex].geometry;
        const auto ink=rgba(o.osd.stroke.color,o.osd.alpha);
        if(const auto* b=std::get_if<SceneBox>(&geometry)) {
            const auto a=map(b->min),z=map(b->max);
            rectangle(d,o.box,a,z);
            drawLabel(d,o,a,z,min,max,b->label);
        } else if(const auto* p=std::get_if<ScenePath>(&geometry)) {
            std::vector<ImVec2> points;points.reserve(p->points.size());
            for(auto v:p->points) points.push_back(map(v));
            if(o.geometry=="polygon"&&o.osd.fill) filledPath(d,points,o.osd);
            outline(d,points,o.osd,o.geometry=="polygon");
            if(o.geometry=="arrow"&&o.osd.stroke.pattern!="none") {
                const auto a=points.front(),b=points.back();
                const float len=std::hypot(b.x-a.x,b.y-a.y);
                if(len>0.01F) {
                    const float h=std::min(o.osd.arrowHeadPx,len*0.45F);
                    const float ux=(b.x-a.x)/len,uy=(b.y-a.y)/len;
                    Osd cap=o.osd;cap.stroke.pattern="solid";
                    outline(d,{{b.x-ux*h-uy*h*0.45F,b.y-uy*h+ux*h*0.45F},
                        b,{b.x-ux*h+uy*h*0.45F,b.y-uy*h-ux*h*0.45F}},cap,false);
                }
            }
        } else if(const auto* e=std::get_if<SceneEllipse>(&geometry)) {
            auto points=ellipsePath(map(e->center),e->rx*sx,e->ry*sy);
            if(o.osd.fill) filledPath(d,points,o.osd);
            outline(d,points,o.osd,true);
        } else if(const auto* p=std::get_if<SceneMarker>(&geometry)) {
            if(o.osd.outlineWidth>0)
                d->AddCircleFilled(map(p->center),o.osd.pointRadiusPx+o.osd.outlineWidth,
                    rgba(o.osd.outlineColor,o.osd.outlineAlpha));
            d->AddCircleFilled(map(p->center),o.osd.pointRadiusPx,ink);
        } else if(const auto* t=std::get_if<SceneText>(&geometry)) {
            d->AddText(map(t->anchor),ink,t->text.c_str());
        } else if(const auto* r=std::get_if<SceneRaster>(&geometry)) {
            if(o.osd.alpha<=0) continue;
            const float dx=(max.x-min.x)/static_cast<float>(r->width);
            const float dy=(max.y-min.y)/static_cast<float>(r->height);
            // Merge equal neighbouring samples within each row. No overlap,
            // no double alpha at run boundaries; nearest-cell reference.
            for(std::uint32_t y=0;y<r->height;++y) {
                for(std::uint32_t x=0;x<r->width;) {
                    const auto value=r->samples[static_cast<std::size_t>(y)*r->width+x];
                    const auto start=x++;
                    while(x<r->width&&r->samples[static_cast<std::size_t>(y)*r->width+x]==value) ++x;
                    if(value) d->AddRectFilled({min.x+start*dx,min.y+y*dy},
                        {min.x+x*dx,min.y+(y+1)*dy},
                        rgba(o.osd.stroke.color,o.osd.alpha*static_cast<float>(value)/255.0F));
                }
            }
        }
    }
    d->PopClipRect();
    return true;
}
} // namespace reg::vtr::draw
