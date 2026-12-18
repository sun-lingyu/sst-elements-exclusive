// Standalone StandardMem endpoint for the exclusive single-domain protocol.
#include <sst/core/sst_config.h>
#include <sst/core/component.h>
#include <sst/core/interfaces/stdMem.h>
#include "../../exclusive.h"
#include "../../datastream/stream.h"
#include <iostream>
#include <memory>

using namespace ExclusiveCPU;
using Mem = SST::Interfaces::StandardMem;

class Probe : public SST::Component {
    Mem *memory;
    Domain *domain;
    static constexpr Address A = 4096, B = 4352;
    bool endpoint;
    unsigned mixed;
    using Tagged = DataStream::Requests<Mem>;
    const DataStream::StreamTag low{1, 65535}, high{2, 65535};
    static constexpr Address H = 65536;
    DataStream::Ledger* ledger;
    unsigned stage = 0;
    std::unordered_set<uint64_t> ids;

    void send(Mem::Request *request) {
        ids.insert(request->getID());
        memory->send(request);
    }
    void check(bool value) {
        if (!value)
            throw std::runtime_error("Exclusive probe failed at step " + std::to_string(stage));
    }
    void write(Address addr, uint8_t value, uint32_t flags) {
        send(new Tagged::Write(low, addr, 64, Bytes(64, value), false, Cpu | flags));
    }
    void read(Address addr) {
        send(new Tagged::Read(low, addr, 64, Cpu));
    }
    void reply(Mem::Request *event) {
        std::unique_ptr<Mem::Request> response(event);
        check(ids.erase(event->getID()) && !event->getFail());
        auto *r = dynamic_cast<Mem::ReadResp *>(event);
        auto *w = dynamic_cast<Mem::WriteResp *>(event);
        auto &d = *domain;
        if (mixed) {
            auto& upper = (*ledger)[high];
            auto& lower = (*ledger)[low];
            switch (stage++) {
            case 0: // Dirty victim admitted. A write-allocate miss must displace it.
                check(w && d.resident(A));
                send(new Tagged::Write(high, H, 64, Bytes(64, 17), false));
                break;
            case 1:
                check(w && lower.evictions == 1 && d.spills == 1 && !d.resident(A));
                send(new Tagged::Read(high, H, 64));
                break;
            case 2:
                check(r && r->data == Bytes(64, 17) && upper.resident == 1 && upper.hits == 1);
                read(A);
                break;
            case 3: // No allocation on a low-window read miss.
                check(r && r->data == Bytes(64, 42) && !d.resident(A) && upper.resident == 1);
                write(A, 43, Eviction | Dirty);
                break;
            case 4:
                check(w && upper.evictions == 1 && upper.writebacks == 1 && d.resident(A));
                read(A);
                break;
            case 5:
                check(r && r->data == Bytes(64, 43) && r->getFlag(DirtyResponse) && !d.resident(A));
                read(B); // Allow the high writeback to reach the backing store.
                break;
            case 6:
                check(r && r->data == Bytes(64, 0));
                send(new Tagged::Read(high, H, 64));
                break;
            default:
                check(r && r->data == Bytes(64, 17) && !r->getFlag(DirtyResponse));
                check(upper.resident == 1 && upper.misses == 2 && lower.resident == 0 &&
                      d.admissions.empty() && d.writebacks.empty() && ids.empty());
                std::cout << "PASS mixed replacement and dirty ownership" << std::endl;
                primaryComponentOKToEndSim();
            }
            return;
        }
        if (endpoint) {
            Bytes payload(64);
            if (stage++ == 0) {
                check(w && d.resident(A));
                d.functional(A, payload.data(), payload.size(), false);
                check(payload == Bytes(64, 9));
                uint8_t change = 42;
                d.functional(A + 7, &change, 1, true);
                send(new Mem::Read(A, 64));
            } else {
                payload.assign(64, 9);
                payload[7] = 42;
                check(r && r->data == payload && !r->getFlag(DirtyResponse));
                check(d.resident(A) && *d.resident(A) == payload && ids.empty());
                std::cout << "PASS functional endpoint" << std::endl;
                primaryComponentOKToEndSim();
            }
            return;
        }
        switch (stage++) {
        case 0:
            check(w && !d.resident(A));
            read(A);
            break;
        case 1:
            check(r && r->data == Bytes(64, 1) && !d.resident(A));
            write(A, 1, Eviction);
            break;
        case 2:
            check(w && d.resident(A));
            read(A);
            break;
        case 3:
            check(r && r->data == Bytes(64, 1) && !r->getFlag(DirtyResponse) && !d.resident(A));
            write(A, 2, Eviction | Dirty);
            break;
        case 4:
            check(w && d.resident(A));
            read(A);
            break;
        case 5:
            check(r && r->data == Bytes(64, 2) && r->getFlag(DirtyResponse) && !d.resident(A));
            write(A, 3, Eviction | Dirty | CachedAbove);
            break;
        case 6:
            check(w && !d.resident(A));
            read(A);
            break;
        case 7:
            check(r && r->data == Bytes(64, 3));
            write(A, 4, Eviction | Dirty);
            break;
        case 8:
            check(w && d.resident(A));
            write(B, 5, Eviction | Dirty);
            break;
        case 9:
            check(w && !d.resident(A) && d.resident(B));
            read(A);
            break;
        case 10:
            check(r && r->data == Bytes(64, 4) && !r->getFlag(DirtyResponse));
            for (unsigned i = 0; i < 8; ++i)
                read(8192 + i * 64);
            break;
        default:
            check(r && r->data == Bytes(64, 0));
            if (ids.empty()) {
                check(d.dirtyPromotions == 1 && d.promotions == 2 && d.spills == 1 &&
                      d.bypass == 2 && d.clean == 1 && d.dirty == 3 && d.races &&
                      d.nacks > d.races && d.admissions.empty() && d.writebacks.empty());
                std::cout << "PASS Exclusive StandardMem, retries=" << d.nacks
                          << ", writeback races=" << d.races << std::endl;
                primaryComponentOKToEndSim();
            }
        }
    }

