#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Extension shared by the patched element and the CPU adapter.
// StandardMem reserves bits through 16. Ordinary endpoints do not set Cpu.
namespace ExclusiveCPU {
constexpr uint32_t Cpu = 1u << 17, Eviction = 1u << 18, Dirty = 1u << 19, CachedAbove = 1u << 20,
                   DirtyResponse = 1u << 21;
using Bytes = std::vector<uint8_t>;
using Address = uint64_t;
enum class Action { Miss, DirtyPromotion, Writeback };

// One CPU cache domain per SST process. These callbacks are for synchronous
// CPU functional access only. Timed data travels in real SST events.
struct Domain {
    std::function<void(Address, uint8_t *, size_t, bool)> backing;
    std::function<Bytes *(Address)> resident;
    std::unordered_map<Address, Bytes *> writebacks;
    std::unordered_map<Address, Bytes *> admissions;
    std::unordered_set<Address> upper;
    std::function<void(Address, Action)> observe = [](Address, Action) {};
    uint64_t clean = 0, dirty = 0, promotions = 0, dirtyPromotions = 0, misses = 0, victims = 0,
             spills = 0, checks = 0, bypass = 0, nacks = 0, races = 0;
    void check(Address addr) {
        ++checks;
        if (upper.count(addr) && resident(addr))
            throw std::runtime_error("Exclusive line duplicated across cache domains");
    }
    void functional(Address a, uint8_t *data, size_t size, bool write) {
        backing(a, data, size, write);
        for (size_t i = 0; i < size;) {
            Address line = (a + i) & ~Address(63);
            auto offset = a + i - line;
            auto count = std::min<size_t>(64 - offset, size - i);
            auto apply = [&](Bytes *bytes) {
                if (!bytes)
                    return;
                for (size_t j = 0; j < count; ++j) {
                    if (write)
                        bytes->at(offset + j) = data[i + j];
                    else
                        data[i + j] = bytes->at(offset + j);
                }
            };
            if (writebacks.count(line))
                apply(writebacks.at(line));
            apply(resident(line));
            if (admissions.count(line))
                apply(admissions.at(line));
            i += count;
        }
    }
};
struct Access {
    virtual Domain &exclusiveDomain() = 0;
    virtual ~Access() = default;
};
inline Domain &domain() {
    static Domain state;
    return state;
}
} // namespace ExclusiveCPU
