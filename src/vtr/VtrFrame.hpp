#pragma once
#include "vtr/VtrScene.hpp"
#include <chrono>
#include <limits>

namespace reg::vtr {
enum class IdScope : std::uint8_t { FrameLocal=0, Persistent=1 };
enum class Lifecycle : std::uint8_t { Unspecified=0, Tentative=1, Confirmed=2, Lost=3 };
enum class GeometryState : std::uint8_t { Observed=0, Propagated=1, Predicted=2, Held=3 };
// These independent semantic dimensions are not CVM1 flags. An observation
// belongs to a BBOX scene item; styles/visibility are never evaluation filters.
struct Observation {
    std::uint32_t itemIndex{};
    std::uint64_t id{};
    std::uint16_t classId{};
    IdScope scope{};
    Lifecycle lifecycle{};
    GeometryState geometryState{};
    bool detector{},selected{},weak{};
    float confidence{};
};
struct Frame {
    Scene scene;
    std::uint64_t sessionId{}; // sender instance, changes on restart
    std::uint32_t sequence{};  // wraps, independent of FrameKey
    std::uint64_t cvBeginNs{},cvEndNs{};
    std::vector<Observation> observations;
    std::chrono::steady_clock::time_point receivedAt{}; // receiver-local, not wire
};
// Strict Unicode scalar UTF-8: reject overlong, surrogates, out-of-range and
// incomplete sequences. Text is already byte-bounded by the scene validator.
inline bool validWireText(std::string_view s) noexcept {
    for(std::size_t i=0;i<s.size();) {
        auto b=static_cast<unsigned char>(s[i++]);
        if(b==0)return false;
        if(b<0x80)continue;
        unsigned n=0,cp=0,min=0;
        if(b>=0xc2&&b<=0xdf){n=1;cp=b&31;min=0x80;}
        else if(b>=0xe0&&b<=0xef){n=2;cp=b&15;min=0x800;}
        else if(b>=0xf0&&b<=0xf4){n=3;cp=b&7;min=0x10000;}
        else return false;
        if(n>s.size()-i)return false;
        for(unsigned j=0;j<n;++j){
            auto tail=static_cast<unsigned char>(s[i++]);
            if((tail&0xc0)!=0x80)return false;
            cp=(cp<<6)|(tail&63);
        }
        if(cp<min||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
    }
    return true;
}
inline bool validateFrame(const Frame& f,const Catalog& catalog) {
    if(!f.sessionId || !f.scene.key.streamEpoch || !f.scene.catalogHash ||
       f.cvEndNs<f.cvBeginNs || f.observations.size()>f.scene.items.size() ||
       !planScene(f.scene,catalog,f.scene.key)) return false;
    std::vector<bool> seen(f.scene.items.size(),false);
    for(const auto& o:f.observations) {
        if(o.itemIndex>=f.scene.items.size()||seen[o.itemIndex]||
           !std::holds_alternative<SceneBox>(f.scene.items[o.itemIndex].geometry)||
           static_cast<unsigned>(o.scope)>1||static_cast<unsigned>(o.lifecycle)>3||
           static_cast<unsigned>(o.geometryState)>3||!std::isfinite(o.confidence)||
           o.confidence<0||o.confidence>1) return false;
        // Benchmark coordinates must describe a nonempty in-frame rectangle.
        const auto& item=f.scene.items[o.itemIndex];
        const auto out=std::find_if(catalog.outputs.begin(),catalog.outputs.end(),
            [&](const Output& v){return v.id==item.outputId;});
        const auto& b=std::get<SceneBox>(item.geometry);
        if(out->benchmark=="bbox_iou" &&
           (b.min.x<0||b.min.y<0||b.max.x>static_cast<float>(f.scene.width)||
            b.max.y>static_cast<float>(f.scene.height))) return false;
        seen[o.itemIndex]=true;
    }
    for(std::size_t i=0;i<f.scene.items.size();++i) {
        const auto& g=f.scene.items[i].geometry;
        if(const auto* b=std::get_if<SceneBox>(&g);b&&!validWireText(b->label))return false;
        if(const auto* t=std::get_if<SceneText>(&g);t&&!validWireText(t->text))return false;
        const auto out=std::find_if(catalog.outputs.begin(),catalog.outputs.end(),
            [&](const Output& v){return v.id==f.scene.items[i].outputId;});
        if(out->benchmark=="bbox_iou"&&(!seen[i]||out->geometry!="bbox")) return false;
    }
    return true;
}
// Native VTR analytics view. The caller must provide a validated frame and its
// matching catalogue. Never infer observations from visual labels or visibility.
inline std::vector<const Observation*> benchmarkObservations(const Frame& f,const Catalog& catalog) {
    std::vector<const Observation*> result;
    if(!validateFrame(f,catalog)) return result;
    for(const auto& o:f.observations) {
        const auto id=f.scene.items[o.itemIndex].outputId;
        const auto it=std::find_if(catalog.outputs.begin(),catalog.outputs.end(),
            [&](const Output& v){return v.id==id;});
        if(it->benchmark=="bbox_iou") result.push_back(&o);
    }
    return result;
}
} // namespace reg::vtr
