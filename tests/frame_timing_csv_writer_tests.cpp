#include "diagnostics/FrameTimingCsvWriter.hpp"

#include <atomic>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
using reg::diagnostics::FrameTimingCsvWriter;
using namespace std::chrono_literals;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct FailingBuffer : std::stringbuf {
    std::atomic_bool failWrite{false},failFlush{false};
    std::streamsize xsputn(const char* s, std::streamsize n) override {
        if(failWrite.load()) return 0;
        return std::stringbuf::xsputn(s,n);
    }
    int sync() override {
        return failFlush.load() ? -1 : std::stringbuf::sync();
    }
};
void normalDrain() {
    std::ostringstream stream;
    FrameTimingCsvWriter writer(stream);
    require(writer.start("header\n"),"start");
    writer.enqueue("row1\n");writer.enqueue("row2\n");writer.finish();
    require(stream.str()=="header\nrow1\nrow2\n","drain on finish");
    require(!writer.enabled()&&!writer.failed(),"normal stop is not failure");
}
void startupFailure() {
    FailingBuffer buffer;buffer.failFlush=true;
    std::ostream stream(&buffer);
    FrameTimingCsvWriter writer(stream);
    require(!writer.start("header\n")&&!writer.enabled()&&writer.failed(),"header flush failure");
}
void runtimeFailure(bool flush) {
    FailingBuffer buffer;std::ostream stream(&buffer);
    FrameTimingCsvWriter writer(stream);
    require(writer.start("header\n"),"start before failure");
    if(flush) buffer.failFlush=true; else buffer.failWrite=true;
    writer.enqueue("row1\n");
    const auto deadline=std::chrono::steady_clock::now()+3s;
    while(!writer.failed() && std::chrono::steady_clock::now()<deadline)
        std::this_thread::sleep_for(1ms);
    require(writer.failed()&&!writer.enabled(),"runtime failure latched");
    require(writer.uncertainRows()==1,"failed batch and pending rows accounted for");
    writer.enqueue("ignored\n");writer.finish();
    require(writer.uncertainRows()==1,"disabled writer accepts no more rows");
}
}
int main() {
    try { normalDrain();startupFailure();runtimeFailure(false);runtimeFailure(true);
        std::cout << "frame_timing_csv_writer_tests: PASS\n"; }
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
