// Standalone checks, independent of any device plugin or third-party SDK.
#include "stream.h"
#include <cassert>

using namespace DataStream;
static void reject(const char* text) {
    try { Config c(text); }
    catch (const std::exception&) { return; }
    throw std::logic_error("Invalid record accepted");
}
int main() {
    Config c("range 1 0x1000 128 65535\nrange 1 0x2000 64 65535\n"
             "range 1 0x1080 64 2\npolicy 1 65535 1\npolicy 2 65535 0\n");
    const auto& ranges = c.regions.at(1);
    assert(ranges.match(0xfff)==0 && ranges.match(0x1000)==65535);
    assert(ranges.match(0x107f)==65535 && ranges.match(0x1080)==2);
    assert(ranges.match(0x10c0)==0 && ranges.match(0x203f)==65535);
    assert(c.policies.lookup({1,65535}).bypass);
    assert(!c.policies.lookup({2,65535},{true}).bypass);
    assert(c.policies.lookup({1,0},{true}).bypass);
    const StreamTag first{65535,65535}, second{1,0};
    assert(first.key()==UINT32_MAX);
    Ledger l;
    StreamTag owner;
    l.allocate(owner,first);
    l.allocate(owner,second);
    assert(owner.key()==first.key());
    l.release(owner,true);
    assert(l[first].evictions==1 && l[first].resident==0 && !l[second].allocations);
    reject("range 1 0 64 1\nrange 1 0 64 2");
    reject("range 1 0xffffffffffffffc0 64 1");
    reject("range 1 1 64 1");
    reject("range 1 0 0 1");
    reject("policy 1 65536 0");
    reject("policy 0 1 1");
    reject("policy 1 2 0\npolicy 1 2 1");
    reject("policy 1 2 3");
    reject("policy 1 3 0 extra");
}
