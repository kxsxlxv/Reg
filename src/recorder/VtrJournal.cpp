#include "recorder/VtrJournal.hpp"
#include <array>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>
namespace reg::recorder {
namespace {
using Bytes=vtr::wire::Bytes;
constexpr std::size_t headerSize=48,recordSize=16,maxCatalog=256U*1024U,footerSize=16;
constexpr std::uint64_t maxEntries=1000000,maxScanBytes=16ULL*1024*1024*1024;
void put(Bytes& b,std::uint64_t n,unsigned count){for(unsigned i=0;i<count;++i)b.push_back(static_cast<std::uint8_t>(n>>(i*8)));}
std::uint64_t get(const Bytes& b,std::size_t off,unsigned count){
    std::uint64_t n=0;for(unsigned i=0;i<count;++i)n|=std::uint64_t(b.at(off+i))<<(i*8);return n;
}
void write(std::ofstream& out,const Bytes& b){
    out.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));
    if(!out)throw std::runtime_error("VTR journal write failed");
}
Bytes read(std::ifstream& in,std::size_t n){
    Bytes b(n);in.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(n));
    if(!in)throw std::runtime_error("VTR journal truncated");return b;
}
std::uint64_t unixNs(){return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
    std::chrono::system_clock::now().time_since_epoch()).count());}
