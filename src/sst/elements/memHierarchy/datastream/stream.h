// Distributed under the SST Elements license.
#pragma once
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace DataStream {
using RequesterId = uint16_t;
using DataStreamId = uint16_t;

// Requester zero denotes untagged upstream traffic. Stream zero is valid.
struct StreamTag {
    RequesterId requester = 0;
    DataStreamId stream = 0;
    uint32_t key() const { return (uint32_t(requester) << 16) | stream; }
};
struct StreamPolicy { bool bypass = false; };

class RegionTable {
    struct Range { uint64_t end; DataStreamId stream; };
    std::map<uint64_t, Range> ranges;
public:
    void add(uint64_t start, uint64_t size, DataStreamId stream) {
        if (!size || (start | size) % 64 || size > UINT64_MAX - start)
            throw std::invalid_argument("Stream range must be nonempty, 64 B aligned and nonwrapping");
        auto next = ranges.lower_bound(start);
        if ((next != ranges.end() && next->first < start + size) ||
            (next != ranges.begin() && std::prev(next)->second.end > start))
            throw std::invalid_argument("Overlapping physical stream ranges");
        ranges.emplace(start, Range{start + size, stream});
    }
    DataStreamId match(uint64_t address) const {
        auto it = ranges.upper_bound(address);
        if (it == ranges.begin()) return 0;
        const auto& range = std::prev(it)->second;
        return address < range.end ? range.stream : 0;
    }
};

class PolicyTable {
    std::map<uint32_t, StreamPolicy> policies;
public:
    void set(StreamTag tag, StreamPolicy policy) {
        if (!tag.requester || !policies.emplace(tag.key(), policy).second)
            throw std::invalid_argument("Invalid or duplicate requester/stream");
    }
    StreamPolicy lookup(StreamTag tag, StreamPolicy fallback = {}) const {
        auto it = policies.find(tag.key());
        return it == policies.end() ? fallback : it->second;
    }
};

// Records: policy requester stream bypass, range requester base bytes stream.
// Decimal or 0x integers. No device names or application-specific roles.
class Config {
    static uint64_t number(const std::string& token, uint64_t limit) {
        if (token.empty() || token.front() < '0' || token.front() > '9')
            throw std::invalid_argument("Unsigned integer required");
        size_t end = 0;
        auto value = std::stoull(token, &end, token.substr(0,2) == "0x" ? 16 : 10);
        if (value > limit || end != token.size()) throw std::invalid_argument("Invalid stream field");
        return value;
    }
public:
    PolicyTable policies;
    std::map<RequesterId, RegionTable> regions;
    explicit Config(const std::string& text = {}) {
        std::istringstream input(text);
        std::string line;
        while (std::getline(input, line)) {
            std::istringstream fields(line.substr(0, line.find('#')));
            std::string op, device, a, b, c, extra;
            if (!(fields >> op)) continue;
            if (!(fields >> device >> a >> b)) throw std::invalid_argument("Incomplete stream record");
            RequesterId id = number(device, UINT16_MAX);
            if (!id) throw std::invalid_argument("Requester zero is reserved");
            if (op == "policy") {
                policies.set({id, DataStreamId(number(a, UINT16_MAX))}, {bool(number(b, 1))});
            } else if (op == "range" && (fields >> c)) {
                regions[id].add(number(a, UINT64_MAX), number(b, UINT64_MAX), number(c, UINT16_MAX));
            } else throw std::invalid_argument("Invalid stream record");
            if (fields >> extra) throw std::invalid_argument("Unexpected stream field");
        }
    }
};

struct Counters {
    uint64_t requests=0, bytes=0, bypass=0, bypass_bytes=0, completed=0, drops=0;
    uint64_t hits=0, misses=0, allocations=0, evictions=0, resident=0, writebacks=0;
    uint64_t read_bytes=0, write_bytes=0;
    void issue(uint64_t size, bool skip) {
        ++requests;
        bytes += size;
        if (skip) { ++bypass; bypass_bytes += size; }
    }
};

class Ledger {
    std::map<uint32_t, Counters> entries;
public:
    Counters& operator[](StreamTag tag) { return entries[tag.key()]; }
    void allocate(StreamTag& owner, StreamTag tag) {
        if (owner.requester || !tag.requester) return;
        owner = tag;
        auto& s = (*this)[tag];
        ++s.allocations;
        ++s.resident;
    }
    void release(StreamTag& owner, bool eviction) {
        if (!owner.requester) return;
        auto& s = (*this)[owner];
        if (!s.resident) throw std::logic_error("Unbalanced stream occupancy");
        --s.resident;
        if (eviction) ++s.evictions;
        owner = {};
    }
    void save(RequesterId requester, const std::string& path) const {
        std::ofstream out(path);
        out.exceptions(std::ios::failbit | std::ios::badbit);
        out << "requester,stream,requests,bytes,bypass_requests,bypass_bytes,completed,clean_drops,"
               "hits,misses,allocations,evictions,resident_lines,dirty_writebacks,controller_read_bytes,controller_write_bytes\n";
        for (const auto& item : entries) {
            if ((item.first >> 16) != requester) continue;
            const auto& s = item.second;
            if (s.requests != s.completed) throw std::logic_error("Unbalanced stream responses");
            out << requester << ',' << uint16_t(item.first) << ',' << s.requests << ',' << s.bytes
                << ',' << s.bypass << ',' << s.bypass_bytes << ',' << s.completed << ',' << s.drops
                << ',' << s.hits << ',' << s.misses << ',' << s.allocations << ',' << s.evictions
                << ',' << s.resident << ',' << s.writebacks << ',' << s.read_bytes << ',' << s.write_bytes << '\n';
        }
        out.close();
    }
};

// One simulation worker. The virtual accessor keeps plugins on the element's ledger.
inline Ledger& ledger() { static Ledger value; return value; }
struct Port {
    virtual Ledger& streams() = 0;
    virtual ~Port() = default;
};
struct Metadata {
    StreamTag tag;
    explicit Metadata(StreamTag value) : tag(value) {}
    virtual ~Metadata() = default;
};
template<class T> struct Tagged : T, Metadata {
    template<class... Args>
    Tagged(StreamTag tag, Args&&... args) : T(std::forward<Args>(args)...), Metadata(tag) {}
};

// Endpoint wrappers leave the StandardMem flags, thread IDs and addresses intact.
template<class Memory> struct Requests {
    using Base = typename Memory::Request;
    struct Read : Tagged<typename Memory::Read> {
        using Tagged<typename Memory::Read>::Tagged;
        Base* makeResponse() override {
            return new Tagged<typename Memory::ReadResp>(this->tag, this, std::vector<uint8_t>(this->size));
        }
    };
    struct Write : Tagged<typename Memory::Write> {
        using Tagged<typename Memory::Write>::Tagged;
        Base* makeResponse() override { return new Tagged<typename Memory::WriteResp>(this->tag, this); }
    };
    struct Flush : Tagged<typename Memory::FlushAddr> {
        using Tagged<typename Memory::FlushAddr>::Tagged;
        Base* makeResponse() override { return new Tagged<typename Memory::FlushResp>(this->tag, this); }
    };
};
} // namespace DataStream
