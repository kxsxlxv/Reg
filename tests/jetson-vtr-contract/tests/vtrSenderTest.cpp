#include "vtr/Sender.hpp"
#include "vtr/DetectionScene.hpp"
#include "vtr/ScenePrimitives.hpp"
#include "vtr/RasterPublisher.hpp"
#include <future>
#include <array>
#include "vtr/VtrUdpInput.hpp"
#include <iostream>
#include <stdexcept>
using namespace reg::vtr;
using namespace reg::vtr::wire;
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
int main(int argc,char** argv){
    try{
        if(argc!=2)return 2;
        auto catalog=readCatalog(argv[1]);
        UdpInput input("127.0.0.1",0,catalog,42,100);
        vision::vtr::Sender sender(catalog,42,"127.0.0.1",input.localPort());
        vision::DetectionEvent event;
        event.result.frame.identity.sourceKey=vision::FrameKey{8,9};
        event.result.frame.identity.sourceGeneration=1;
        event.result.frame.width=1920;event.result.frame.height=1080;
        event.detectorBeginNs=10;event.detectorEndNs=20;
        event.result.detections={{10,20,30,40,.5F,0},{50,60,70,80,.7F,1}};
        auto f=vision::vtr::detectionScene(event,catalog,42,1,1,1);
        auto local=vision::vtr::exactVectorPrimitives(f,catalog,f.scene.key,1920,1080);
        require(local&&local->size()==2&&(*local)[0].text=="NN 50%"&&
            (*local)[0].a.x==10&&(*local)[0].b.y==40,"local native geometry/label");
        require(!vision::vtr::exactVectorPrimitives(f,catalog,{8,10},1920,1080)&&
            !vision::vtr::exactVectorPrimitives(f,catalog,f.scene.key,960,540),"wrong local frame");
        auto tracked=event;tracked.motActive=true;
        tracked.tracks.push_back({event.result.detections[0],123,true});
        tracked.sot=vision::SotObservation{event.result.detections[1],false,false};
        auto multi=vision::vtr::detectionScene(tracked,catalog,42,2,1,1);
        require(multi.observations.size()==4&&multi.observations[2].id==123&&
            multi.observations[2].scope==IdScope::Persistent&&multi.observations[2].selected&&
            !multi.observations[2].detector&&multi.observations[3].weak&&
            multi.observations[3].scope==IdScope::FrameLocal,"typed published track observations");
        auto vectors=vision::vtr::exactVectorPrimitives(multi,catalog,multi.scene.key,1920,1080);
        require(vectors&&vectors->size()==4&&(*vectors)[2].outputId==30&&(*vectors)[2].text=="MOT #123"&&
            (*vectors)[3].outputId==40,"shared output order");
        require(sender.sendCore(f),"core send");
        FramePtr got;
        for(std::size_t i=0;i<fragment(f,catalog).size();++i)input.poll(&got);
        require(got&&encode(*got,catalog)==encode(f,catalog),"native core receive");
        require(got->observations.size()==2&&got->observations[1].scope==IdScope::FrameLocal,"typed observations");
        Frame raster=f;raster.observations.clear();raster.scene.items={{10,SceneRaster{1920,1080,Bytes(1920*1080,255)}}};
        require(sender.sendRaster(raster),"raster send");
        for(std::size_t i=0;i<fragment(raster,catalog,Channel::Raster).size();++i)input.poll(&got);
        require(got&&hasRaster(*got)&&got->observations.size()==2,"optional raster join");
        auto empty=f;empty.scene.key.frameId++;empty.sequence++;empty.scene.items.clear();empty.observations.clear();
        require(sender.sendCore(empty),"empty send");input.poll(&got);require(got&&got->scene.items.empty(),"empty core");
        auto foreign=f;foreign.sessionId++;require(!sender.sendCore(foreign),"foreign session");
        vision::vtr::Sender limited(catalog,42,"127.0.0.1",input.localPort(),0);
        require(!limited.sendRaster(raster)&&limited.stats.datagrams==0,"raster budget");
        require(sender.stats.coreSent==2&&sender.stats.rasterSent==1,"stats");
        bool stale=false;try{(void)vision::vtr::detectionScene(event,catalog,42,2,1,2);}catch(...){stale=true;}
        require(stale,"stale generation");
        // Use the real asynchronous worker with a portable CPU readback fixture.
        // CUDA-specific readback is a separate Jetson qualification gate.
        UdpInput aux("127.0.0.1",0,catalog,42,100);
        vision::vtr::Sender auxCore(catalog,42,"127.0.0.1",aux.localPort());
        require(auxCore.sendCore(f),"async core");aux.poll();
        std::array<std::uint32_t,4> words{vision::rawSky,vision::safeSky,vision::rawSky|vision::cannyEdge,0};
        auto map=std::make_shared<vision::SkyDebugFrame>();
        map->pixels=words.data();map->mapWidth=2;map->mapHeight=2;
        std::promise<void> entered,release;auto started=entered.get_future();auto gate=release.get_future().share();
        vision::vtr::RasterPublisher worker(catalog,42,"127.0.0.1",aux.localPort(),
            [&](const vision::SkyDebugFrame& value){
                entered.set_value();gate.wait();
                return vision::vtr::skyCoverage({value.pixels,4});
            });
        // Do not throw while the fixture reader is gated; always release it.
        bool queued=false;
        auto immutable=std::make_shared<const Frame>(f);
        for(unsigned attempt=0;attempt<100&&!queued;++attempt){
            queued=worker.trySubmit(immutable,map);
            if(!queued)std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const bool ready=queued&&started.wait_for(std::chrono::seconds(2))==std::future_status::ready;
        const auto before=worker.stats().busy;
        const bool rejected=ready&&!worker.trySubmit(immutable,map);
        // Core transmission remains independent while the reader is blocked.
        auto next=empty;next.scene.key.frameId+=1;next.sequence+=1;
        const bool coreWhileBusy=auxCore.sendCore(next);
        release.set_value();worker.stop();
        require(ready&&rejected&&coreWhileBusy,"bounded asynchronous raster worker/core independence");
        require(worker.stats().sent==1&&worker.stats().busy==before+1&&worker.stats().failed==0,"async raster stats");
        FramePtr independent;
        require(aux.poll(&independent)==StoreResult::Inserted&&independent&&independent->scene.key==next.scene.key,
            "core delivery during optional read");
        FramePtr attached;
        require(aux.poll(&attached)==StoreResult::Augmented&&attached,"async raster join");
        const auto& received=std::get<SceneRaster>(attached->scene.items.back().geometry);
        require(received.width==2&&received.height==2&&received.samples==Bytes({255,0,255,0}),
            "raw sky bits / native map resolution");
        require(encode(splitFrame(*attached).core,catalog)==encode(f,catalog),"raster mutated core");
        std::cout<<"Native VTR sender and shared scene / async raster loopback PASS\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
