#include "vtr/VtrReceiver.hpp"
#include "platform/UdpSender.hpp"
#include "platform/UdpSocket.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
#include <limits>
using namespace reg::vtr;
using namespace reg::vtr::wire;
void require(bool b,const char* msg){if(!b)throw std::runtime_error(msg);}
void patch32(Bytes& b,std::size_t offset,std::uint32_t n){
    for(unsigned i=0;i<4;++i)b[offset+i]=static_cast<std::uint8_t>(n>>(i*8));
}
void fixCrc(Bytes& b){patch32(b,b.size()-4,crc32c(std::span<const std::uint8_t>(b).first(b.size()-4)));}
int main(){
    try{
        Catalog c;c.hash=0x123456789abcdef0ULL;
        auto output=[&](std::uint16_t id,const char* geom,const char* bench,bool visible=true){
            Output o;o.id=id;o.geometry=geom;o.benchmark=bench;o.visible=visible;c.outputs.push_back(o);
        };
        output(1,"bbox","bbox_iou",false);output(2,"mask","sky_mask_iou");
        output(3,"heatmap","none");output(4,"polyline","none");output(5,"bbox","none");
        output(6,"ellipse","none");output(7,"point","none");output(8,"text","none");
        Frame f;f.scene.key={7,42};f.scene.catalogHash=c.hash;f.scene.width=1920;f.scene.height=1080;
        f.sessionId=55;f.sequence=0xffffffffU;f.cvBeginNs=100;f.cvEndNs=200;
        SceneRaster noise{64,64,Bytes(4096)};
        for(std::size_t i=0;i<noise.samples.size();++i)noise.samples[i]=static_cast<std::uint8_t>(i%251);
        f.scene.items={{1,SceneBox{{10,20},{100,200},"abc"}},
            {2,SceneRaster{1920,1080,Bytes(1920*1080,255)}},{3,noise},
            {4,ScenePath{{{1,2},{3,4},{5,6}}}},{5,SceneBox{{0,0},{5,5},"ROI"}},
            {6,SceneEllipse{{10,20},2,3}},{7,SceneMarker{{1,2}}},{8,SceneText{{2,3},"text"}}};
        f.observations={{0,123,4,IdScope::Persistent,Lifecycle::Confirmed,GeometryState::Propagated,true,true,false,0.75F}};
        const std::string known="123456789";
        require(crc32c({reinterpret_cast<const std::uint8_t*>(known.data()),known.size()})==0xe3069283U,"CRC vector");
        auto b=encode(f,c);require(b.size()<5000,"compressible mask was not RLE encoded");
        require(b[0]=='V'&&b[3]=='1'&&b[4]==1&&b[6]==76&&b[36]==255,"golden header");
        auto g=decode(b,c);require(g.has_value(),"roundtrip decode");
        require(encode(*g,c)==b,"canonical roundtrip");
        require(g->observations[0].id==123&&g->observations[0].selected&&
            g->observations[0].geometryState==GeometryState::Propagated&&g->cvEndNs==200,"observation metadata");
        require(std::get<SceneRaster>(g->scene.items[1].geometry).samples==std::get<SceneRaster>(f.scene.items[1].geometry).samples&&
            std::get<SceneRaster>(g->scene.items[2].geometry).samples==noise.samples,"raw/RLE exact");
        require(benchmarkObservations(*g,c).size()==1,"hidden observation excluded");
        auto bad=f;bad.observations.clear();require(!validateFrame(bad,c),"benchmark without observation");
        bad=f;bad.observations[0].confidence=std::numeric_limits<float>::quiet_NaN();require(!validateFrame(bad,c),"NaN confidence");
        bad=f;bad.observations.push_back(bad.observations[0]);require(!validateFrame(bad,c),"duplicate observation");
        auto wrong=c;wrong.hash++;require(!decode(b,wrong),"wrong catalogue");
        for(std::size_t n=0;n<b.size();++n)require(!decode(std::span<const std::uint8_t>(b).first(n),c),"truncated wire accepted");
        auto corrupt=b;corrupt.back()^=1;require(!decode(corrupt,c),"CRC");
        corrupt=b;corrupt[4]=2;fixCrc(corrupt);require(!decode(corrupt,c),"version");
        corrupt=b;corrupt[78]=99;fixCrc(corrupt);require(!decode(corrupt,c),"unknown geometry tag");
        corrupt=b;patch32(corrupt,80,0xffffffffU);fixCrc(corrupt);require(!decode(corrupt,c),"record size overflow");
        auto packets=fragment(f,c);require(packets.size()>2,"fragment count");
        for(const auto& p:packets)require(p.size()<=kMaxDatagram&&decodeFragment(p).has_value(),"fragment validation");
        auto now=Receiver::Clock::now();Receiver recv(c,55);
        require(!recv.ingest(packets.back(),now)&&!recv.ingest(packets.back(),now),"duplicate partial");
        std::optional<Frame> received;
        for(std::size_t i=packets.size()-1;i-->0;){
            auto v=recv.ingest(packets[i],now);if(v)received=std::move(v);
        }
        require(received&&encode(*received,c)==b&&received->receivedAt==now&&recv.pendingBytes()==0,"reordered assembly");
        require(!recv.ingest(packets.front(),now)&&recv.stats().duplicate==2,"completed duplicate");
        recv.reset(c,55);recv.ingest(packets[0],now);recv.expire(now+Receiver::deadline);
        require(recv.stats().expired==1&&recv.pendingBytes()==0,"deadline eviction");
        for(const auto& p:packets)require(!recv.ingest(p,now+Receiver::deadline),"late fragment revived expired frame");
        recv.reset(c,55);recv.ingest(packets[0],now);
        auto conflict=packets[0];conflict[kFragmentHeader]^=1;fixCrc(conflict);recv.ingest(conflict,now);
        require(recv.stats().conflict==1&&recv.pendingBytes()==0,"conflicting duplicate");
        recv.reset(c,56);for(const auto& p:packets)require(!recv.ingest(p,now),"foreign session");
        require(recv.pendingBytes()==0,"foreign allocation");
        recv.reset(c,55);
        for(unsigned i=0;i<5;++i){auto v=f;v.scene.key.frameId+=i;auto p=fragment(v,c);recv.ingest(p[0],now);}
        require(recv.stats().evicted==1&&recv.pendingBytes()<=Receiver::maxBytes,"pending budget");
        // Actual IPv4 UDP loopback, not a mock. Send/receive each datagram to
        // avoid testing OS receive-buffer size rather than protocol correctness.
        reg::platform::UdpSocket socket("127.0.0.1",0,500);
        reg::platform::UdpSender sender("127.0.0.1",socket.localPort());
        std::array<std::uint8_t,kMaxDatagram+1> buf{};
        recv.reset(c,55);received.reset();
        for(auto it=packets.rbegin();it!=packets.rend();++it){
            require(sender.trySend(*it),"loopback send");
            auto n=socket.receive(buf);require(n==it->size(),"loopback receive");
            auto v=recv.ingest({buf.data(),n},now);if(v)received=std::move(v);
        }
        require(received&&encode(*received,c)==b&&recv.stats().completed==1,"loopback frame");
        Frame empty;empty.sessionId=55;empty.scene.key={7,43};empty.scene.catalogHash=c.hash;
        empty.scene.width=1920;empty.scene.height=1080;empty.sequence=0;
        require(decode(encode(empty,c),c).has_value(),"empty frame");
        std::cout<<"VTR1 codec, CRC, RLE, native observations, bounds, reassembly and real UDP loopback PASS\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