  public:
    SST_ELI_REGISTER_COMPONENT(Probe, "victimtest", "Probe", SST_ELI_ELEMENT_VERSION(1, 0, 0),
                               "Exercise exclusive line handoff", COMPONENT_CATEGORY_PROCESSOR)
    SST_ELI_DOCUMENT_SUBCOMPONENT_SLOTS({"memory", "Memory", "SST::Interfaces::StandardMem"})
    SST_ELI_DOCUMENT_PARAMS({"mixed", "1 for mixed, 2 for a mismatched requester", "0"},
                            {"endpoint", "Test the ordinary endpoint cache", "false"})
    Probe(SST::ComponentId_t id, SST::Params &params) : Component(id) {
        endpoint = params.find<bool>("endpoint", false);
        memory = loadUserSubComponent<Mem>("memory", SST::ComponentInfo::SHARE_NONE,
                                           getTimeConverter("1ps"),
                                           new Mem::Handler<Probe, &Probe::reply>(this));
        mixed = params.find<unsigned>("mixed", 0);
        ledger = &dynamic_cast<DataStream::Port&>(*memory).streams();
        domain = &dynamic_cast<Access &>(*memory).exclusiveDomain();
        registerAsPrimaryComponent();
        primaryComponentDoNotEndSim();
    }
    void init(unsigned phase) override {
        memory->init(phase);
    }
    void setup() override {
        memory->setup();
        if (mixed == 2)
            send(new Tagged::Read(high, A, 64));
        else if (mixed)
            write(A, 42, Eviction | Dirty);
        else if (endpoint)
            send(new Mem::Write(A, 64, Bytes(64, 9), false));
        else
            write(A, 1, 0);
    }
    void finish() override {
        memory->finish();
    }
};
