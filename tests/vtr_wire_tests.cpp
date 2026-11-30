#include "vtr/VtrReceiver.hpp"
#include "vtr/VtrUdpInput.hpp"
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
        require(validWireText("Тест")&&validWireText("abc"),"valid UTF-8 rejected");
        for(const auto* bytes:{"\xc0\xaf","\xed\xa0\x80","\xf4\x90\x80\x80","\xe2\x82"}) {
            bad=f;std::get<SceneBox>(bad.scene.items[0].geometry).label=bytes;
            require(!validateFrame(bad,c),"invalid UTF-8 accepted");
        }
        auto wrong=c;wrong.hash++;require(!decode(b,wrong),"wrong catalogue");
        for(std::size_t n=0;n<b.size();++n)require(!decode(std::span<const std::uint8_t>(b).first(n),c),"truncated wire accepted");
        auto corrupt=b;corrupt.back()^=1;require(!decode(corrupt,c),"CRC");
        corrupt=b;corrupt[4]=2;fixCrc(corrupt);require(!decode(corrupt,c),"version");
        corrupt=b;corrupt[78]=99;fixCrc(corrupt);require(!decode(corrupt,c),"unknown geometry tag");
        corrupt=b;patch32(corrupt,80,0xffffffffU);fixCrc(corrupt);require(!decode(corrupt,c),"record size overflow");
        corrupt=b;corrupt[94]=99;fixCrc(corrupt);require(!decode(corrupt,c),"invalid scope enum");
        // First record body is 20-byte observation + 16-byte rect + 2+3 text.
        // Second record is the compressed mask, codec after width/height.
        constexpr std::size_t maskStart=76+8+20+16+2+3;
        require(b[maskStart+8+8]==1,"mask RLE fixture");
        corrupt=b;corrupt[maskStart+8+9]=0;corrupt[maskStart+8+10]=0;
        fixCrc(corrupt);require(!decode(corrupt,c),"zero RLE run");
        corrupt=b;patch32(corrupt,maskStart+8,0xffffffffU);
        fixCrc(corrupt);require(!decode(corrupt,c),"oversize RLE expansion");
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
        // Real UDP input and immutable native store, no CVM1 representation.
        UdpInput input("127.0.0.1",0,c,55,500);
        reg::platform::UdpSender source("127.0.0.1",input.localPort());
        auto sendFrame=[&](const Frame& value){
            std::optional<StoreResult> status;
            for(const auto& packet:fragment(value,c)){
                require(source.trySend(packet),"native input send");
                if(auto result=input.poll())status=result;
            }
            return status;
        };
        require(sendFrame(f)==StoreResult::Inserted,"native receive/store");
        auto stored=input.store().find(f.scene.key);
        require(stored&&benchmarkObservations(*stored,c).size()==1&&
            !input.store().find({8,42})&&!input.store().find({7,41}),"exact lookup or analytics");
        auto newer=f;newer.sequence=0;newer.observations[0].confidence=0.9F;
        require(sendFrame(newer)==StoreResult::Replaced,"same-key wrap sequence update");
        require(stored->observations[0].confidence==0.75F&&
            input.store().find(f.scene.key)->observations[0].confidence==0.9F,"immutable old snapshot");
        require(sendFrame(empty)==StoreResult::Inserted,"empty frame is present, not loss");
        auto taken=input.store().take(empty.scene.key);
        require(taken&&taken->scene.items.empty()&&!input.store().find(empty.scene.key),"exact take");
        // Oversized datagrams must not throw or enter the store.
        require(source.trySend(Bytes(1400,0x55)),"oversize send");
        require(!input.poll()&&input.stats().invalid==1,"oversize receive rejected");
        FrameStore tiny(c,55,1,FrameStore::ownedBytes(f)*2);
        require(tiny.insert(f)==StoreResult::Inserted&&tiny.insert(f)==StoreResult::Duplicate,
            "store duplicate");
        require(tiny.insert(empty)==StoreResult::Inserted&&tiny.evictions()==1&&
            !tiny.find(f.scene.key),"store frame limit");
        tiny.eraseEpoch(7);require(tiny.size()==0&&tiny.bytes()==0,"store epoch clear");
        FrameStore tooSmall(c,55,10,1);
        require(tooSmall.insert(f)==StoreResult::Oversize,"store byte limit");
        auto other=f;other.sessionId=56;require(tiny.insert(other)==StoreResult::Invalid,"foreign store frame");
        // Split transport: core does not wait for, or share reassembly budget
        // with, optional rasters. Verify real socket delivery in both orders.
        auto split=fragmentParts(f,c);
        require(split.core.size()==1&&split.raster.size()>2,"split packet layout");
        require(decodeFragment(split.core[0])->channel==Channel::Core&&
            decodeFragment(split.raster[0])->channel==Channel::Raster,"channel tags");
        UdpInput splitInput("127.0.0.1",0,c,55,500);
        reg::platform::UdpSender splitSender("127.0.0.1",splitInput.localPort());
        auto deliver=[&](const std::vector<Bytes>& datagrams,std::size_t count,FramePtr* accepted=nullptr){
            std::optional<StoreResult> status;
            for(std::size_t i=0;i<count;++i){
                require(splitSender.trySend(datagrams[i]),"split send");
                FramePtr ptr;auto v=splitInput.poll(&ptr);
                if(v){status=v;if(accepted)*accepted=std::move(ptr);}
            }
            return status;
        };
        // Deliberately lose the rest of the raster batch.
        deliver(split.raster,1);
        FramePtr core;
        require(deliver(split.core,split.core.size(),&core)==StoreResult::Inserted&&core&&
            !hasRaster(*core)&&benchmarkObservations(*core,c).size()==1,"raster loss blocks core");
        require(splitInput.store().take(f.scene.key)==core,"core exact take");
        // New frame: raster first. Completion alone cannot publish an empty CV frame.
        auto f2=f;f2.scene.key.frameId+=100;
        auto p2=fragmentParts(f2,c);
        require(!deliver(p2.raster,p2.raster.size())&&!splitInput.store().find(f2.scene.key),"orphan raster published");
        FramePtr joined;
        require(deliver(p2.core,p2.core.size(),&joined)==StoreResult::Inserted&&joined&&hasRaster(*joined),"early raster join");
        // New frame: core first, optional augmentation is immutable.
        auto f3=f;f3.scene.key.frameId+=101;auto p3=fragmentParts(f3,c);
        FramePtr old;
        require(deliver(p3.core,p3.core.size(),&old)==StoreResult::Inserted&&!hasRaster(*old),"immediate core");
        require(deliver(p3.raster,p3.raster.size(),&joined)==StoreResult::Augmented&&hasRaster(*joined)&&!hasRaster(*old),"late raster augmentation");
        require(encode(splitFrame(*joined).core,c)==encode(*old,c),"augmentation changed core");
        require(splitInput.stats().rasterAttached==2&&splitInput.stats().completed==3,"separate stats");
        auto parts=splitFrame(f);
        FrameStore noAux(c,55,4,1024*1024,1);
        require(noAux.insert(parts.core)==StoreResult::Inserted&&noAux.attachRaster(parts.raster)==StoreResult::Oversize&&
            noAux.find(f.scene.key)&&!hasRaster(*noAux.find(f.scene.key)),"aux budget damaged core");
        // Pre-roll cores can remain unmatched after FFmpeg stream probing.
        // Old optional memory is reclaimed without discarding core, and an
        // already accepted shared snapshot remains immutable.
        const auto budget=FrameStore::ownedBytes(f)+4096;
        FrameStore reclaim(c,55,4,1024*1024,budget);
        FramePtr oldAugmented;
        require(reclaim.insert(parts.core)==StoreResult::Inserted&&
            reclaim.attachRaster(parts.raster,&oldAugmented)==StoreResult::Augmented,"first optional snapshot");
        auto fresh=splitFrame(f2);
        require(reclaim.insert(fresh.core)==StoreResult::Inserted&&
            reclaim.attachRaster(fresh.raster)==StoreResult::Augmented,"old raster blocked newer core");
        require(reclaim.size()==2&&reclaim.evictions()==0&&reclaim.rasterEvictions()==1&&
            !hasRaster(*reclaim.find(f.scene.key))&&hasRaster(*reclaim.find(f2.scene.key))&&hasRaster(*oldAugmented),
            "raster eviction affected essential or immutable snapshots");
        require(reclaim.attachRaster(parts.raster)==StoreResult::Oversize&&
            hasRaster(*reclaim.find(f2.scene.key)),"late old raster evicted newer resource");
        auto wrongRaster=parts.raster;wrongRaster.sequence++;
        require(noAux.attachRaster(wrongRaster)==StoreResult::Invalid,"wrong sequence attached");
        require(noAux.take(f.scene.key)&&noAux.attachRaster(parts.raster)==StoreResult::Missing,"consumed frame resurrected");
        std::cout<<"VTR1 codec, CRC, RLE, native observations, bounds, reassembly and real UDP loopback PASS\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
