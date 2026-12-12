#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include "shader/sc_dxil_backend.h"

namespace sc {
// Desktop-only PSO creation. Shader bytecode must be compiler-produced
// for this device, never the original guest pipeline stream.
HRESULT sc_create_lifted_compute(ID3D12Device* device, sc_dxil_backend& backend,
    const std::string& hlsl,
    Microsoft::WRL::ComPtr<ID3D12RootSignature>& root,
    Microsoft::WRL::ComPtr<ID3D12PipelineState>& pso, std::string& diagnostic);

// A discrete-GPU buffer bridge for a synchronous compute dispatch.
// CPU input/output is explicitly copied through upload and readback heaps;
// no arbitrary guest VA aliasing, texture support or persistent mapping.
// Caller supplies a shader with an in-bounds root UAV access contract.
HRESULT sc_dispatch_shared_buffer(ID3D12Device* device, ID3D12RootSignature* root,
    ID3D12PipelineState* pso, const uint32_t* input, uint32_t* output,
    size_t wordCount, uint32_t groupCount);
HRESULT sc_dispatch_shared_uint(ID3D12Device* device, ID3D12RootSignature* root,
    ID3D12PipelineState* pso, uint32_t input, uint32_t* output);
}
