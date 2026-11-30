#pragma once
#include "vtr/Renderer.hpp"
#include "vtr/VtrFrame.hpp"

namespace vision::vtr {
// Exact native scene -> existing local vector renderer. No label reformatting
// or semantic inference here. Local display toggles only suppress rendering.
inline std::optional<std::vector<Primitive>> exactVectorPrimitives(
    const reg::vtr::Frame& frame,const Catalog& catalog,
    reg::media::FrameKey key,unsigned width,unsigned height,
    bool boxes=true,bool labels=true){
    if(frame.scene.key!=key||frame.scene.width!=width||frame.scene.height!=height||
       !reg::vtr::validateFrame(frame,catalog))return std::nullopt;
    auto plan=reg::vtr::planScene(frame.scene,catalog,key);
    if(!plan)return std::nullopt;
    std::vector<Primitive> result;
    result.reserve(std::min(plan->size(),maxPrimitives));
    for(const auto& entry:*plan){
        const auto& item=frame.scene.items[entry.itemIndex];
        if(const auto* box=std::get_if<reg::vtr::SceneBox>(&item.geometry)){
            if(result.size()==maxPrimitives)break;
            Primitive p;p.outputId=item.outputId;p.a={box->min.x,box->min.y};
            p.b={box->max.x,box->max.y};p.text=box->label;
            p.drawGeometry=boxes;p.drawLabel=labels;result.push_back(std::move(p));
        }
    }
    return result;
}
}
