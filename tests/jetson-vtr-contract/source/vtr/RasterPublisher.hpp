#pragma once
#include "vtr/Sender.hpp"
#include "video/skyDebug.hpp"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <span>

namespace vision::vtr {
inline constexpr std::size_t maxSkyPixels=320U*320U;
inline std::vector<std::uint8_t> skyCoverage(std::span<const std::uint32_t> words){
    if(words.size()>maxSkyPixels)throw std::invalid_argument("sky map capacity");
    std::vector<std::uint8_t> result(words.size());
    std::transform(words.begin(),words.end(),result.begin(),
        [](auto value){return static_cast<std::uint8_t>((value&rawSky)?255:0);});
    return result;
}
inline reg::vtr::Frame skyRasterFrame(const reg::vtr::Frame& core,const SkyDebugFrame& map,
    std::uint16_t output,std::vector<std::uint8_t> pixels){
    if(map.mapWidth<=0||map.mapHeight<=0||map.mapWidth>320||map.mapHeight>320||
       pixels.size()!=static_cast<std::size_t>(map.mapWidth)*map.mapHeight)
        throw std::invalid_argument("invalid sky map dimensions");
    reg::vtr::Frame f;
    f.sessionId=core.sessionId;f.sequence=core.sequence;
    f.cvBeginNs=core.cvBeginNs;f.cvEndNs=core.cvEndNs;
    f.scene.key=core.scene.key;f.scene.catalogHash=core.scene.catalogHash;
    f.scene.width=core.scene.width;f.scene.height=core.scene.height;
    f.scene.items.push_back({output,reg::vtr::SceneRaster{
        static_cast<std::uint32_t>(map.mapWidth),static_cast<std::uint32_t>(map.mapHeight),std::move(pixels)}});
    return f;
}
// One in-flight optional resource, NO pending backlog. Owns the immutable
// debug snapshot until readback completes. Separate UDP socket/worker so
// optional serialization and transmission do not block core publication.
// Reader is called only on this worker; no device work occurs in submit().
class RasterPublisher {
public:
    using Reader=std::function<std::vector<std::uint8_t>(const SkyDebugFrame&)>;
    struct Stats {std::uint64_t accepted{},busy{},missing{},sent{},failed{},readNs{};};
    RasterPublisher(reg::vtr::Catalog catalog,std::uint64_t session,std::string_view host,
        std::uint16_t port,Reader reader)
        :sender_(std::move(catalog),session,host,port),reader_(std::move(reader)),session_(session){
        const auto& outputs=sender_.catalog().outputs;
        const auto it=std::find_if(outputs.begin(),outputs.end(),[](const auto& o){
            return o.key=="sky_mask"&&o.geometry=="mask";});
        if(it==outputs.end()||!reader_)throw std::invalid_argument("missing sky_mask catalogue output/reader");
        output_=it->id;
        thread_=std::thread([this]{run();});
    }
    ~RasterPublisher(){stop();}
    RasterPublisher(const RasterPublisher&)=delete;
    RasterPublisher& operator=(const RasterPublisher&)=delete;
    bool trySubmit(std::shared_ptr<const reg::vtr::Frame> core,
                   std::shared_ptr<const SkyDebugFrame> map) noexcept{
        if(!core||core->sessionId!=session_||!map||!map->pixels||
           map->mapWidth<=0||map->mapHeight<=0||map->mapWidth>320||map->mapHeight>320){
            ++missing_;return false;
        }
        std::unique_lock lock(mutex_,std::try_to_lock);
        if(!lock.owns_lock()||busyFlag_||stopping_){++busy_;return false;}
        job_={std::move(core),std::move(map)};busyFlag_=true;++accepted_;
        lock.unlock();cv_.notify_one();return true;
    }
    void stop() noexcept{
        {std::scoped_lock lock(mutex_);stopping_=true;}
        cv_.notify_one();
        if(thread_.joinable())thread_.join();
    }
    Stats stats()const noexcept{
        return {accepted_.load(),busy_.load(),missing_.load(),sent_.load(),failed_.load(),readNs_.load()};
    }
private:
    struct Job{std::shared_ptr<const reg::vtr::Frame> core;std::shared_ptr<const SkyDebugFrame> map;};
    void run() noexcept{
        while(true){
            Job job;
            {
                std::unique_lock lock(mutex_);cv_.wait(lock,[&]{return stopping_||job_.core;});
                if(!job_.core)return;
                job=std::move(job_);
            }
            try{
                const auto begin=std::chrono::steady_clock::now();
                auto pixels=reader_(*job.map);
                readNs_.fetch_add(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now()-begin).count()));
                auto frame=skyRasterFrame(*job.core,*job.map,output_,std::move(pixels));
                // No GPU lifetime is retained during optional UDP transmission.
                job.map.reset();
                if(sender_.sendRaster(frame))++sent_;else ++failed_;
            }catch(...){++failed_;}
            job={};
            {std::scoped_lock lock(mutex_);busyFlag_=false;}
        }
    }
    Sender sender_;Reader reader_;std::uint64_t session_;std::uint16_t output_{};
    std::mutex mutex_;std::condition_variable cv_;Job job_;bool busyFlag_{},stopping_{};
    std::atomic_uint64_t accepted_{},busy_{},missing_{},sent_{},failed_{},readNs_{};
    std::thread thread_;
};
}
