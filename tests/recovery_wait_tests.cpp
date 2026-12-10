#include "app/RecoveryWait.hpp"
#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace std::chrono_literals;
std::atomic_bool stopped{false};
static_assert(std::atomic_bool::is_always_lock_free);
void signalHandler(int) noexcept {stopped.store(true,std::memory_order_relaxed);}
bool stopRequested(){return stopped.load(std::memory_order_relaxed);}
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
}
int main() {
    try {
        using reg::app::waitForRecoveryDelay;
        require(waitForRecoveryDelay(10ms,stopRequested),"ordinary retry");
        stopped=true;
        require(!waitForRecoveryDelay(5s,stopRequested),"stop before retry");
        stopped=false;
        const auto previous=std::signal(SIGTERM,signalHandler);
        require(previous!=SIG_ERR,"install stop handler");
        std::jthread signaler([]{std::this_thread::sleep_for(80ms);std::raise(SIGTERM);});
        const auto start=std::chrono::steady_clock::now();
        require(!waitForRecoveryDelay(5s,stopRequested),"cancel max recovery delay");
        signaler.join();
        std::signal(SIGTERM,previous);
        require(std::chrono::steady_clock::now()-start<1s,"bounded stop");
        std::cout<<"recovery_wait_tests: PASS\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
