// Real RTSP/RTP UDP -> production FFmpeg Vulkan decoder -> VTR exact sync
// -> GT join -> Blackbox MKV/VTRJ -> production file decoder + replay index.
// No window or Jetson required; no software decode fallback.
#include "media/RtspDecoder.hpp"
#include "media/FfmpegError.hpp"
#include "recorder/BlackboxRecorder.hpp"
#include "video/FrameSynchronizer.hpp"
#include "vtr/VtrUdpInput.hpp"
#include "telemetry/GtRangeHistory.hpp"
extern "C" {
#include <libavutil/hwcontext.h>
}
#include <nlohmann/json.hpp>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

using namespace reg;
using namespace std::chrono_literals;
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
constexpr std::uint64_t Epoch=0x123456789ABCDEF,Session=42,First=121,Last=360;
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
struct Temp {
    fs::path dir=fs::temp_directory_path()/("reg-vtr-rtsp-"+std::to_string(Clock::now().time_since_epoch().count()));
    Temp(){fs::create_directories(dir);}
    ~Temp(){std::error_code ec;fs::remove_all(dir,ec);}
};
struct Hw {
    AVBufferRef* ref{};
    ~Hw(){av_buffer_unref(&ref);}
};
double percentile(std::vector<double> v,double p){
    if(v.empty())return 0;
    std::sort(v.begin(),v.end());
    return v[static_cast<std::size_t>(p*static_cast<double>(v.size()-1))];
}
int main(int argc,char** argv){
    try{
        if(argc!=5)return 2;
        const auto evidence=fs::path(argv[4]);
        const auto bytes=vtr::readCatalogBytes(argv[3]);const auto catalog=vtr::parseCatalog(bytes);
        Temp temp;
        Hw hw;
        media::checkFfmpeg(av_hwdevice_ctx_create(&hw.ref,AV_HWDEVICE_TYPE_VULKAN,nullptr,nullptr,0),"create headless FFmpeg Vulkan device");
        recorder::BlackboxRecorderConfig rc;rc.writer.directory=temp.dir/"video";rc.metadataJournal.directory=temp.dir/"vtr";
        rc.writer.targetSegmentDuration=2s;rc.metadataJournal.targetSegmentDuration=2s;rc.vtrCatalogBytes=bytes;
        recorder::BlackboxRecorder recorder(rc);
        vtr::UdpInput input("127.0.0.1",static_cast<std::uint16_t>(std::stoul(argv[2])),catalog,Session,5);
        video::OverlayFrameBuffer frames(150ms,48);
        video::FrameSynchronizer sync(frames,input.store());
        telemetry::GtRangeHistory history;
        std::mutex historyMutex;
        std::atomic_bool recording{false},receiveFailed{false},recordFailed{false};
        std::jthread receive([&](std::stop_token stop){
            try{
                while(!stop.stop_requested()){
                    vtr::FramePtr accepted;
                    auto result=input.poll(&accepted);
                    if(!accepted)continue;
                    if(recording&&!recorder.submitVtr(accepted))recordFailed=true;
                    if(result==vtr::StoreResult::Augmented)continue;
                    std::scoped_lock lock(historyMutex);
                    history.observeVtr(*accepted,catalog);
                }
            }catch(const std::exception& e){std::cerr<<"receiver: "<<e.what()<<'\n';receiveFailed=true;}
        });
        std::set<std::uint64_t> decoded,decided;
        std::map<std::uint64_t,bool> rasterSeen;
        std::size_t matched=0,missing=0,empty=0,rasterMissing=0,rasterPresent=0,bufferPeak=0,bufferEvictions=0;
        std::vector<double> latency;
        Clock::time_point tFirst{},tLast{};
        auto drain=[&]{
            while(true){
                const auto now=Clock::now();
                auto decision=sync.next(now);
                if(decision.type==video::SyncDecisionType::None)break;
                auto key=decision.frame?decision.frame->buffered.key:*decision.droppedKey;
                if(key.frameId<First||key.frameId>Last)continue;
                check(key.streamEpoch==Epoch&&decided.insert(key.frameId).second,"duplicate/wrong epoch sync decision");
                if(decision.type==video::SyncDecisionType::DropMissingMetadata){
                    check(key.frameId%17==0,"unexpected missing essential VTR");++missing;continue;
                }
                check(key.frameId%17!=0,"dropped core was matched");
                const auto& pair=*decision.frame;
                check(pair.vtrFrame&&!pair.metadata&&pair.buffered.video&&pair.buffered.video->identity()->key==key&&
                    pair.vtrFrame->scene.key==key,"exact native pairing");
                check(pair.buffered.video->gt().source.key==key,"GT pairing");
                const auto count=vtr::benchmarkObservations(*pair.vtrFrame,catalog).size();
                check(count==(key.frameId%13?1U:0U),"empty CV vs nonempty mismatch");
                if(!count)++empty;
                const bool raster=vtr::wire::hasRaster(*pair.vtrFrame);
                rasterSeen.emplace(key.frameId,raster);
                if(raster){
                    check(key.frameId%11!=0,"partial raster published");
                    const auto it=std::find_if(pair.vtrFrame->scene.items.begin(),pair.vtrFrame->scene.items.end(),
                        [](const auto& item){return std::holds_alternative<vtr::SceneRaster>(item.geometry);});
                    const auto& mask=std::get<vtr::SceneRaster>(it->geometry);
                    check(mask.width==1920&&mask.height==1080&&mask.samples[0]==255&&mask.samples[1920]==0&&mask.samples.back()==0,
                        "full resolution raster corrupt");
                    ++rasterPresent;
                }else{++rasterMissing;}
                latency.push_back(std::chrono::duration<double,std::milli>(now-pair.buffered.decodedAt).count());
                ++matched;
            }
        };
        media::RtspDecoder decoder(hw.ref,{.url=argv[1],.extraHwFrames=48});
        decoder.run({
            .onStreamOpened=[&](media::VideoStreamDescriptorPtr descriptor){recorder.configure(std::move(descriptor));recording=true;},
            .onCompressedPacket=[&](media::CompressedVideoPacketPtr packet){if(!recorder.submit(std::move(packet)))recordFailed=true;},
            .onFrame=[&](video::VideoFramePtr frame){
                check(!receiveFailed,"VTR receiver failed");
                check(frame->avFrame()->format==AV_PIX_FMT_VULKAN&&frame->width()==1920&&frame->height()==1080,
                    "not Vulkan FullHD");
                auto identity=frame->identity();check(identity&&identity->key.streamEpoch==Epoch,"missing RGF1");
                const auto id=identity->key.frameId;
                check(frame->gt().status==media::GtStatus::Ready&&frame->gt().source.key==identity->key&&
                    frame->gt().objects.size()==1&&frame->gt().objects[0].rangeM==1000.0-static_cast<double>(id)/2,
                    "KGT1 identity/range mismatch");
                {
                    std::scoped_lock lock(historyMutex);history.observeGt(frame->gt(),frame->decodedAt());
                }
                if(id>=First&&id<=Last){
                    check(decoded.insert(id).second,"duplicate decoded key");
                    if(tFirst==Clock::time_point{})tFirst=Clock::now();
                    tLast=Clock::now();
                }
                drain();
                if(frames.push(std::move(frame))==video::OverlayPushResult::EvictedOldest)++bufferEvictions;
                bufferPeak=std::max(bufferPeak,frames.size());
                if(id>=Last+20)decoder.requestStop();
            }
        });
        receive.request_stop();receive.join();recording=false;
        recorder.stop();
        check(!receiveFailed&&!recordFailed&&!recorder.stats().failed,"record/receive failure");
        // Finish only genuinely due buffered video frames. Do not fast-forward
        // source time or allow arbitrary FrameKey substitution.
        std::this_thread::sleep_for(160ms);drain();
        frames.clear();
        check(decoded.size()==Last-First+1&&decided.size()==decoded.size(),"FullHD60 decoded/decision count");
        std::size_t expectedMissing=0,expectedEmpty=0,expectedRaster=0;
        for(auto id=First;id<=Last;++id){
            if(id%17==0)++expectedMissing;
            else{
                if(id%13==0)++expectedEmpty;
                if(id%11!=0)++expectedRaster;
            }
        }
        check(missing==expectedMissing&&matched+missing==decoded.size()&&empty==expectedEmpty,"essential frame accounting");
        const auto liveStats=input.stats();
        std::cout<<"live core matched="<<matched<<" missing="<<missing<<" raster="<<rasterPresent<<"/"<<expectedRaster
            <<" complete="<<liveStats.rasterCompleted<<" attached="<<liveStats.rasterAttached
            <<" expired="<<liveStats.rasterExpired<<" evicted="<<liveStats.rasterEvicted
            <<" rejected="<<liveStats.rasterRejected<<"\n";
        check(rasterPresent>=expectedRaster*9/10,"unexpected optional raster loss >10%");
        check(bufferEvictions==0,"overlay buffer evicted frames");
        const auto fps=static_cast<double>(decoded.size()-1)/std::chrono::duration<double>(tLast-tFirst).count();
        check(fps>=50&&fps<=75,"FullHD60 sustained decode cadence outside [50,75]");
        std::size_t analyticsMatches=0;
        {
            std::scoped_lock lock(historyMutex);
            for(const auto& track:history.snapshot(Clock::now()))for(const auto& hit:track.matches)
                if(hit.frame.frameId>=First&&hit.frame.frameId<=Last){
                    check(hit.vtrStyle&&hit.vtrStyle->outputId==1&&hit.iou>.999,"GT native output or IoU");
                    ++analyticsMatches;
                }
        }
        check(analyticsMatches==matched-empty,"GT match count");
        auto stats=recorder.stats();
        check(stats.packetsWritten>0&&stats.metadataWritten>0&&stats.packetsDroppedQueueFull==0&&stats.metadataDroppedQueueFull==0,
            "recorder drops");
        recorder::VtrReplayIndex index;index.loadDirectory(temp.dir/"vtr");
        std::size_t replayMatches=0,replayFrames=0;
        std::set<std::uint64_t> replayKeys;
        for(const auto& entry:fs::directory_iterator(temp.dir/"video")){
            if(entry.path().extension()!=".mkv")continue;
            media::RtspDecoder replay(hw.ref,{.url=entry.path().string(),.inputKind=media::VideoInputKind::File,.extraHwFrames=16});
            replay.run([&](video::VideoFramePtr frame){
                auto id=frame->identity();
                check(id&&id->key.streamEpoch==Epoch,"recorded MKV lost RGF1");
                if(id->key.frameId<First||id->key.frameId>Last)return;
                check(replayKeys.insert(id->key.frameId).second,"duplicate replay frame");
                check(frame->gt().status==media::GtStatus::Ready&&frame->gt().source.key==id->key,"recorded MKV lost KGT1");
                ++replayFrames;
                auto record=index.find(id->key);
                if(id->key.frameId%17==0){check(!record,"replay invented missing core");return;}
                check(record&&record->frame->scene.key==id->key&&record->catalog->hash==catalog.hash,"replay exact metadata");
                if(rasterSeen.at(id->key.frameId))check(vtr::wire::hasRaster(*record->frame),"recording lost displayed mask");
                ++replayMatches;
            });
        }
        check(replayFrames==decoded.size()&&replayMatches==matched,"MKV/VTRJ replay count");
        const auto rs=input.stats();
        nlohmann::json result={
            {"test","FullHD60 RTSP/RTP UDP + Vulkan decode + VTR + KGT1 + MKV/VTRJ replay"},
            {"source_fps",60},{"width",1920},{"height",1080},{"sample_frames",decoded.size()},
            {"decode_fps",fps},{"matched_core",matched},{"intentional_core_loss",missing},{"empty_core",empty},
            {"raster_present",rasterPresent},{"raster_missing",rasterMissing},{"expected_raster_present",expectedRaster},
            {"gt_matches",analyticsMatches},{"overlay_buffer_peak",bufferPeak},{"overlay_evictions",bufferEvictions},
            {"decoded_to_due_p50_ms",percentile(latency,.5)},{"decoded_to_due_p95_ms",percentile(latency,.95)},
            {"decoded_to_due_p99_ms",percentile(latency,.99)},
            {"receiver_core_complete",rs.completed},{"receiver_raster_complete",rs.rasterCompleted},
            {"receiver_raster_expired",rs.rasterExpired},{"receiver_raster_evicted",rs.rasterEvicted},
            {"receiver_raster_rejected",rs.rasterRejected},{"recorder_video_packets",stats.packetsWritten},
            {"recorder_metadata_records",stats.metadataWritten},{"replayed_video_frames",replayFrames},{"replay_matches",replayMatches},
            {"physical_swapchain",false},{"gpu_compositor_benchmarked",false}};
        std::ofstream out(evidence);out<<result.dump(2)<<'\n';out.close();check(bool(out),"write evidence");
        std::cout<<result.dump(2)<<'\n';return 0;
    }catch(const std::exception& e){std::cerr<<"VTR RTSP integration: "<<e.what()<<'\n';return 1;}
}
