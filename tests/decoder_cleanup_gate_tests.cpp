#include "app/DecoderCleanupGate.hpp"
#include <iostream>
#include <stdexcept>
#include <thread>
#include <atomic>
using reg::app::DecoderCleanupGate;
void require(bool ok, const char* message){if(!ok)throw std::runtime_error(message);}
int main() try {
    DecoderCleanupGate gate;
    const auto early=gate.requestCleanup();
    gate.acknowledge(early);
    require(gate.waitForCleanup(early),"acknowledgment before wait");
    for(int i=0;i<1000;++i){
        auto token=gate.requestCleanup();
        std::atomic_bool accepted{false};
        std::jthread waiter([&]{accepted=gate.waitForCleanup(token);});
        // Alternate acknowledgments arriving before and during the wait.
        if(i%2==0)std::this_thread::yield();
        gate.acknowledge(token);
        waiter.join();
        require(accepted,"cleanup ack lost");
    }
    for(int i=0;i<100;++i){
        DecoderCleanupGate stopping;
        const auto token=stopping.requestCleanup();
        std::atomic_bool accepted{true};
        std::jthread waiter([&]{accepted=stopping.waitForCleanup(token);});
        if(i%2==0)std::this_thread::yield();
        stopping.requestStop();
        waiter.join();
        require(!accepted&&stopping.stopRequested(),"shutdown notification lost");
    }
    DecoderCleanupGate stopped;
    stopped.requestStop();
    require(!stopped.waitForCleanup(stopped.requestCleanup()),"stop before wait");
    std::cout<<"decoder_cleanup_gate_tests: PASS\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
