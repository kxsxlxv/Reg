#pragma once
#include "vtr/VtrStore.hpp"
#include "vtr/VtrWire.hpp"
#include "recorder/MetadataJournal.hpp"
#include <map>

namespace reg::recorder {
// Self-contained journal, independent of mutable config files. One sender
// session/epoch per segment. Only completed segments have the .vtrj suffix.
class VtrJournalWriter {
public:
    VtrJournalWriter(MetadataJournalConfig config,std::string catalogBytes,
                     std::size_t maxSegmentBytes=64U*1024U*1024U,
                     std::uint64_t maxTotalBytes=1024ULL*1024ULL*1024ULL);
    ~VtrJournalWriter();
    void write(const vtr::Frame& frame);
    void close();
    const MetadataJournalStats& stats() const noexcept{return stats_;}
private:
    struct Completed {std::filesystem::path path;std::uint64_t size;std::chrono::steady_clock::time_point end;};
    MetadataJournalConfig config_;
    std::string catalogBytes_;
    vtr::Catalog catalog_;
    std::size_t maxSegmentBytes_,currentBytes_{};
    std::uint64_t maxTotalBytes_,totalBytes_{},session_{},epoch_{},serial_{};
    std::chrono::steady_clock::time_point start_{},last_{};
    std::filesystem::path path_;
    std::ofstream out_;
    std::deque<Completed> completed_;
    MetadataJournalStats stats_{};
    bool failed_{};
    std::uint64_t segmentRecords_{};
    void open(const vtr::Frame&);
    void prune();
};
// Lazy disk index: one entry per exact FrameKey, bounded record count.
// During indexing one payload is validated at a time; no decoded raster cache.
struct VtrReplayRecord {
    vtr::FramePtr frame;
    std::shared_ptr<const vtr::Catalog> catalog;
    std::uint64_t segmentUnixNs{},receiveOffsetNs{};
};
class VtrReplayIndex {
public:
    void loadDirectory(const std::filesystem::path&);
    std::optional<VtrReplayRecord> find(media::FrameKey) const;
    std::size_t size() const noexcept{return records_.size();}
private:
    struct Entry {
        std::filesystem::path path;
        std::shared_ptr<const vtr::Catalog> catalog;
        std::uint64_t offset{},unixNs{},receiveNs{},session{};
        std::uint32_t size{},sequence{},crc{},coreCrc{};
        bool raster{};
    };
    std::map<media::FrameKey,Entry> records_;
};
} // namespace reg::recorder
