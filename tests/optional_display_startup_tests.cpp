#include "app/OptionalDisplayStartup.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
struct DeviceLost : std::runtime_error { using std::runtime_error::runtime_error; };
void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
struct Fixture {
    std::array<bool,3> resources{};
    std::vector<int> cleanupOrder;
    void start(int failAt, bool global=false) {
        for(int i=0;i<3;++i) {
            if(i==failAt) {
                if(global) throw DeviceLost("shared device");
                throw std::runtime_error("local stage");
            }
            resources[static_cast<std::size_t>(i)]=true;
        }
    }
    void cleanup() {
        for(int i=2;i>=0;--i) {
            if(resources[static_cast<std::size_t>(i)]) {
                cleanupOrder.push_back(i);
                resources[static_cast<std::size_t>(i)]=false;
            }
        }
    }
};
}
int main() {
    try {
        using reg::app::startOptionalDisplay;
        Fixture raw; raw.start(-1);
        for(int stage=0;stage<3;++stage) {
            Fixture overlay,telemetry;
            auto failure=startOptionalDisplay<DeviceLost>(true,[&]{overlay.start(stage);},[&]{overlay.cleanup();});
            require(static_cast<bool>(failure),"local failure returned");
            require(overlay.resources==std::array<bool,3>{},"failed output entirely cleaned");
            require(overlay.cleanupOrder.size()==static_cast<std::size_t>(stage),"all acquired resources released");
            for(int i=0;i<stage;++i)
                require(overlay.cleanupOrder[static_cast<std::size_t>(i)]==stage-i-1,"reverse cleanup order");
            require(!startOptionalDisplay<DeviceLost>(true,[&]{telemetry.start(-1);},[&]{telemetry.cleanup();}),"sibling output starts");
            require(raw.resources==std::array<bool,3>{true,true,true},"mandatory resources untouched");
        }
        Fixture disabled;
        require(!startOptionalDisplay<DeviceLost>(false,[&]{disabled.start(-1);},[&]{disabled.cleanup();}),"disabled status");
        require(disabled.resources==std::array<bool,3>{},"disabled output not acquired");
        Fixture lost;bool propagated=false;
        try {
            (void)startOptionalDisplay<DeviceLost>(true,[&]{lost.start(2,true);},[&]{lost.cleanup();});
        } catch(const DeviceLost&) {propagated=true;}
        require(propagated && lost.resources==std::array<bool,3>{},"global device loss propagated only after cleanup");
        std::cout<<"optional_display_startup_tests: PASS\n";
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
