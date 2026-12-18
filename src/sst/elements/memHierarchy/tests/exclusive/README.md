# Single-domain exclusive cache probe

This extension targets SST Core and Elements 16.0.0. The CPU manages coherence within one upper domain. Use one process, one thread, one cache and one contiguous, zero-based, backed memory controller. The CPU serializes accesses to the same 64-byte line. The protocol does not support checkpoint restore, prefetching, cacheable partial lines or concurrent device coherence.

## Build and test

Build memHierarchy from this checkout with the matching SST Core prefix, then put its library in `$SST_ROOT/lib/sst-elements-library` or on `SST_LIB_PATH`. Run from this directory.

```bash
export SST_ROOT=/path/to/sst
./run.sh
```

The test uses a tiny direct-mapped cache and two MSHRs. It checks ordinary writes, clean and dirty promotions, shared-copy bypass, dirty replacement, read-after-writeback and independent outstanding requests. The retry counters include both the writeback hazard and MSHR pressure. Failure to drain triggers a timeout.

## Contract

Use `memHierarchy.standardInterface`, `cache_type=exclusive`, `L1=0`, `coherence_protocol=none` and a controller with `exclusive_cpu=1`. The [extension header](../../exclusive.h) defines user bits above the reserved StandardMem range. SST Core stays unmodified.

- Set `Cpu` on requests. Reads miss without allocation. A hit removes the line after copying its data to the response. `DirtyResponse` transfers writeback responsibility to the requester.
- Write complete clean or dirty victims using non-posted writes with `Eviction` and optional `Dirty`. The interface maps these to PutE or PutM and converts AckPut to a write response. Hold requester credits until completion, including across NACKs.
- With `CachedAbove` or without `Eviction`, writes bypass the cache. Keep bypass regions disjoint from resident victims. Mixing cacheability on a live line requires external synchronization. Handle payload-free upper notifications locally.
- The optional synchronous access hooks reference the actual cache array, in-flight lines and memory backing. The upper component must also reconcile its queued packets. The tracking tables rely on in-process event identity and a single CPU domain.

Use the standard cache controller, cache array, replacement policy, MSHRs and native statistics. The extra domain counters describe the ownership transitions. The fork also forwards the configured set hash to the controller independently of the exclusive option.

## Functional endpoint control

The second probe uses ordinary StandardMem reads and writes with a noncoherent L1 endpoint. The optional `functional_cpu` cache parameter exposes the existing 64-byte cache array and outstanding dirty writebacks to the same single-domain functional access hooks. Enable `exclusive_cpu` on the backed controller for those hooks. The endpoint preserves a hit locally. The probe verifies that a synchronous read sees a dirty line, a one-byte functional update survives a timed read, and the cache retains the result. The option defaults to false.

## Mixed endpoint

Set `cache_type=mixed`, `L1=1`, `coherence_protocol=none`, 64-byte lines and
an aligned, nonzero `mixed_split`. Connect the tagged StandardMem endpoints
through a Bus. The L1 parameter selects the endpoint state machine. The
lower address window uses the exclusive victim protocol. The upper window
uses noninclusive, nonexclusive, write-back and write-allocate behavior.
`victim_requester` and `endpoint_requester` default to 1 and 2. They must be
distinct nonzero 16-bit values. Cached requests must fit in one line and
match both the requester and its physical window. Validate bypass addresses
at the source and memory controller as well.

Both domains use the same cache array, banks, MSHR and replacement policy.
Use a single worker, no prefetcher and one functional victim domain.
`victim_displaced` counts lower lines evicted by the upper requester and
`endpoint_displaced` counts the converse. The two `*_mshr_rejects` counters
count unsuccessful insertion attempts, including repeated attempts.
Run `run.sh` to exercise both directions with conflicting lines and real
payloads, then verify that a request with a mismatched tag is rejected.
