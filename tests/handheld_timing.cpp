// Build with -std=c++17 and the devkitPro libnx include directory.
#include "../app/src/streaming/video/deko3d/HandheldFilter.hpp"
#include <cassert>
#include <cmath>
int main() {
    using namespace handheld;
    assert(eligible(1920,1080,1280,720,0,1));
    assert(!eligible(1280,720,1280,720,0,1));
    assert(!eligible(1920,1080,1920,1080,0,1));
    assert(!eligible(1920,1080,1280,720,90,1));
    assert(!eligible(1920,1080,1280,720,0,1.2f));
    Timing timer;
    uint64_t q[4]{};
    timer.poll(q);
    assert(!timer.count);
    for (unsigned i=1; i<=120; ++i) {
        q[1]=dkNsToTimestamp(i*uint64_t(200000000));
        timer.poll(q);
        assert(timer.count==i-1);
        q[3]=q[1]+dkNsToTimestamp(i*1000000);
        timer.poll(q);
        timer.poll(q);
        assert(timer.count==i);
    }
    assert(std::abs(timer.mean-60.5f)<0.001f);
    assert(std::abs(timer.p95-114.f)<0.001f);
    for (unsigned i=0; i<120; ++i) {
        q[1]=q[3]+1;
        q[3]=q[1]+dkNsToTimestamp(1200000);
        timer.poll(q);
    }
    assert(std::abs(timer.p95-1.2f)<0.001f);
}
