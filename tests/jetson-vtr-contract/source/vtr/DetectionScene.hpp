#pragma once
#include "detection/detection.hpp"
#include "vtr/VtrFrame.hpp"
#include <stdexcept>

namespace vision::vtr {
// Native exact-key scene for the existing detector publication callback.
// Does not invent track IDs or infer tracker state; detector results are
// frame-local. No raster pointer readback, no use of nearest preview frame.
inline reg::vtr::Frame detectionScene(const DetectionEvent& event,const reg::vtr::Catalog& catalog,
    std::uint64_t session,std::uint32_t sequence,std::uint16_t output,std::uint64_t generation){
    const auto& f=event.result.frame;
    const auto key=f.identity.sourceKey;
    if(!key||!key->streamEpoch||f.identity.sourceGeneration!=generation||
       !f.width||!f.height||event.detectorBeginNs<=0||event.detectorEndNs<event.detectorBeginNs)
        throw std::invalid_argument("invalid exact source result");
    reg::vtr::Frame frame;
    frame.sessionId=session;frame.sequence=sequence;
    frame.cvBeginNs=static_cast<std::uint64_t>(event.detectorBeginNs);
    frame.cvEndNs=static_cast<std::uint64_t>(event.detectorEndNs);
    frame.scene.key={key->streamEpoch,key->frameId};frame.scene.catalogHash=catalog.hash;
    frame.scene.width=f.width;frame.scene.height=f.height;
    for(const auto& d:event.result.detections){
        if(frame.scene.items.size()==reg::vtr::kSceneMaxItems)break;
        if(d.classId<0||d.classId>65535||!std::isfinite(d.confidence)||d.confidence<0||d.confidence>1||
           !std::isfinite(d.x1)||!std::isfinite(d.y1)||!std::isfinite(d.x2)||!std::isfinite(d.y2))continue;
        const float w=static_cast<float>(f.width),h=static_cast<float>(f.height);
        reg::vtr::SceneBox box{{std::clamp(d.x1,0.F,w),std::clamp(d.y1,0.F,h)},
            {std::clamp(d.x2,0.F,w),std::clamp(d.y2,0.F,h)},{}};
        if(box.max.x<=box.min.x||box.max.y<=box.min.y)continue;
        auto i=static_cast<std::uint32_t>(frame.scene.items.size());
        frame.scene.items.push_back({output,std::move(box)});
        frame.observations.push_back({i,i,static_cast<std::uint16_t>(d.classId),
            reg::vtr::IdScope::FrameLocal,reg::vtr::Lifecycle::Unspecified,
            reg::vtr::GeometryState::Observed,true,false,false,d.confidence});
    }
    if(!reg::vtr::validateFrame(frame,catalog))throw std::invalid_argument("invalid VTR scene");
    return frame;
}
}
