#include "app/CommandLine.hpp"
#include "app/ReconnectDelay.hpp"
#include <limits>

#include <cassert>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
reg::app::CommandLineOptions parse(std::vector<std::string> inputs) {
    std::vector<char*> args;
    for (auto& item : inputs) args.push_back(item.data());
    return reg::app::parseCommandLine(
        static_cast<int>(args.size()), args.data());
}
bool fails(std::vector<std::string> inputs) {
    try {
        static_cast<void>(parse(std::move(inputs)));
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}
}

int main() {
    constexpr auto maxInt=std::numeric_limits<int>::max();
    static_assert(reg::app::nextReconnectDelay(5, 100)==10);
    static_assert(reg::app::nextReconnectDelay(maxInt/2, maxInt)==maxInt-1);
    static_assert(reg::app::nextReconnectDelay(maxInt/2+1, maxInt)==maxInt);
    static_assert(reg::app::nextReconnectDelay(maxInt, maxInt)==maxInt);
    const auto huge = parse({"probe","--url","rtsp://localhost",
        "--record-retention-sec",std::to_string(maxInt),
        "--record-segment-ms",std::to_string(maxInt)});
    assert(huge.recordRetentionSeconds==maxInt);
    assert(fails({"probe","--url","rtsp://localhost",
        "--record-retention-sec","1","--record-segment-ms","1001"}));
    const auto defaults = parse({"probe", "--url", "rtsp://localhost/stream"});
    assert(defaults.gtCapturePolicy == reg::app::GtCapturePolicy::Live);
    assert(defaults.rawDisplay == 0);
    assert(defaults.overlayDisplay == 0);
    assert(defaults.telemetryDisplay == 0);
    assert(defaults.reservedDisplay == 0);
    assert(defaults.netImguiEnabled);
    assert(defaults.netImguiPort == 8888);
    assert(!defaults.diagnosticApiEnabled);
    assert(defaults.diagnosticApiPort == 8765);
    assert(defaults.vtrSession==42);
    const auto vtr=parse({"probe","--url","rtsp://localhost/stream","--vtr-session","42",
        "--vtr-catalog","catalog.toml","--disable-recorder"});
    assert(vtr.vtrSession==42&&vtr.vtrCatalog=="catalog.toml"&&!vtr.recorderEnabled);
    assert(parse({"probe","--url","rtsp://localhost/stream","--vtr-session","42"}).recorderEnabled);
    assert(fails({"probe","--url","rtsp://localhost/stream","--vtr-session","0","--disable-recorder"}));
    assert(fails({"probe","--url","rtsp://localhost/stream","--vtr-session","-1","--disable-recorder"}));

    const auto selected = parse({"probe", "--url", "rtsp://localhost/stream",
        "--raw-display", "3", "--overlay-display", "2",
        "--telemetry-display", "1", "--reserved-display", "4",
        "--netimgui-port", "9999",
        "--disable-netimgui", "--enable-diagnostic-api",
        "--diagnostic-api-port", "9711"});
    assert(selected.rawDisplay == 3);
    assert(selected.overlayDisplay == 2);
    assert(selected.telemetryDisplay == 1);
    assert(selected.reservedDisplay == 4);
    assert(selected.netImguiPort == 9999);
    assert(!selected.netImguiEnabled);
    assert(selected.diagnosticApiEnabled);
    assert(selected.diagnosticApiPort == 9711);

    const auto benchmark=parse({"probe","--url","rtsp://localhost/stream",
        "--gt-capture-policy","benchmark"});
    assert(benchmark.gtCapturePolicy==reg::app::GtCapturePolicy::Benchmark &&
           benchmark.recorderEnabled);
    assert(fails({"probe","--url","rtsp://localhost/stream",
                  "--gt-capture-policy","benchmark","--disable-recorder"}));
    assert(fails({"probe","--url","rtsp://localhost/stream",
                  "--gt-capture-policy","invalid"}));

    const auto portOnly = parse({"probe", "--url", "rtsp://localhost/stream",
        "--diagnostic-api-port", "9911"});
    assert(!portOnly.diagnosticApiEnabled && portOnly.diagnosticApiPort == 9911);

    assert(fails({"probe", "--url", "rtsp://localhost", "--raw-display", "17"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--reserved-display", "-1"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--reserved-display", "17"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--reserved-display"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--raw-display", "-1"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--netimgui-port", "0"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--netimgui-port", "65536"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--diagnostic-api-port", "0"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--diagnostic-api-port", "65536"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--diagnostic-api-port", "-1"}));
    assert(fails({"probe", "--url", "rtsp://localhost", "--diagnostic-api-port"}));
}
