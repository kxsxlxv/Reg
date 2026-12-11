#include "media/GtAccessUnit.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <thread>

using namespace reg::media;
using namespace std::chrono_literals;

static void check(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

static std::shared_ptr<const FrameGtParts> parts(std::uint64_t epoch, std::uint64_t frame) {
    auto p=std::make_shared<FrameGtParts>();
    p->source=SourceFrameIdentity{FrameKey{epoch,frame},0};
    return p;
}

int main() {
    try {
        GtPtsAssociation a;
        const auto now=GtPtsAssociation::Clock::time_point{};
        const auto one=parts(1,1), two=parts(1,2);
        // Packet arrival order is not presentation order.
        a.remember(10,one,100,now);
        a.remember(20,two,100,now);
        check(a.take(20,now,FrameKey{1,2})==two,"verified out-of-order match");
        check(a.take(10,now)==one,"exact PTS without frame side data");
        check(!a.take(20,now),"consumed key cannot be reused");
        // Reproduces incorrectly attached GT: a valid PTS hit with wrong RGF1.
        a.remember(30,one,100,now);
        check(!a.take(30,now,FrameKey{1,2}),"wrong identity rejected");
        a.remember(40,two,100,now);
        check(!a.take(40,now,std::nullopt,true),"unverified best effort rejected");
        check(a.take(40,now,FrameKey{1,2},true)==two,"verified best effort accepted");
        a.remember(50,one,100,now);
        a.remember(50,one,100,now);
        check(a.take(50,now)==one,"same owned object duplicate allowed");
        a.remember(60,one,100,now);
        a.remember(60,two,100,now);
        check(!a.take(60,now,FrameKey{1,1}),"conflicting PTS cannot be rescued");
        const auto noPts=std::numeric_limits<std::int64_t>::min();
        a.remember(noPts,one,100,now);
        check(!a.take(noPts,now),"missing PTS");
        a.remember(70,one,100,now);
        check(!a.take(70,now+3s),"age eviction");
        a.remember(80,one,33U*1024U*1024U,now+3s);
        a.remember(90,one,100,now+3s);
        a.remember(100,parts(2,1),100,now+3s);
        check(!a.take(90,now+3s),"epoch transition clears pending");
        a.reset();
        check(!a.take(100,now+3s),"reset clears pending");
        const auto s=a.stats();
        check(s.inserted==9 && s.matched==4 && s.verifiedMatches==2 &&
              s.identityMismatch==1 && s.bestEffort==2 && s.bestEffortRejected==1 &&
              s.duplicatePts==2 && s.conflictingPts==2 && s.conflictRejected==1 &&
              s.missingPts==2 && s.misses==4 && s.ageEvicted==1 &&
              s.sizeEvicted==1 && s.resets==2,"all cumulative outcomes");
        // Only the observer reads stats; pending entries remain single-writer.
        std::atomic_bool done{false}, monotonic{true};
        std::thread observer([&]{
            auto previous=a.stats();
            while (!done.load(std::memory_order_acquire)) {
                const auto snapshot=a.stats();
                if (snapshot.matched<previous.matched ||
                    snapshot.inserted<previous.inserted) monotonic.store(false);
                previous=snapshot;
            }
        });
        for (std::int64_t i=0;i<1000;++i) {
            a.remember(i,one,100,now+4s);
            static_cast<void>(a.take(i,now+4s));
        }
        done.store(true,std::memory_order_release);
        observer.join();
        check(monotonic.load() && a.stats().matched==1004,"concurrent stats and reset scope");
        std::cout << "gt_pts_association_tests: PASS\n";
    } catch (const std::exception& e) {
        std::cerr << "gt_pts_association_tests: FAIL " << e.what() << '\n';
        return 1;
    }
}
