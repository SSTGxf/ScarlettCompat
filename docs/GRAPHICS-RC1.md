# Graphics RC1

## Implemented code (Windows validation pending)

- `sc_scalar_lift`: uses the existing GFX10 stream decoder to lower a
  self-contained scalar fragment to compute HLSL. Supports s_mov_b32,
  s_add_u32, s_nop 0, and s_endpgm 0; general scalar registers 0..101,
  integer inline constants and literal dwords. Undefined inputs, special
  registers, unsupported operations, trailing data and truncated streams
  are rejected. The explicitly synthetic ABI writes s0 to UAV u0.
  This is not a whole-console-shader translator; it has no guest resource,
  wave, vector, export or control-flow mapping.
- `sc_create_lifted_compute`: emits desktop DXIL via the existing compiler
  backend, creates a fresh desktop root signature and compute PSO. Never
  forwards an unknown console PSO or shader blob.
- `sc_dispatch_shared_buffer`: synchronous staged CPU-to-GPU-to-CPU
  buffer transfers using upload/default/readback heaps, explicit D3D12
  transitions and a completion fence. Supports up to 64 MiB; caller must
  provide a matching, bounds-safe shader. This is a discrete GPU staging
  bridge, not unified virtual addressing, physical page aliasing, or
  transparent coherence. It is a test-process-only API pending device-loss
  and asynchronous lifetime work.

## Build and run

From an interactive Windows x64 desktop:

```bat
build_graphics_rc.bat
```

Requires Visual Studio 2022, a Windows SDK, DXC discoverable by the existing
DXIL emitter, and an SM6.0-capable D3D12 adapter. The test selects the default
adapter. It runs in a separate watchdog-controlled process (120 s).
The expected results are scalar rejection tests passing, followed by four
GPU checks: 142, unsigned wraparound, a one-word read/modify/write, and an
exact 256-word readback comparison. These are expected results, not recorded
measurements. Run the normal build.bat suite separately.

## Not yet integrated

The existing guest layer and PSO slots are unchanged. In particular, slot
86 must not forward the original stream (see SLOT86-ROOT-CAUSE.md). Next
steps are validated ABI mapping, general shader instruction semantics, resource
and descriptor translation, graphics PSOs, and unified memory page mapping
with correct queue/fence ownership. Real-title compatibility remains unproven.
