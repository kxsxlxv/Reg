#include "telemetry/OptionalReceiverHealth.hpp"
#include "telemetry/CvSignal.hpp"
#include "platform/UdpSocket.hpp"
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <thread>

using reg::telemetry::OptionalReceiverHealth;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
int main() try {
    int reports=0;
    auto report=[&](std::exception_ptr error){ require(error!=nullptr,"missing error"); ++reports; };
    OptionalReceiverHealth disabled(false);
    require(!disabled.run([]{throw 1;},report)&&!disabled.failed()&&reports==0,"disabled");
    // Actual socket setup failure + normal receive timeout, no external traffic.
    reg::platform::UdpSocket occupied("127.0.0.1",0,10);
    OptionalReceiverHealth startup(true);
    require(!startup.run([&]{reg::platform::UdpSocket conflict("127.0.0.1",occupied.localPort(),10);},report),
            "occupied bind must degrade");
    require(startup.failed()&&!startup.active()&&reports==1,"startup fault latched");
    require(!startup.run([]{throw 1;},report)&&reports==1,"no retry/no duplicate report");
    OptionalReceiverHealth runtime(true);
    std::array<std::uint8_t,16> buffer{};
    require(runtime.run([&]{require(occupied.receive(buffer)==0,"expected timeout");},report),"timeout healthy");
    require(runtime.active()&&!runtime.failed()&&reports==1,"absence is not failure");
    // Inject a worker exception; no OS hard recv error or GPU is claimed here.
    std::jthread worker([&]{
        runtime.run([]{throw std::runtime_error("injected receive failure");},report);
    });
    worker.join();
    require(runtime.failed()&&!runtime.active()&&reports==2,"runtime fault latched");
    require(!reg::telemetry::cvSignalPresent(runtime.active(),1,0,1000),"recent accepted frame cannot hide fault");
    OptionalReceiverHealth reporting(true);
    require(!reporting.run([]{throw 1;},[](std::exception_ptr){throw 2;})&&reporting.failed(),
            "reporter failure cannot escape");
    OptionalReceiverHealth restarted(true);
    require(restarted.active()&&!restarted.failed(),"new process can retry");
    std::cout<<"optional_receiver_health_tests: PASS\n";
    return 0;
} catch(const std::exception& e){ std::cerr<<e.what()<<'\n'; return 1; }
