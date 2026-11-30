#include "recorder/VtrJournal.hpp"
#include "recorder/BlackboxRecorder.hpp"
#include <iostream>
#include <stdexcept>
using namespace reg;
using namespace std::chrono_literals;
void require(bool v,const char* s){if(!v)throw std::runtime_error(s);}
int main(int argc,char** argv){
    if(argc!=2)return 2;
    const auto now=std::chrono::steady_clock::now();
    auto dir=std::filesystem::temp_directory_path()/("vtrj_"+std::to_string(now.time_since_epoch().count()));
    try{
        auto bytes=vtr::readCatalogBytes(argv[1]);auto c=vtr::parseCatalog(bytes);
        auto box=std::find_if(c.outputs.begin(),c.outputs.end(),[](auto& o){return o.geometry=="bbox"&&o.benchmark=="bbox_iou";});
        auto mask=std::find_if(c.outputs.begin(),c.outputs.end(),[](auto& o){return o.geometry=="mask";});
        require(box!=c.outputs.end()&&mask!=c.outputs.end(),"fixture catalogue");
        vtr::Frame f;f.sessionId=9;f.sequence=0xffffffffU;f.receivedAt=now;
        f.scene={{7,42},c.hash,1920,1080,{{box->id,vtr::SceneBox{{10,20},{100,200},"airplane"}},
            {mask->id,vtr::SceneRaster{1920,1080,std::vector<std::uint8_t>(1920*1080,255)}}}};
        f.observations={{0,123,4,vtr::IdScope::Persistent,vtr::Lifecycle::Confirmed,vtr::GeometryState::Observed,true,false,false,.8F}};
        recorder::VtrJournalWriter w({dir,50ms,2s},bytes);
        w.write(f);f.sequence=0;f.receivedAt=now+20ms;f.observations[0].confidence=.9F;
        w.write(vtr::wire::splitFrame(f).core);w.write(f);
        const auto expected=vtr::wire::encode(f,c);
        recorder::VtrReplayIndex index;index.loadDirectory(dir);require(index.size()==0,"active segment exposed");
        auto empty=f;empty.scene.key.frameId++;empty.scene.items.clear();empty.observations.clear();
        empty.receivedAt=now+80ms;w.write(empty);w.close();
        require(w.stats().recordsWritten==4&&w.stats().segmentsCompleted==2,"rotation");
        index.loadDirectory(dir);require(index.size()==2&&!index.find({8,42}),"exact index");
        auto record=index.find({7,42});require(record&&record->receiveOffsetNs==20000000&&
            vtr::wire::encode(*record->frame,*record->catalog)==expected,"lossless replay and sequence wrap");
        require(index.find({7,43})->frame->scene.items.empty(),"empty vs missing");
        auto path=std::filesystem::path{};
        for(const auto& e:std::filesystem::directory_iterator(dir))if(e.path().extension()==".vtrj"){path=e.path();break;}
        std::filesystem::resize_file(path,std::filesystem::file_size(path)-1);
        bool failed=false;try{index.loadDirectory(dir);}catch(const std::exception&){failed=true;}
        require(failed&&index.size()==2,"corrupt segment atomic rejection");
        // Exercise actual asynchronous blackbox queue, including byte limit.
        const auto workerDir=dir/"worker";
        recorder::BlackboxRecorderConfig config;
        config.writer.directory=workerDir;config.metadataJournal.directory=workerDir;
        config.vtrCatalogBytes=bytes;config.vtrQueueBytes=vtr::FrameStore::ownedBytes(f);
        {
            recorder::BlackboxRecorder recorder(config);
            require(recorder.submitVtr(std::make_shared<const vtr::Frame>(f)),"worker enqueue");
            auto huge=f;std::get<vtr::SceneRaster>(huge.scene.items[1].geometry).samples.reserve(4U*1024U*1024U);
            require(!recorder.submitVtr(std::make_shared<const vtr::Frame>(std::move(huge))),"worker byte limit");
            recorder.stop();auto stats=recorder.stats();
            require(!stats.failed&&stats.metadataWritten==1&&stats.metadataDroppedQueueFull==1&&stats.vtrPendingBytes==0,"worker drain");
        }
        recorder::VtrReplayIndex worker;worker.loadDirectory(workerDir);
        require(worker.size()==1&&vtr::wire::encode(*worker.find(f.scene.key)->frame,c)==expected,"worker replay");
        std::filesystem::remove_all(dir);std::cout<<"VTR journal: PASS\n";return 0;
    }catch(const std::exception& e){std::filesystem::remove_all(dir);std::cerr<<e.what()<<'\n';return 1;}
}
