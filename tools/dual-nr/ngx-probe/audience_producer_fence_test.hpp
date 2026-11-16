#pragma once
#include "audience_producer_fence.hpp"

void AudienceProducerFenceTest() {
    Gpu gpu;
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> immediate;
    Check(D3D11CreateDevice(gpu.adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&immediate),"audience fence test D3D11");
    ComPtr<ID3D11Device5> device5;ComPtr<ID3D11DeviceContext4> context;
    Check(device.As(&device5),"audience fence test device5");Check(immediate.As(&context),"audience fence test context4");
    ComPtr<ID3D12Fence> first,second,finished;
    Check(gpu.device->CreateFence(1,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&first)),"audience fence test first");
    Check(gpu.device->CreateFence(3794,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&second)),"audience fence test second");
    Check(gpu.device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&finished)),"audience fence test finished");
    ngx_source::AudienceProducerFence producer,completion;
    if(!producer.Bind(gpu.device.Get(),first.Get(),device.Get()) || producer.shared->GetCompletedValue()!=1)
        throw std::runtime_error("Audience initial producer fence mismatch");
    const auto original=producer.shared.Get();
    if(producer.Bind(gpu.device.Get(),first.Get(),device.Get()) || producer.shared.Get()!=original)
        throw std::runtime_error("Audience unchanged producer fence reopened");
    if(!producer.Bind(gpu.device.Get(),second.Get(),device.Get()) || producer.shared->GetCompletedValue()!=3794 || first->GetCompletedValue()!=1)
        throw std::runtime_error("Audience producer switch retained the retired timeline");
    completion.Bind(gpu.device.Get(),finished.Get(),device.Get());
    // A GPU wait must complete on the new timeline without advancing the old one.
    Check(context->Wait(producer.shared.Get(),3794),"audience rebound GPU wait");
    Check(context->Signal(completion.shared.Get(),1),"audience rebound GPU completion");context->Flush();
    WaitFence(finished.Get(),1,gpu.event,GetTickCount64()+5000);
    if(first->GetCompletedValue()!=1 || FAILED(gpu.device->GetDeviceRemovedReason()))
        throw std::runtime_error("Audience fence switch changed the old producer or lost the device");
    std::cout<<"{\"audienceProducerFenceTest\":true,\"oldValue\":1,\"newValue\":3794,\"repeatedBindReused\":true,\"gpuWaitCompleted\":true}"<<std::endl;
}
