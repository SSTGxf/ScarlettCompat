#include "shader/sc_host_compute.h"
#include <cstring>

namespace sc {
using Microsoft::WRL::ComPtr;

HRESULT sc_create_lifted_compute(ID3D12Device* device, sc_dxil_backend& backend,
    const std::string& hlsl, ComPtr<ID3D12RootSignature>& root,
    ComPtr<ID3D12PipelineState>& pso, std::string& diagnostic) {
    root.Reset(); pso.Reset(); diagnostic.clear();
    if (!device || hlsl.empty()) return E_INVALIDARG;
    sc_backend_shader shader;
    if (!backend.compile(sc_stage::compute, hlsl, "main", shader) ||
        !shader.ok || !shader.container_ok || shader.dxil.empty()) {
        diagnostic = shader.log;
        return E_FAIL;
    }
    D3D12_ROOT_PARAMETER param{};
    param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
    param.Descriptor.ShaderRegister = 0;
    param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    D3D12_ROOT_SIGNATURE_DESC rs{};
    rs.NumParameters = 1;
    rs.pParameters = &param;
    ComPtr<ID3DBlob> blob, errors;
    HRESULT hr = D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1,
                                             &blob, &errors);
    if (FAILED(hr)) {
        if (errors) diagnostic.assign(static_cast<const char*>(errors->GetBufferPointer()),
                                     errors->GetBufferSize());
        return hr;
    }
    ComPtr<ID3D12RootSignature> localRoot;
    hr = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                      IID_PPV_ARGS(&localRoot));
    if (FAILED(hr)) return hr;
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = localRoot.Get();
    desc.CS = {shader.dxil.data(), shader.dxil.size()};
    ComPtr<ID3D12PipelineState> localPso;
    hr = device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&localPso));
    if (FAILED(hr)) return hr;
    root = localRoot; pso = localPso;
    return S_OK;
}

static HRESULT MakeBuffer(ID3D12Device* device, D3D12_HEAP_TYPE type,
    D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags, size_t bytes,
    ComPtr<ID3D12Resource>& out) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = type;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = bytes;
    desc.Height = 1;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = flags;
    return device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                            state, nullptr, IID_PPV_ARGS(&out));
}
static void Transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                       D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    list->ResourceBarrier(1, &barrier);
}
HRESULT sc_dispatch_shared_buffer(ID3D12Device* device, ID3D12RootSignature* root,
    ID3D12PipelineState* pso, const uint32_t* input, uint32_t* output,
    size_t wordCount, uint32_t groupCount) {
    if (!device || !root || !pso || !input || !output || !wordCount ||
        wordCount > (64u * 1024u * 1024u / sizeof(uint32_t)) ||
        !groupCount || groupCount > D3D12_CS_DISPATCH_MAX_THREAD_GROUPS_PER_DIMENSION)
        return E_INVALIDARG;
    const size_t bytes = wordCount * sizeof(uint32_t);
    ComPtr<ID3D12Resource> upload, gpu, readback;
    HRESULT hr = MakeBuffer(device, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ,
                            D3D12_RESOURCE_FLAG_NONE, bytes, upload);
    if (FAILED(hr)) return hr;
    hr = MakeBuffer(device, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST,
                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, bytes, gpu);
    if (FAILED(hr)) return hr;
    hr = MakeBuffer(device, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST,
                    D3D12_RESOURCE_FLAG_NONE, bytes, readback);
    if (FAILED(hr)) return hr;
    void* ptr = nullptr;
    D3D12_RANGE none{0,0}, word{0,bytes};
    hr = upload->Map(0, &none, &ptr);
    if (FAILED(hr)) return hr;
    std::memcpy(ptr, input, bytes);
    upload->Unmap(0, &word);
    ComPtr<ID3D12CommandQueue> queue;
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr = device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
    if (FAILED(hr)) return hr;
    ComPtr<ID3D12CommandAllocator> allocator;
    hr = device->CreateCommandAllocator(qd.Type, IID_PPV_ARGS(&allocator));
    if (FAILED(hr)) return hr;
    ComPtr<ID3D12GraphicsCommandList> list;
    hr = device->CreateCommandList(0, qd.Type, allocator.Get(), pso, IID_PPV_ARGS(&list));
    if (FAILED(hr)) return hr;
    ComPtr<ID3D12Fence> fence;
    hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    if (FAILED(hr)) return hr;
    list->CopyBufferRegion(gpu.Get(), 0, upload.Get(), 0, bytes);
    Transition(list.Get(), gpu.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
               D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    list->SetComputeRootSignature(root);
    list->SetComputeRootUnorderedAccessView(0, gpu->GetGPUVirtualAddress());
    list->Dispatch(groupCount,1,1);
    Transition(list.Get(), gpu.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
               D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyBufferRegion(readback.Get(), 0, gpu.Get(), 0, bytes);
    hr = list->Close();
    if (FAILED(hr)) return hr;
    // Register before submitting. The synchronous caller must run in a
    // watchdog-controlled test process; do not release resources mid-flight.
    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event) return HRESULT_FROM_WIN32(GetLastError());
    hr = fence->SetEventOnCompletion(1, event);
    if (FAILED(hr)) { CloseHandle(event); return hr; }
    ID3D12CommandList* lists[] = {list.Get()};
    queue->ExecuteCommandLists(1, lists);
    hr = queue->Signal(fence.Get(), 1);
    if (SUCCEEDED(hr)) {
        // Poll device status as well: removal can otherwise leave an infinite wait.
        for (;;) {
            DWORD wait = WaitForSingleObject(event, 1000);
            HRESULT removed = device->GetDeviceRemovedReason();
            if (FAILED(removed)) { hr = removed; break; }
            if (wait == WAIT_OBJECT_0) break;
            if (wait == WAIT_FAILED) { hr = HRESULT_FROM_WIN32(GetLastError()); break; }
        }
    }
    CloseHandle(event);
    if (FAILED(hr)) return hr;
    if (fence->GetCompletedValue() != 1) return E_FAIL;
    hr = readback->Map(0, &word, &ptr);
    if (FAILED(hr)) return hr;
    std::memcpy(output, ptr, bytes);
    readback->Unmap(0, &none);
    return S_OK;
}
HRESULT sc_dispatch_shared_uint(ID3D12Device* device, ID3D12RootSignature* root,
    ID3D12PipelineState* pso, uint32_t input, uint32_t* output) {
    return sc_dispatch_shared_buffer(device, root, pso, &input, output, 1, 1);
}
}
