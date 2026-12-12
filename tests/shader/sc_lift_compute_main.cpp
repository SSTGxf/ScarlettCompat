#include "shader/sc_scalar_lift.h"
#include "shader/sc_host_compute.h"
#include <cstdio>
#include <cstring>

using namespace sc;
using Microsoft::WRL::ComPtr;

int main() {
    // GFX10 s_mov_b32 s1,100 (literal), s_add_u32 s0,s1,42,
    // s_endpgm. Explicit fixture for the isolated scalar ABI.
    const uint32_t code[] = {0xbe8103ffu,100u,0x8000aa01u,0xbf810000u};
    const auto lift = sc_lift_scalar_compute(code, sizeof(code));
    if (!lift.ok || lift.hlsl.find("s0 = s1 + 42u") == std::string::npos) {
        std::fprintf(stderr, "lift failed: %s at %u\n", lift.error.c_str(), lift.stop_offset);
        return 1;
    }
    const uint32_t unknown[] = {0xbf820000u,0xbf810000u};
    const uint32_t uninitialized[] = {0xbe800301u,0xbf810000u};
    const uint32_t special[] = {0xbee80380u,0xbf810000u};
    const uint32_t wrap[] = {0xbe8103ffu,0xffffffffu,0x80008101u,0xbf810000u};
    if (sc_lift_scalar_compute(unknown,sizeof(unknown)).ok ||
        sc_lift_scalar_compute(uninitialized,sizeof(uninitialized)).ok ||
        sc_lift_scalar_compute(special,sizeof(special)).ok ||
        sc_lift_scalar_compute(code,sizeof(code)-4).ok ||
        sc_lift_scalar_compute(code,3).ok ||
        !sc_lift_scalar_compute(wrap,sizeof(wrap)).ok) {
        std::fprintf(stderr,"scalar rejection/wrap tests failed\n");
        return 1;
    }
    std::puts("Scalar lift and rejection cases PASS");
    ComPtr<ID3D12Device> device;
    HRESULT hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device));
    if (FAILED(hr)) {
        std::fprintf(stderr,"D3D12CreateDevice failed: %08lx\n", static_cast<unsigned long>(hr));
        return 1;
    }
    D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_0};
    hr = device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&model,sizeof(model));
    if (FAILED(hr) || model.HighestShaderModel < D3D_SHADER_MODEL_6_0) {
        std::fprintf(stderr,"DXIL SM6.0 unavailable\n");
        return 1;
    }
    auto backend = sc_dxil_backend::create({6,0});
    if (!backend) return 1;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pso;
    std::string diagnostic;
    auto check = [&](const std::string& hlsl, uint32_t input, uint32_t expected) {
        HRESULT result = sc_create_lifted_compute(device.Get(),*backend,hlsl,root,pso,diagnostic);
        if (FAILED(result)) {
            std::fprintf(stderr,"PSO failed: %08lx %s\n",static_cast<unsigned long>(result),diagnostic.c_str());
            return false;
        }
        uint32_t output = 0xdeadbeef;
        result = sc_dispatch_shared_uint(device.Get(),root.Get(),pso.Get(),input,&output);
        if (FAILED(result) || output != expected) {
            std::fprintf(stderr,"dispatch: hr=%08lx output=%u expected=%u\n",
                         static_cast<unsigned long>(result),output,expected);
            return false;
        }
        return true;
    };
    if (!check(lift.hlsl,0,142) ||
        !check(sc_lift_scalar_compute(wrap,sizeof(wrap)).hlsl,0,0) ||
        !check("RWStructuredBuffer<uint> result : register(u0);"
               "[numthreads(1,1,1)] void main(){result[0] = result[0]*3u+1u;}",17,52))
        return 1;
    std::puts("DXIL compute PSO / GPU readback / CPU-GPU-CPU bridge: 3/3 PASS");
    return 0;
}
