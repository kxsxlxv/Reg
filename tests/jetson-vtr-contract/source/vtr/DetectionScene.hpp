#pragma once
#include "detection/detection.hpp"
#include "vtr/VtrFrame.hpp"
#include <stdexcept>
#include <string_view>

namespace vision::vtr {
// Resolve only fields actually supplied by the observation. No fabricated
// persistent IDs; unresolved templates yield an empty label on both clients.
inline std::string sceneLabel(const reg::vtr::Output& output,const Detection& d,
                              std::optional<std::uint64_t> trackId){
    if(!output.label.show)return {};
    auto label=output.label.text;
    auto replace=[&](std::string_view token,const std::string& value){
        for(std::size_t pos=0;(pos=label.find(token,pos))!=std::string::npos;){
            label.replace(pos,token.size(),value);pos+=value.size();
        }
    };
    replace("{conf_pct}",std::to_string(int(std::lround(d.confidence*100))));
    replace("{class_id}",std::to_string(d.classId));
    if(trackId){replace("{track_id}",std::to_string(*trackId));replace("{id}",std::to_string(*trackId));}
    if(label.find('{')!=std::string::npos||label.size()>512||!reg::vtr::validWireText(label))return {};
    return label;
}
inline const reg::vtr::Output* bboxOutput(const reg::vtr::Catalog& catalog,std::string_view key){
    const auto it=std::find_if(catalog.outputs.begin(),catalog.outputs.end(),[&](const auto& o){
        return o.key==key&&o.geometry=="bbox"&&o.benchmark=="bbox_iou";});
    return it==catalog.outputs.end()?nullptr:&*it;
}
// Native exact observation scene. Only geometry already published for the
// source frame is included. Display-time prediction is NOT exported as an
// observation of the original frame.
inline reg::vtr::Frame detectionScene(const DetectionEvent& event,const reg::vtr::Catalog& catalog,
    std::uint64_t session,std::uint32_t sequence,std::uint16_t output,std::uint64_t generation){
    const auto& f=event.result.frame;
    const auto key=f.identity.sourceKey;
    if(!key||!key->streamEpoch||f.identity.sourceGeneration!=generation||
       !f.width||!f.height||event.detectorBeginNs<=0||event.detectorEndNs<event.detectorBeginNs)
        throw std::invalid_argument("invalid exact source result");
    const auto detector=std::find_if(catalog.outputs.begin(),catalog.outputs.end(),[&](const auto& o){
        return o.id==output&&o.geometry=="bbox"&&o.benchmark=="bbox_iou";});
    if(detector==catalog.outputs.end())throw std::invalid_argument("invalid detector output");
    reg::vtr::Frame frame;
    frame.sessionId=session;frame.sequence=sequence;
    frame.cvBeginNs=static_cast<std::uint64_t>(event.detectorBeginNs);
    frame.cvEndNs=static_cast<std::uint64_t>(event.detectorEndNs);
    frame.scene.key={key->streamEpoch,key->frameId};frame.scene.catalogHash=catalog.hash;
    frame.scene.width=f.width;frame.scene.height=f.height;
    const auto append=[&](const Detection& d,const reg::vtr::Output& out,std::uint64_t id,
          reg::vtr::IdScope scope,reg::vtr::Lifecycle lifecycle,bool detected,bool selected,bool weak){
        if(frame.scene.items.size()==reg::vtr::kSceneMaxItems)return;
        if(d.classId<0||d.classId>65535||!std::isfinite(d.confidence)||d.confidence<0||d.confidence>1||
           !std::isfinite(d.x1)||!std::isfinite(d.y1)||!std::isfinite(d.x2)||!std::isfinite(d.y2))return;
        const float w=static_cast<float>(f.width),h=static_cast<float>(f.height);
        reg::vtr::SceneBox box{{std::clamp(d.x1,0.F,w),std::clamp(d.y1,0.F,h)},
            {std::clamp(d.x2,0.F,w),std::clamp(d.y2,0.F,h)},{}};
        if(box.max.x<=box.min.x||box.max.y<=box.min.y)return;
        box.label=sceneLabel(out,d,scope==reg::vtr::IdScope::Persistent?std::optional(id):std::nullopt);
        auto i=static_cast<std::uint32_t>(frame.scene.items.size());
        frame.scene.items.push_back({out.id,std::move(box)});
        frame.observations.push_back({i,id,static_cast<std::uint16_t>(d.classId),scope,lifecycle,
            reg::vtr::GeometryState::Observed,detected,selected,weak,d.confidence});
    };
    for(std::size_t i=0;i<event.result.detections.size()&&frame.scene.items.size()<reg::vtr::kSceneMaxItems;++i)
        append(event.result.detections[i],*detector,i,reg::vtr::IdScope::FrameLocal,
            reg::vtr::Lifecycle::Unspecified,true,false,false);
    // The existing event exposes confirmed MOT tracks, but no per-track
    // prediction provenance. Use its published box without claiming a fresh detection.
    if(event.motActive){
        if(const auto* out=bboxOutput(catalog,"mot_track"))
            for(const auto& track:event.tracks){
                if(frame.scene.items.size()==reg::vtr::kSceneMaxItems)break;
                append(track.box,*out,track.id,reg::vtr::IdScope::Persistent,
                    reg::vtr::Lifecycle::Confirmed,false,track.selectedSot,false);
            }
    }
    // A lost SOT has no valid geometry; no stable SOT ID is exposed in the event.
    if(event.sot&&!event.sot->lost)
        if(const auto* out=bboxOutput(catalog,"sot_track"))
            append(event.sot->box,*out,0,reg::vtr::IdScope::FrameLocal,
                reg::vtr::Lifecycle::Unspecified,false,true,!event.sot->active);
    if(!reg::vtr::validateFrame(frame,catalog))throw std::invalid_argument("invalid VTR scene");
    return frame;
}
}
