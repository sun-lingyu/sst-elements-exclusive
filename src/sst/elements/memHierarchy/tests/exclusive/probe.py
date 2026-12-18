import os
import sst

endpoint = os.environ.get("TEST_CPU_ENDPOINT") == "1"

cpu = sst.Component("probe", "victimtest.Probe")
cpu.addParam("endpoint", endpoint)
mixed = int(os.environ.get("TEST_MIXED", "0"))
cpu.addParam("mixed", mixed)
port = cpu.setSubComponent("memory", "memHierarchy.standardInterface")
cache = sst.Component("victims", "memHierarchy.Cache")
cache.addParams(
    dict(
        cache_type="inclusive" if endpoint else "exclusive",
        L1=int(endpoint),
        functional_cpu=endpoint,
        coherence_protocol="none",
        cache_frequency="1GHz",
        access_latency_cycles=3,
        cache_line_size=64,
        cache_size="256B",
        associativity=1,
        replacement_policy="lru",
        mshr_num_entries=2,
    )
)
if mixed:
    cache.addParams(dict(cache_type="mixed", mixed_split=65536, L1=1))
ram = sst.Component("ram", "memHierarchy.MemController")
ram.addParams(
    dict(
        clock="1GHz",
        backing="malloc",
        backing_init_zero=True,
        exclusive_cpu=True,
        addr_range_end=(1 << 20) - 1,
    )
)
backend = ram.setSubComponent("backend", "memHierarchy.simpleMem")
backend.addParams(dict(mem_size="1MiB", access_time="80ns", request_width=64))
sst.Link("up").connect((port, "lowlink", "1ns"), (cache, "highlink", "1ns"))
sst.Link("down").connect((cache, "lowlink", "1ns"), (ram, "highlink", "1ns"))
