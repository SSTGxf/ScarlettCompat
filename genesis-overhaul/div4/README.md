# Division IV Graphics Legacy, Genesis 2027

Offline, synthetic, VM-only functional models. No GitHub writes, no launches,
no PC access, no driver install, no VBIOS/voltage/clock changes. Nothing here
touches hardware or real game files; each module models contracts and bounds
that a later, separately authorized physical step would have to satisfy.

Run: `python3 -m unittest discover -s tests -v` (stdlib only, Python 3.12)

## Per-repo classification

| Area | Module | Classification | What is modeled | Explicit non-claims |
|---|---|---|---|---|
| Ferrox (GTX 570 driver) | `div4/ferrox.py` | Safety-gate model | Init state machine (idle→probing→identified→mmio_validated→ready_readonly, fault/stop/reset); bounded MMIO trace parser: BAR bounds, alignment, width/value fit, allow-listed ranges, read-only by default, record cap | No hardware access; READY_READONLY is a model state, not driver readiness; no DX12/Vulkan claim |
| CHL8266MON | `div4/chl8266mon.py` | Calibration-honesty model | Exactly-7-channel snapshots; backend availability (HWiNFO bridge / NVAPI probe / future Ferrox kernel unavailable); staleness (stale never live, future rejected); CSV raw+scaled side by side | x5 vs x10 current/power scale UNRESOLVED, default raw, scaled only on explicit pick with provenance; VRM temp NOT stuck, decode UNCALIBRATED (raw preserved, °C None without calibration table) |
| SplitFrame | `div4/splitframe.py` | Queue/accounting model | NV12 frame geometry/byte sizes; bounded queue with explicit drop_oldest/drop_newest/reject, monotonic seq/timestamp; FPS accounting (mean, p99 frametime, 1% low); PresentMon required-column schema validation | No capture/GPU/interpolation; FPS numbers are arithmetic on supplied timestamps only |
| Pinyon/Shift RHI | `div4/pinyon_rhi.py` | Capability-contract model | Backend caps vs requirements incl. min limits; missing features reported, never silently downgraded; fallback only if declared in contract and explicitly allowed; FH1-DX11-style profile incl. typed-UAV requirement | Fermi-class missing `typed_uav_r32g32_uint` fails the contract loudly; no renderer code |
| NFG | `div4/nfg.py` | Device-selection model | NPU/GPU/CPU selection under latency budget; bounded queue with stale-job eviction counted | NO silent CPU fallback: failure unless fallback explicitly allowed, then flagged with reason; latency figures are caller estimates |
| Azimuth | `div4/azimuth.py` | Profile/hitch model | Explicit profile fallback chain (fallback index visible); median-relative hitch/severe classifier; fallback decision | Recommendation only, `requires_confirmation=True`, never auto-applied; insufficient data never triggers fallback |
| Vodka | `div4/vodka.py` | Provenance/pipeline model | Patch records require source/author/base/result hashes; dependency ordering, cycle and hash-continuity verification; mesh stage pipeline with vertex/index bounds and degenerate-triangle count | No real binaries or game files patched; opt-in patches are never enabled by the model |
| ScarlettCompat | `div4/scarlett.py` | Bounds/registry model | Synthetic PE parser (MZ/PE signatures, section table, data directories, raw-data bounds, RVA→offset with virtual-tail rejection); API coverage registry (implemented/stub/missing, conflict detection, gaps) | Synthetic bytes only; unregistered API reads as missing, not assumed implemented |

## Verification

`python3 -m compileall div4 tests` clean; unittest suite covers happy paths
plus the failure modes each contract exists to catch (bounds, staleness,
unresolved calibration, silent-fallback refusal, chain discontinuity,
PE truncation/overflow). Synthetic results prove model behavior only, not
hardware or game behavior.
