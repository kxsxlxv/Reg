#include "vtr/Sender.hpp"
#include "vtr/DetectionScene.hpp"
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
        std::cout<<"Native VTR sender loopback PASS\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