std::uint64_t receiveOffset(const vtr::Frame& f,std::chrono::steady_clock::time_point start){
    return static_cast<std::uint64_t>(std::max<std::int64_t>(0,std::chrono::duration_cast<std::chrono::nanoseconds>(f.receivedAt-start).count()));
}
}
VtrJournalWriter::VtrJournalWriter(MetadataJournalConfig config,std::string bytes,std::size_t segment,std::uint64_t total)
    :config_(std::move(config)),catalogBytes_(std::move(bytes)),catalog_(vtr::parseCatalog(catalogBytes_)),
      maxSegmentBytes_(segment),maxTotalBytes_(total){
    if(config_.targetSegmentDuration.count()<=0||config_.retention<config_.targetSegmentDuration||
       segment<headerSize+catalogBytes_.size()+recordSize+footerSize+vtr::wire::kMaxFrameBytes||
       total<segment)throw std::invalid_argument("VTR journal limits");
    std::filesystem::create_directories(config_.directory);
}
VtrJournalWriter::~VtrJournalWriter(){try{close();}catch(...){}}
void VtrJournalWriter::open(const vtr::Frame& f){
    session_=f.sessionId;epoch_=f.scene.key.streamEpoch;start_=last_=f.receivedAt;
    const auto now=unixNs();
    do{path_=config_.directory/("vtr_"+std::to_string(now)+"_"+std::to_string(session_)+"_"+std::to_string(serial_++)+".vtrj.part");}
    while(std::filesystem::exists(path_)||std::filesystem::exists(path_.parent_path()/path_.stem()));
    out_.open(path_,std::ios::binary|std::ios::trunc);
    if(!out_)throw std::runtime_error("Cannot open VTR journal");
    Bytes h{'V','T','R','J'};put(h,1,2);put(h,headerSize,2);put(h,now,8);put(h,session_,8);
    put(h,epoch_,8);put(h,catalog_.hash,8);put(h,catalogBytes_.size(),4);
    Bytes cat(catalogBytes_.begin(),catalogBytes_.end());put(h,vtr::wire::crc32c(cat),4);
    recorder::write(out_,h);recorder::write(out_,cat);currentBytes_=h.size()+cat.size();segmentRecords_=0;
}
void VtrJournalWriter::write(const vtr::Frame& f){
    if(failed_)throw std::runtime_error("VTR journal already failed");
    try{
        const auto data=vtr::wire::encode(f,catalog_);
        if(out_.is_open()&&(session_!=f.sessionId||epoch_!=f.scene.key.streamEpoch||
            f.receivedAt-start_>=config_.targetSegmentDuration||
            currentBytes_+recordSize+data.size()+footerSize>maxSegmentBytes_))close();
        if(!out_.is_open())open(f);
        Bytes h;put(h,receiveOffset(f,start_),8);put(h,data.size(),4);put(h,vtr::wire::crc32c(h),4);
        recorder::write(out_,h);recorder::write(out_,data);
        currentBytes_+=h.size()+data.size();last_=std::max(last_,f.receivedAt);++stats_.recordsWritten;++segmentRecords_;
    }catch(...){failed_=true;out_.close();throw;}
}
void VtrJournalWriter::close(){
    if(!out_.is_open())return;
    Bytes footer{'V','E','N','D'};put(footer,segmentRecords_,8);put(footer,vtr::wire::crc32c(footer),4);
    recorder::write(out_,footer);currentBytes_+=footer.size();
    out_.flush();out_.close();
    if(!out_){failed_=true;throw std::runtime_error("VTR journal finalize failed");}
    auto final=path_.parent_path()/path_.stem();
    if(std::filesystem::exists(final))throw std::runtime_error("VTR journal destination exists");
    std::filesystem::rename(path_,final);
    completed_.push_back({final,currentBytes_,last_});totalBytes_+=currentBytes_;
    ++stats_.segmentsCompleted;currentBytes_=0;prune();
}
void VtrJournalWriter::prune(){
    while(completed_.size()>1&&(totalBytes_>maxTotalBytes_||
        last_-completed_.front().end>config_.retention)){
        const auto& e=completed_.front();
        std::filesystem::remove(e.path);totalBytes_-=e.size;completed_.pop_front();++stats_.segmentsDeleted;
    }
}
void VtrReplayIndex::loadDirectory(const std::filesystem::path& directory){
    // Commit the index only after every completed segment validates.
    std::map<media::FrameKey,Entry> next;
    std::vector<std::filesystem::path> paths;
    for(const auto& e:std::filesystem::directory_iterator(directory))
        if(e.is_regular_file()&&e.path().extension()==".vtrj")paths.push_back(e.path());
    if(paths.size()>4096)throw std::runtime_error("VTR replay segment limit");
    std::sort(paths.begin(),paths.end());
    std::map<std::uint64_t,std::pair<Bytes,std::shared_ptr<const vtr::Catalog>>> catalogs;
    std::uint64_t scanned=0,count=0;
    for(const auto& path:paths){
        const auto length=std::filesystem::file_size(path);
        if(length>maxScanBytes-scanned)throw std::runtime_error("VTR replay scan limit");scanned+=length;
        std::ifstream in(path,std::ios::binary);
        auto h=read(in,headerSize);
        if(h[0]!='V'||h[1]!='T'||h[2]!='R'||h[3]!='J'||get(h,4,2)!=1||get(h,6,2)!=headerSize)
            throw std::runtime_error("VTR journal header invalid");
        auto unix=get(h,8,8),session=get(h,16,8),epoch=get(h,24,8),hash=get(h,32,8),n=get(h,40,4);
        if(!session||!epoch||!n||n>maxCatalog)throw std::runtime_error("VTR journal catalogue length");
        const auto bytes=read(in,static_cast<std::size_t>(n));
        if(vtr::wire::crc32c(bytes)!=get(h,44,4))throw std::runtime_error("VTR journal catalogue CRC");
        auto ci=catalogs.find(hash);
        if(ci==catalogs.end()){
            if(catalogs.size()>=128)throw std::runtime_error("VTR replay catalogue limit");
            auto parsed=std::make_shared<const vtr::Catalog>(vtr::parseCatalog(std::string(bytes.begin(),bytes.end()),path));
            if(parsed->hash!=hash)throw std::runtime_error("VTR journal catalogue hash");
            ci=catalogs.emplace(hash,std::make_pair(bytes,std::move(parsed))).first;
        }else if(ci->second.first!=bytes)throw std::runtime_error("VTR catalogue hash collision");
        auto cat=ci->second.second;
        std::uint64_t segmentCount=0;
        while(true){
            auto rh=read(in,recordSize);
            if(rh[0]=='V'&&rh[1]=='E'&&rh[2]=='N'&&rh[3]=='D'&&
               static_cast<std::uint64_t>(in.tellg())==length){
                if(get(rh,4,8)!=segmentCount||get(rh,12,4)!=vtr::wire::crc32c(std::span<const std::uint8_t>(rh).first(12)))
                    throw std::runtime_error("VTR journal footer invalid");
                break;
            }
            if(++count>maxEntries)throw std::runtime_error("VTR replay record limit");
            ++segmentCount;
            if(vtr::wire::crc32c(std::span<const std::uint8_t>(rh).first(12))!=get(rh,12,4))
                throw std::runtime_error("VTR record header CRC");
            auto receive=get(rh,0,8),size=get(rh,8,4);
            if(size<vtr::wire::kFrameHeader+4||size>vtr::wire::kMaxFrameBytes||
               receive>static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
                throw std::runtime_error("VTR journal record bounds");
            auto off=static_cast<std::uint64_t>(in.tellg());
            auto payload=read(in,static_cast<std::size_t>(size));auto f=vtr::wire::decode(payload,*cat);
            if(!f||f->sessionId!=session||f->scene.key.streamEpoch!=epoch)
                throw std::runtime_error("VTR journal frame invalid");
            Entry e{path,cat,off,unix,receive,session,static_cast<std::uint32_t>(size),f->sequence,
                static_cast<std::uint32_t>(get(payload,payload.size()-4,4))};
            auto parts=vtr::wire::splitFrame(*f);
            auto core=vtr::wire::encode(parts.core,*cat);
            e.coreCrc=static_cast<std::uint32_t>(get(core,core.size()-4,4));e.raster=vtr::wire::hasRaster(*f);
            auto [it,inserted]=next.try_emplace(f->scene.key,e);
            if(!inserted){
                if(it->second.session!=session||it->second.catalog->hash!=hash)
                    throw std::runtime_error("Ambiguous VTR replay FrameKey across sessions/catalogues");
                auto delta=e.sequence-it->second.sequence;
                if(delta&&delta<0x80000000U)it->second=std::move(e);
                else if(!delta){
                    if(e.coreCrc!=it->second.coreCrc||(e.raster&&it->second.raster&&e.crc!=it->second.crc))
                        throw std::runtime_error("Conflicting same-sequence VTR journal record");
                    if(e.raster&&!it->second.raster)it->second=std::move(e);
                }
            }
        }
        if(in.bad())throw std::runtime_error("VTR journal read failed");
    }
    records_.swap(next);
}
std::optional<VtrReplayRecord> VtrReplayIndex::find(media::FrameKey key) const{
    auto it=records_.find(key);if(it==records_.end())return std::nullopt;
    const auto& e=it->second;
    std::ifstream in(e.path,std::ios::binary);in.seekg(static_cast<std::streamoff>(e.offset));
    auto b=read(in,e.size);
    auto f=vtr::wire::decode(b,*e.catalog);
    if(!f||f->scene.key!=key||f->sequence!=e.sequence||f->sessionId!=e.session||
       get(b,b.size()-4,4)!=e.crc)throw std::runtime_error("VTR journal changed after indexing");
    return VtrReplayRecord{std::make_shared<const vtr::Frame>(std::move(*f)),e.catalog,e.unixNs,e.receiveNs};
}
} // namespace reg::recorder
