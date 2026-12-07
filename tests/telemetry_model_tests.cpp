#include "telemetry/TelemetryModel.hpp"
#include "telemetry/CvSignal.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace std::chrono_literals;

void require(
    bool condition,
    std::string_view message) {
    if (!condition) {
        throw std::runtime_error(
            std::string(message));
    }
}

void samplesAreRateLimitedAndPruned() {
    reg::telemetry::TelemetryModel model(
        1s,
        250ms,
        16);

    const auto t0 =
        std::chrono::steady_clock::time_point{10s};

    reg::telemetry::Counters counters{};
    counters.decodedFrames = 1;
    model.updateCounters(counters, t0);

    counters.decodedFrames = 2;
    model.updateCounters(
        counters,
        t0 + 100ms);

    counters.decodedFrames = 3;
    model.updateCounters(
        counters,
        t0 + 250ms);

    auto snapshot = model.snapshot();
    require(
        snapshot.samples.size() == 2,
        "telemetry sampling interval was not enforced");
    require(
        snapshot.counters.decodedFrames == 3,
        "latest counters were not retained");

    counters.decodedFrames = 4;
    model.updateCounters(
        counters,
        t0 + 1500ms);

    snapshot = model.snapshot();
    require(
        snapshot.samples.size() == 1,
        "expired telemetry samples were not pruned");
}

void eventLogIsBoundedAndTimePruned() {
    reg::telemetry::TelemetryModel model(
        1s,
        250ms,
        2);

    const auto t0 =
        std::chrono::steady_clock::time_point{20s};

    model.log(
        reg::telemetry::Severity::Info,
        "one",
        t0);
    model.log(
        reg::telemetry::Severity::Warning,
        "two",
        t0 + 10ms);
    model.log(
        reg::telemetry::Severity::Error,
        "three",
        t0 + 20ms);

    auto snapshot = model.snapshot();
    require(
        snapshot.events.size() == 2,
        "event capacity was not enforced");
    require(
        snapshot.events.front().message == "two",
        "oldest event was not evicted");

    model.updateCounters(
        {},
        t0 + 2s);

    snapshot = model.snapshot();
    require(
        snapshot.events.empty(),
        "expired events were not pruned");
}

void expectedRtspStartupWaitsAreInformational() {
    reg::telemetry::TelemetryModel model;

    const auto t0 =
        std::chrono::steady_clock::time_point{30s};

    model.log(
        reg::telemetry::Severity::Warning,
        "NO SIGNAL: decoded video is not arriving",
        t0);
    model.log(
        reg::telemetry::Severity::Warning,
        "RTSP session failed: avformat_open_input failed: Server returned 404 Not Found (-875574520)",
        t0 + 1ms);
    model.log(
        reg::telemetry::Severity::Warning,
        "RTSP session failed: av_read_frame failed: End of file (-541478725)",
        t0 + 2ms);

    auto snapshot = model.snapshot();
    require(
        snapshot.events.size() == 3,
        "startup wait events were not retained");
    require(
        snapshot.events[0].severity ==
            reg::telemetry::Severity::Info,
        "initial no-signal state should be informational");
    require(
        snapshot.events[0].message ==
            "Ожидание видеосигнала",
        "initial no-signal label mismatch");
    require(
        snapshot.events[1].severity ==
            reg::telemetry::Severity::Info,
        "RTSP 404 while waiting should be informational");
    require(
        snapshot.events[1].message.starts_with(
            "Ожидание RTSP: "),
        "RTSP 404 waiting label mismatch");
    require(
        snapshot.events[2].severity ==
            reg::telemetry::Severity::Info,
        "RTSP EOF while waiting should be informational");
    require(
        snapshot.events[2].message.starts_with(
            "Ожидание RTSP: "),
        "RTSP EOF waiting label mismatch");

    reg::telemetry::Counters counters{};
    counters.decodedFrames = 1;
    model.updateCounters(counters, t0 + 3ms);
    model.log(
        reg::telemetry::Severity::Warning,
        "NO SIGNAL: decoded video is not arriving",
        t0 + 4ms);

    snapshot = model.snapshot();
    require(
        snapshot.events.back().severity ==
            reg::telemetry::Severity::Warning,
        "signal loss after decoded video must remain a warning");
    require(
        snapshot.events.back().message ==
            "NO SIGNAL: decoded video is not arriving",
        "operational signal-loss message must be preserved");

    model.log(
        reg::telemetry::Severity::Warning,
        "RTSP session failed: authentication failed",
        t0 + 5ms);
    snapshot = model.snapshot();
    require(
        snapshot.events.back().severity ==
            reg::telemetry::Severity::Warning,
        "non-transient RTSP failures must remain warnings");
}

void targetSnapshotCopiesCurrentMetadata() {
    reg::telemetry::TelemetryModel model;

    reg::metadata::FrameMetadata metadata{};
    metadata.targets.push_back(
        reg::metadata::TargetMetadata{
            .id = 55,
            .classId = 4,
            .flags = 2,
            .confidence = 0.75F,
            .bbox = {
                .x = 0.1F,
                .y = 0.2F,
                .width = 0.3F,
                .height = 0.4F,
            },
        });

    model.setTargets(metadata);

    auto snapshot = model.snapshot();
    require(
        snapshot.targets.size() == 1,
        "target snapshot count mismatch");
    require(
        snapshot.targets[0].id == 55,
        "target snapshot ID mismatch");
    require(
        snapshot.targets[0].classId == 4,
        "target snapshot class mismatch");

    model.clearTargets();
    snapshot = model.snapshot();
    require(
        snapshot.targets.empty(),
        "target snapshot was not cleared");
}

