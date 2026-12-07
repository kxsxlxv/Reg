#pragma once
#include <cstdint>
namespace reg::telemetry {
// Link health is independent of presentation. Empty but accepted VTR frames
// are valid signal; rejected/foreign datagrams must not update lastAcceptedNs.
inline constexpr bool cvSignalPresent(bool receiverActive,std::int64_t lastAcceptedNs,
                                      std::uint64_t ageMs,std::uint64_t staleAfterMs) noexcept {
    return receiverActive&&lastAcceptedNs>0&&ageMs<=staleAfterMs;
}
} // namespace reg::telemetry
