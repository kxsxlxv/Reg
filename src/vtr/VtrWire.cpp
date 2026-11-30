#include "vtr/VtrWire.hpp"
#include <array>
#include <bit>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace reg::vtr::wire {
namespace {
constexpr std::array<std::uint8_t,4> frameMagic{'V','T','R','1'}, fragMagic{'V','T','F','1'};
constexpr std::uint16_t version=1;
static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559);
struct BadWire {};
struct Writer {
    Bytes b;
    template<class T> void u(T x) {
        static_assert(std::is_unsigned_v<T>);
        for(std::size_t i=0;i<sizeof(T);++i) b.push_back(static_cast<std::uint8_t>(x>>(8*i)));
    }
    void f(float x){u(std::bit_cast<std::uint32_t>(x));}
    void point(ScenePoint p){f(p.x);f(p.y);}
    void bytes(std::span<const std::uint8_t> v){b.insert(b.end(),v.begin(),v.end());}
    void text(const std::string& s){
        u(static_cast<std::uint16_t>(s.size()));
        bytes({reinterpret_cast<const std::uint8_t*>(s.data()),s.size()});
    }
    void patch32(std::size_t off,std::uint32_t x){
        for(std::size_t i=0;i<4;++i)b[off+i]=static_cast<std::uint8_t>(x>>(8*i));
    }
};
struct Reader {
    std::span<const std::uint8_t> b;std::size_t pos{};
    std::size_t left() const {return b.size()-pos;}
    std::span<const std::uint8_t> take(std::size_t n) {
        if(n>left())throw BadWire{};
        auto result=b.subspan(pos,n);pos+=n;return result;
    }
    template<class T> T u(){
        static_assert(std::is_unsigned_v<T>);
        auto data=take(sizeof(T));std::uint64_t result=0;
        for(std::size_t i=0;i<sizeof(T);++i)result|=std::uint64_t(data[i])<<(8*i);
        return static_cast<T>(result);
    }
    float f(){return std::bit_cast<float>(u<std::uint32_t>());}
    ScenePoint point(){return {f(),f()};}
    std::string text(){
        auto n=u<std::uint16_t>();if(n>kSceneMaxTextBytes)throw BadWire{};
        auto s=take(n);return {reinterpret_cast<const char*>(s.data()),s.size()};
    }
    void expect(std::size_t n){if(left()!=n)throw BadWire{};}
};
bool checksum(std::span<const std::uint8_t> b){
    if(b.size()<4)return false;
    Reader r{b.last(4)};
    return crc32c(b.first(b.size()-4))==r.u<std::uint32_t>();
}
std::uint8_t tag(const SceneGeometry& g) {
    if(std::holds_alternative<SceneBox>(g))return 1;
    if(std::holds_alternative<ScenePath>(g))return 2;
    if(std::holds_alternative<SceneEllipse>(g))return 3;
    if(std::holds_alternative<SceneMarker>(g))return 4;
    if(std::holds_alternative<SceneText>(g))return 5;
    if(std::holds_alternative<SceneRaster>(g))return 6;
    throw std::invalid_argument("invalid VTR geometry tag");
}
void encodeGeometry(Writer& w,const SceneGeometry& g){
    if(const auto* b=std::get_if<SceneBox>(&g)){w.point(b->min);w.point(b->max);w.text(b->label);}
    else if(const auto* p=std::get_if<ScenePath>(&g)){
        w.u(static_cast<std::uint16_t>(p->points.size()));for(auto v:p->points)w.point(v);
    }else if(const auto* e=std::get_if<SceneEllipse>(&g)){w.point(e->center);w.f(e->rx);w.f(e->ry);}
    else if(const auto* m=std::get_if<SceneMarker>(&g))w.point(m->center);
    else if(const auto* t=std::get_if<SceneText>(&g)){w.point(t->anchor);w.text(t->text);}
    else if(const auto* r=std::get_if<SceneRaster>(&g)){
        w.u(r->width);w.u(r->height);
        // RLE pairs (count:u16,value:u8); choose raw if RLE is not smaller.
        Bytes runs;
        for(std::size_t i=0;i<r->samples.size();){
            auto j=i+1;while(j<r->samples.size()&&j-i<65535&&r->samples[j]==r->samples[i])++j;
            auto n=j-i;
            if(runs.size()+3>=r->samples.size()){runs.clear();break;}
            runs.push_back(static_cast<std::uint8_t>(n));runs.push_back(static_cast<std::uint8_t>(n>>8));
            runs.push_back(r->samples[i]);i=j;
        }
        w.u(std::uint8_t(runs.empty()?0:1));
        w.bytes(runs.empty()?std::span<const std::uint8_t>(r->samples):std::span<const std::uint8_t>(runs));
    }
}
SceneGeometry decodeGeometry(Reader& r,std::uint8_t kind,std::size_t& rasterBudget,std::size_t& pointBudget){
    switch(kind){
    case 1:return SceneBox{r.point(),r.point(),r.text()};
    case 2:{
        auto n=r.u<std::uint16_t>();
        if(n>kSceneMaxPoints||n>pointBudget||std::size_t(n)*8>r.left())throw BadWire{};
        pointBudget-=n;ScenePath p;p.points.reserve(n);
        for(unsigned i=0;i<n;++i)p.points.push_back(r.point());return p;
    }
    case 3:return SceneEllipse{r.point(),r.f(),r.f()};
    case 4:return SceneMarker{r.point()};
    case 5:return SceneText{r.point(),r.text()};
    case 6:{
        SceneRaster s;s.width=r.u<std::uint32_t>();s.height=r.u<std::uint32_t>();
        auto codec=r.u<std::uint8_t>();
        const auto n=std::uint64_t(s.width)*s.height;
        if(!s.width||!s.height||s.width>kSceneMaxDimension||s.height>kSceneMaxDimension||n>rasterBudget)
            throw BadWire{};
        rasterBudget-=static_cast<std::size_t>(n);
        if(codec==0){r.expect(static_cast<std::size_t>(n));auto p=r.take(r.left());s.samples.assign(p.begin(),p.end());}
        else if(codec==1){
            if(r.left()%3||r.left()>=n)throw BadWire{};
            s.samples.reserve(static_cast<std::size_t>(n));
            while(r.left()){
                auto count=r.u<std::uint16_t>();auto value=r.u<std::uint8_t>();
                if(!count||count>n-s.samples.size())throw BadWire{};
                s.samples.insert(s.samples.end(),count,value);
            }
            if(s.samples.size()!=n)throw BadWire{};
        }else throw BadWire{};
        return s;
    }
    default:throw BadWire{};
    }
}
void writeIdentity(Writer& w,const Identity& id){
    w.u(id.session);w.u(id.key.streamEpoch);w.u(id.key.frameId);w.u(id.sequence);
}
Identity readIdentity(Reader& r){
    Identity id;id.session=r.u<std::uint64_t>();id.key.streamEpoch=r.u<std::uint64_t>();
    id.key.frameId=r.u<std::uint64_t>();id.sequence=r.u<std::uint32_t>();return id;
}
}
std::uint32_t crc32c(std::span<const std::uint8_t> bytes) noexcept {
    static constexpr auto table=[]{
        std::array<std::uint32_t,256> t{};
        for(std::uint32_t i=0;i<256;++i){auto c=i;for(int j=0;j<8;++j)c=(c>>1)^((c&1)?0x82f63b78U:0U);t[i]=c;}
        return t;
    }();
    std::uint32_t c=0xffffffffU;
    for(auto byte:bytes)c=(c>>8)^table[(c^byte)&255U];
    return ~c;
}
Bytes encode(const Frame& f,const Catalog& c){
    if(!validateFrame(f,c))throw std::invalid_argument("invalid VTR frame");
    Writer w;w.bytes(frameMagic);w.u(version);w.u(std::uint16_t(kFrameHeader));w.u(std::uint32_t(0));
    writeIdentity(w,{f.sessionId,f.scene.key,f.sequence});
    w.u(f.scene.catalogHash);w.u(f.cvBeginNs);w.u(f.cvEndNs);
    w.u(f.scene.width);w.u(f.scene.height);w.u(static_cast<std::uint16_t>(f.scene.items.size()));w.u(std::uint16_t(0));
    std::vector<const Observation*> obs(f.scene.items.size(),nullptr);
    for(const auto& o:f.observations)obs[o.itemIndex]=&o;
    for(std::size_t i=0;i<f.scene.items.size();++i){
        const auto& item=f.scene.items[i];const auto* o=obs[i];
        w.u(item.outputId);w.u(tag(item.geometry));w.u(std::uint8_t(o?1:0));
        auto sizeOffset=w.b.size();w.u(std::uint32_t(0));auto start=w.b.size();
        if(o){
            w.u(o->id);w.u(o->classId);w.u(static_cast<std::uint8_t>(o->scope));
            w.u(static_cast<std::uint8_t>(o->lifecycle));w.u(static_cast<std::uint8_t>(o->geometryState));
            w.u(static_cast<std::uint8_t>((o->detector?1:0)|(o->selected?2:0)|(o->weak?4:0)));
            w.u(std::uint16_t(0));w.f(o->confidence);
        }
        encodeGeometry(w,item.geometry);
        w.patch32(sizeOffset,static_cast<std::uint32_t>(w.b.size()-start));
        if(w.b.size()>kMaxFrameBytes-4)throw std::invalid_argument("VTR wire frame too large");
    }
    w.patch32(8,static_cast<std::uint32_t>(w.b.size()+4));w.u(crc32c(w.b));return std::move(w.b);
}
std::optional<Frame> decode(std::span<const std::uint8_t> b,const Catalog& c){
    if(b.size()<kFrameHeader+4||b.size()>kMaxFrameBytes||!checksum(b))return std::nullopt;
    try{
        Reader r{b.first(b.size()-4)};
        auto magic=r.take(4);
        if(!std::equal(magic.begin(),magic.end(),frameMagic.begin())||r.u<std::uint16_t>()!=version||
           r.u<std::uint16_t>()!=kFrameHeader||r.u<std::uint32_t>()!=b.size())return std::nullopt;
        auto id=readIdentity(r);
        Frame f;f.sessionId=id.session;f.scene.key=id.key;f.sequence=id.sequence;
        f.scene.catalogHash=r.u<std::uint64_t>();f.cvBeginNs=r.u<std::uint64_t>();f.cvEndNs=r.u<std::uint64_t>();
        f.scene.width=r.u<std::uint32_t>();f.scene.height=r.u<std::uint32_t>();
        auto count=r.u<std::uint16_t>();
        if(r.u<std::uint16_t>()||!f.sessionId||!f.scene.key.streamEpoch||
           !f.scene.catalogHash||f.scene.catalogHash!=c.hash||
           !f.scene.width||!f.scene.height||f.scene.width>kSceneMaxDimension||f.scene.height>kSceneMaxDimension||
           count>kSceneMaxItems||std::size_t(count)*8>r.left())return std::nullopt;
        std::size_t rasterBudget=kSceneMaxRasterBytes,pointBudget=kSceneMaxTotalPoints;
        f.scene.items.reserve(count);
        for(std::uint32_t i=0;i<count;++i){
            auto out=r.u<std::uint16_t>();auto kind=r.u<std::uint8_t>();auto flags=r.u<std::uint8_t>();
            auto size=r.u<std::uint32_t>();Reader body{r.take(size)};
            if(flags>1)throw BadWire{};
            if(flags){
                Observation o;o.itemIndex=i;o.id=body.u<std::uint64_t>();o.classId=body.u<std::uint16_t>();
                o.scope=static_cast<IdScope>(body.u<std::uint8_t>());o.lifecycle=static_cast<Lifecycle>(body.u<std::uint8_t>());
                o.geometryState=static_cast<GeometryState>(body.u<std::uint8_t>());auto sem=body.u<std::uint8_t>();
                if(sem>7||body.u<std::uint16_t>())throw BadWire{};
                o.detector=sem&1;o.selected=sem&2;o.weak=sem&4;o.confidence=body.f();
                f.observations.push_back(o);
            }
            auto g=decodeGeometry(body,kind,rasterBudget,pointBudget);body.expect(0);
            f.scene.items.push_back({out,std::move(g)});
        }
        r.expect(0);
        if(!validateFrame(f,c))return std::nullopt;
        return f;
    }catch(const BadWire&){return std::nullopt;}
}
std::vector<Bytes> fragment(const Frame& f,const Catalog& c,Channel channel){
    if(channel==Channel::Raster&&!rasterOnly(f))throw std::invalid_argument("VTR raster channel contains non-raster items");
    const auto b=encode(f,c);
    auto count=(b.size()+kChunkBytes-1)/kChunkBytes;
    std::vector<Bytes> result;result.reserve(count);
    for(std::size_t i=0;i<count;++i){
        Writer w;auto magic=fragMagic;if(channel==Channel::Raster)magic[2]='R';w.bytes(magic);w.u(version);w.u(std::uint16_t(kFragmentHeader));
        writeIdentity(w,{f.sessionId,f.scene.key,f.sequence});
        w.u(static_cast<std::uint32_t>(b.size()));w.u(static_cast<std::uint16_t>(i));w.u(static_cast<std::uint16_t>(count));
        auto offset=i*kChunkBytes;w.bytes(std::span<const std::uint8_t>(b).subspan(offset,std::min(kChunkBytes,b.size()-offset)));
        w.u(crc32c(w.b));result.push_back(std::move(w.b));
    }
    return result;
}
std::optional<Fragment> decodeFragment(std::span<const std::uint8_t> b){
    if(b.size()<=kFragmentHeader+4||b.size()>kMaxDatagram||!checksum(b))return std::nullopt;
    try{
        Reader r{b.first(b.size()-4)};auto magic=r.take(4);
        auto rasterMagic=fragMagic;rasterMagic[2]='R';
        const bool core=std::equal(magic.begin(),magic.end(),fragMagic.begin());
        const bool raster=std::equal(magic.begin(),magic.end(),rasterMagic.begin());
        if((!core&&!raster)||r.u<std::uint16_t>()!=version||
           r.u<std::uint16_t>()!=kFragmentHeader)return std::nullopt;
        Fragment f;f.channel=raster?Channel::Raster:Channel::Core;f.identity=readIdentity(r);f.total=r.u<std::uint32_t>();f.index=r.u<std::uint16_t>();f.count=r.u<std::uint16_t>();
        if(!f.identity.session||!f.identity.key.streamEpoch||f.total<kFrameHeader+4||
           f.total>kMaxFrameBytes||f.count!=(f.total+kChunkBytes-1)/kChunkBytes||f.index>=f.count)return std::nullopt;
        auto offset=std::size_t(f.index)*kChunkBytes;
        r.expect(std::min(kChunkBytes,std::size_t(f.total)-offset));f.payload=r.take(r.left());return f;
    }catch(const BadWire&){return std::nullopt;}
}
bool hasRaster(const Frame& f) noexcept{
    return std::any_of(f.scene.items.begin(),f.scene.items.end(),[](const auto& i){return std::holds_alternative<SceneRaster>(i.geometry);});
}
bool rasterOnly(const Frame& f) noexcept{
    return f.observations.empty()&&!f.scene.items.empty()&&
        std::all_of(f.scene.items.begin(),f.scene.items.end(),[](const auto& i){return std::holds_alternative<SceneRaster>(i.geometry);});
}
Parts splitFrame(const Frame& f){
    auto header=[&]{Frame out;out.sessionId=f.sessionId;out.sequence=f.sequence;
        out.cvBeginNs=f.cvBeginNs;out.cvEndNs=f.cvEndNs;out.receivedAt=f.receivedAt;
        out.scene.key=f.scene.key;out.scene.catalogHash=f.scene.catalogHash;
        out.scene.width=f.scene.width;out.scene.height=f.scene.height;return out;};
    Parts result{header(),header()};
    std::vector<std::uint32_t> remap(f.scene.items.size());
    for(std::size_t i=0;i<f.scene.items.size();++i){
        const auto& item=f.scene.items[i];
        if(std::holds_alternative<SceneRaster>(item.geometry))result.raster.scene.items.push_back(item);
        else{remap[i]=static_cast<std::uint32_t>(result.core.scene.items.size());result.core.scene.items.push_back(item);}
    }
    for(auto o:f.observations){
        if(o.itemIndex>=remap.size()||std::holds_alternative<SceneRaster>(f.scene.items[o.itemIndex].geometry))
            throw std::invalid_argument("VTR split invalid observation");
        o.itemIndex=remap[o.itemIndex];result.core.observations.push_back(o);
    }
    return result;
}
PacketParts fragmentParts(const Frame& f,const Catalog& c){
    if(!validateFrame(f,c))throw std::invalid_argument("invalid VTR split frame");
    auto parts=splitFrame(f);
    PacketParts result;result.core=fragment(parts.core,c);
    if(!parts.raster.scene.items.empty())result.raster=fragment(parts.raster,c,Channel::Raster);
    return result;
}
} // namespace reg::vtr::wire
