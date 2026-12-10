#include "recorder/RecorderStartup.hpp"
#include "recorder/BenchmarkCaptureHealth.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct Recorder {
    bool failed{};
    std::uint64_t failures{}, packetsDroppedQueueFull{}, packetsWaitingForKeyframe{},
                  packetsAccepted{}, packetsWritten{};
};
struct Archive {
    bool failed{}, stopped{};
    std::uint64_t dropped{}, fileErrors{}, accepted{}, written{};
};
void startup() {
    std::exception_ptr failure;
    int attempts=0;
    const auto factory=[&]() -> std::unique_ptr<int> {
        ++attempts;
        throw std::filesystem::filesystem_error(
            "test startup", std::make_error_code(std::errc::permission_denied));
    };
    using reg::recorder::startRecorder;
    require(!startRecorder(false,false,factory,failure) && !failure && attempts==0,
            "disabled recorder must not be constructed");
    require(!startRecorder(true,false,factory,failure) && failure && attempts==1,
            "live failure must be recoverable and observable");
    auto success=startRecorder(true,false,[]{return std::make_unique<int>(42);},failure);
    require(success && *success==42 && !failure,"new run can construct recorder");
    bool threw=false;
    try { (void)startRecorder(true,true,factory,failure); }
    catch (const std::filesystem::filesystem_error&) { threw=true; }
    require(threw && attempts==2,"benchmark startup must fail closed");
}
void benchmark() {
    using reg::recorder::benchmarkCaptureFailed;
    Recorder recorder{.packetsAccepted=5,.packetsWritten=4};
    Archive archive{.accepted=5,.written=4};
    require(!benchmarkCaptureFailed(recorder,archive),"live writer lag is not failure");
    require(benchmarkCaptureFailed(recorder,archive,5),"undrained final counts fail");
    recorder.packetsWritten=5;archive.written=5;archive.stopped=true;
    require(!benchmarkCaptureFailed(recorder,archive,5),"complete final local capture");
    archive.fileErrors=1;
    require(benchmarkCaptureFailed(recorder,archive,5),"final manifest failure");
    archive.fileErrors=0;recorder.failures=1;
    require(benchmarkCaptureFailed(recorder,archive),"recorder failure before observer");
    recorder.failures=0;recorder.packetsDroppedQueueFull=1;
    require(benchmarkCaptureFailed(recorder,archive,5),"queue drop");
    recorder.packetsDroppedQueueFull=0;recorder.packetsWaitingForKeyframe=1;
    require(benchmarkCaptureFailed(recorder,archive,5),"initial keyframe loss");
    recorder.packetsWaitingForKeyframe=0;archive.dropped=1;
    require(benchmarkCaptureFailed(recorder,archive),"archive drop");
    archive.dropped=0;
    require(benchmarkCaptureFailed(recorder,archive,6),"missing submitted demux packet");
    require(benchmarkCaptureFailed(Recorder{},Archive{.stopped=true},0),"empty run cannot pass");
}
}
int main() {
    try { startup(); benchmark(); std::cout << "recorder_health_tests: PASS\n"; }
    catch(const std::exception& e){std::cerr << e.what() << '\n';return 1;}
}