void nativeTargetSnapshotPreservesSemantics() {
    using namespace reg::vtr;
    reg::telemetry::TelemetryModel model;
    Catalog catalog;catalog.hash=99;
    Output detector;detector.id=1;detector.geometry="bbox";detector.benchmark="bbox_iou";detector.visible=false;
    Output tracker=detector;tracker.id=30;tracker.visible=true;
    catalog.outputs={detector,tracker};
    Frame frame;frame.sessionId=42;frame.scene={{7,90},99,1920,1080,{
        {1,SceneBox{{480,270},{960,540},"detector"}},
        {30,SceneBox{{480,270},{960,540},"track"}}}};
    frame.observations={{0,12,4,IdScope::FrameLocal,Lifecycle::Unspecified,GeometryState::Observed,true,false,false,.8F},
        {1,12,4,IdScope::Persistent,Lifecycle::Confirmed,GeometryState::Predicted,false,true,true,.9F}};
    require(model.setVtrTargets(frame,catalog,{7,90}),"native snapshot rejected");
    auto s=model.snapshot();
    require(s.targetFrame==frame.scene.key&&s.targetSession==42&&s.targets.size()==2,"native snapshot identity");
    const auto& a=s.targets[0];const auto& b=s.targets[1];
    require(a.native&&b.native&&a.native->outputId==1&&b.native->outputId==30&&
        a.id==b.id&&a.native->scope==IdScope::FrameLocal&&b.native->scope==IdScope::Persistent&&
        a.native->detector&&b.native->lifecycle==Lifecycle::Confirmed&&
        b.native->geometry==GeometryState::Predicted&&b.native->selected&&b.native->weak&&
        a.flags==0&&b.flags==0,"native typed fields or hidden observation lost");
    require(a.bbox.x==.25F&&a.bbox.y==.25F&&a.bbox.width==.25F&&a.bbox.height==.25F,"source normalization");
    require(!model.setVtrTargets(frame,catalog,{8,90}),"wrong epoch accepted");
    auto bad=frame;bad.observations[0].itemIndex=99;
    require(!model.setVtrTargets(bad,catalog,frame.scene.key)&&model.snapshot().targets.size()==2,
        "bad frame changed current snapshot");
    frame.scene.key.frameId++;frame.scene.items.clear();frame.observations.clear();
    require(model.setVtrTargets(frame,catalog,frame.scene.key),"empty frame rejected");
    s=model.snapshot();require(s.targetFrame==frame.scene.key&&s.targets.empty(),"empty vs missing");
    model.clearTargets();s=model.snapshot();
    require(!s.targetFrame&&!s.targetSession&&s.targets.empty(),"reset native identity");
    reg::metadata::FrameMetadata legacy;legacy.key={8,91};
    model.setTargets(legacy);s=model.snapshot();
    require(s.targetFrame==legacy.key&&!s.targetSession,"legacy leaked native session");
}
void performanceWireAndRates(){
    cvperf::Packet a;a.session=42;a.run=2;a.monotonicNs=1000000000;a.mask=(1ull<<cvperf::NN)|(1ull<<cvperf::SOT);
    auto b=a;b.monotonicNs+=500000000;
    for(int i=0;i<10;++i)b.stages[cvperf::NN].add(25,20);
    const auto wire=cvperf::encode(b);
    const auto decoded=cvperf::decode(wire);
    require(decoded&&decoded->session==42&&decoded->stages[cvperf::NN].frames==10,"performance roundtrip");
    auto result=cvperf::rates(a,*decoded);
    require(result[cvperf::NN].fps==20&&result[cvperf::NN].wallMs==25&&result[cvperf::NN].gpuMs==20,"sender rate/timing");
    require(result[cvperf::SOT].fps==0&&std::isnan(result[cvperf::SOT].gpuMs),"idle phase vs zero inference time");
    require(std::isnan(result[cvperf::Filter].fps),"inactive stage");
    require(!cvperf::decode(std::span(wire).first(wire.size()-1)),"truncated wire");
    auto bad=wire;bad[4]=2;require(!cvperf::decode(bad),"unknown wire version");
    b.run++;require(std::isnan(cvperf::rates(a,b)[cvperf::NN].fps),"cross-run rate");
    require(std::isnan(cvperf::rates(*decoded,a)[cvperf::NN].fps),"out of order rate");
    reg::telemetry::PerfSnapshot snapshot;snapshot.run=2;snapshot.received=std::chrono::steady_clock::now();
    require(snapshot.fresh(snapshot.received)&&!snapshot.fresh(snapshot.received+std::chrono::seconds(3)),"stale performance");
}
} // namespace

int main() {
    try {
        require(!reg::telemetry::cvSignalPresent(true,0,0,1000),"startup no CV");
        require(reg::telemetry::cvSignalPresent(true,10,1000,1000),"active receiver without overlay");
        require(!reg::telemetry::cvSignalPresent(true,10,1001,1000),"stale CV");
        require(!reg::telemetry::cvSignalPresent(false,10,0,1000),"inactive receiver");
        performanceWireAndRates();
        samplesAreRateLimitedAndPruned();
        eventLogIsBoundedAndTimePruned();
        expectedRtspStartupWaitsAreInformational();
        targetSnapshotCopiesCurrentMetadata();
        nativeTargetSnapshotPreservesSemantics();

        std::cout
            << "telemetry_model_tests: PASS\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr
            << "telemetry_model_tests: FAIL: "
            << error.what()
            << '\n';
        return EXIT_FAILURE;
    }
}
