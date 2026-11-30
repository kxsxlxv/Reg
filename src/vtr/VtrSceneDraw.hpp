#pragma once
#include "vtr/VtrScene.hpp"
#include "vtr/VtrDraw.hpp"
#include "video/VideoTransform.hpp"
#include <functional>

namespace reg::vtr::draw {
// Offline/reference raster adapter. Explicitly bounded: full-resolution
// production raster resources need a texture/GPU adapter, never per-cell ImGui.
inline constexpr std::size_t kReferenceRasterMaxCells=16384;
// Texture adapter returns an uploaded texture with white RGB and coverage alpha.
using RasterTexture=std::function<ImTextureID(const SceneRaster&)>;
inline bool sceneReference(ImDrawList* d,const Scene& scene,const Catalog& catalog,
                           media::FrameKey expected,ImVec2 min,ImVec2 max,bool boundedLive=false,const RasterTexture& texture={}) {
    const auto plan=planScene(scene,catalog,expected);
    if(!d||!plan||!std::isfinite(min.x)||!std::isfinite(min.y)||
       !std::isfinite(max.x)||!std::isfinite(max.y)||max.x<=min.x||max.y<=min.y||
       !std::isfinite(max.x-min.x)||!std::isfinite(max.y-min.y)) return false;
    // Preflight all visible resources: failure leaves the draw list untouched.
    std::size_t cells=0,rasterCount=0;
    for(const auto& entry:*plan) {
        if(const auto* r=std::get_if<SceneRaster>(&scene.items[entry.itemIndex].geometry)) {
            ++rasterCount;cells+=r->samples.size();
        }
    }
    if(!texture&&!boundedLive&&cells>kReferenceRasterMaxCells)return false;
    const auto rasterBudget=kReferenceRasterMaxCells/std::max<std::size_t>(1,rasterCount);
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
            if(o.geometry=="polygon") filledPath(d,points,o.osd);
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
            if(texture){
                const auto id=texture(*r);
                if(id!=ImTextureID_Invalid){
                    auto& io=ImGui::GetPlatformIO();
                    if(io.DrawCallback_SetSamplerNearest)d->AddCallback(io.DrawCallback_SetSamplerNearest,nullptr);
                    d->AddImage(ImTextureRef(id),min,max,{0,0},{1,1},ink);
                    if(io.DrawCallback_SetSamplerLinear)d->AddCallback(io.DrawCallback_SetSamplerLinear,nullptr);
                }
                continue; // unavailable optional GPU layer never hides vectors
            }
            auto rw=r->width,rh=r->height;
            // Interim live adapter: bounded nearest sampling, never copy or
            // modify the received raster. Full-resolution GPU upload follows.
            if(boundedLive&&cells>kReferenceRasterMaxCells&&r->samples.size()>rasterBudget){
                const auto ratio=std::sqrt(static_cast<double>(rasterBudget)/r->samples.size());
                rw=std::max(1U,static_cast<std::uint32_t>(r->width*ratio));
                rh=std::max(1U,static_cast<std::uint32_t>(r->height*ratio));
                rw=std::min(rw,static_cast<std::uint32_t>(rasterBudget));
                rh=std::min(rh,static_cast<std::uint32_t>(rasterBudget/rw));
            }
            const auto sample=[&](std::uint32_t x,std::uint32_t y){
                const auto ix=std::min(r->width-1,static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(2*x+1)*r->width)/(2*rw)));
                const auto iy=std::min(r->height-1,static_cast<std::uint32_t>(
                    (static_cast<std::uint64_t>(2*y+1)*r->height)/(2*rh)));
                return r->samples[static_cast<std::size_t>(iy)*r->width+ix];
            };
            const float dx=(max.x-min.x)/static_cast<float>(rw);
            const float dy=(max.y-min.y)/static_cast<float>(rh);
            // Merge equal neighbouring samples within each row. No overlap,
            // no double alpha at run boundaries; nearest-cell reference.
            for(std::uint32_t y=0;y<rh;++y) {
                for(std::uint32_t x=0;x<rw;) {
                    const auto value=sample(x,y);
                    const auto start=x++;
                    while(x<rw&&sample(x,y)==value) ++x;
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
// Same draw entry used by Vulkan live OSD and SDL acceptance snapshot.
// The outer clip is the real aspect-fitted video viewport.
inline bool sceneVideo(ImDrawList* d,const Scene& scene,const Catalog& catalog,
                       media::FrameKey expected,const video::VideoTransform& transform,const RasterTexture& texture={}) {
    if(!d)return false;
    const auto v=transform.viewport();
    const auto a=transform.normalizedToScreen(video::Vec2{0,0});
    const auto b=transform.normalizedToScreen(video::Vec2{1,1});
    d->PushClipRect({v.x,v.y},{v.x+v.width,v.y+v.height},true);
    const bool ok=sceneReference(d,scene,catalog,expected,{a.x,a.y},{b.x,b.y},true,texture);
    d->PopClipRect();return ok;
}
} // namespace reg::vtr::draw
