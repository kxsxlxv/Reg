#pragma once

#include <cstdint>
#include <optional>

namespace reg::recorder {

// Evaluate source-owned counters, not observation/UI availability. During
// capture the writers may lag; completeness can only be checked after drain.
template<class RecorderStats, class ArchiveStats>
bool benchmarkCaptureFailed(const RecorderStats& recorder,
                            const ArchiveStats& archive,
                            std::optional<std::uint64_t> finalDemuxPackets = {}) noexcept {
    if (recorder.failed || recorder.failures || recorder.packetsDroppedQueueFull ||
        recorder.packetsWaitingForKeyframe || archive.failed ||
        archive.dropped || archive.fileErrors)
        return true;
    if (!finalDemuxPackets) return false;
    const auto expected = *finalDemuxPackets;
    return expected == 0 || !archive.stopped ||
           recorder.packetsAccepted != expected || recorder.packetsWritten != expected ||
           archive.accepted != expected || archive.written != expected;
}

} // namespace reg::recorder
