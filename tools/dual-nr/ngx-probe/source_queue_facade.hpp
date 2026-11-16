#pragma once
// Included in the source implementation after its common hook/error helpers.
// Observe queues that the application/plugins actually create; create no probe.
using SourceQueueCreate=HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*,const D3D12_COMMAND_QUEUE_DESC*,REFIID,void**);
SourceQueueCreate original_application_queue_create=nullptr;
continuation::Execute original_application_execute=nullptr;
void STDMETHODCALLTYPE ApplicationExecute(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList*const* commands) {
    continuation::ApplicationSubmissionScope scope(queue,count,commands);
    original_application_execute(queue,count,commands);
}
void InstallApplicationQueue(ID3D12CommandQueue* queue) {
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> native;
    const auto unwrapped=queue->QueryInterface(continuation::unwrapped_object,reinterpret_cast<void**>(native.GetAddressOf()));
    if(unwrapped==E_NOINTERFACE || native.Get()==queue)return;
    continuation::Check(unwrapped,"source public queue identity");
    std::scoped_lock lock(hook_mutex);
    if(original_application_execute)return;
    auto table=*reinterpret_cast<void***>(queue);void* trampoline=nullptr;
    if(!HookStatus(MH_CreateHook(table[10],reinterpret_cast<void*>(&ApplicationExecute),&trampoline),"public queue ExecuteCommandLists hook"))return;
    original_application_execute=reinterpret_cast<continuation::Execute>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[10]),"public queue ExecuteCommandLists enable"))return;
    if(HookStatus(MH_ApplyQueued(),"public queue submission boundary"))Write("source_application_queue_hook_enabled",",\"native_and_public_views\":true,\"probe_created\":false");
}
HRESULT STDMETHODCALLTYPE ApplicationQueueCreate(ID3D12Device* device,const D3D12_COMMAND_QUEUE_DESC* desc,REFIID id,void** output) {
    const auto result=original_application_queue_create(device,desc,id,output);
    if(SUCCEEDED(result) && output && *output) {
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
        if(SUCCEEDED(static_cast<IUnknown*>(*output)->QueryInterface(IID_PPV_ARGS(&queue))))InstallApplicationQueue(queue.Get());
    }
    return result;
}
void ObserveApplicationFactory(ID3D12Device* device) {
    if(!continuation::enabled)return;
    std::scoped_lock lock(hook_mutex);
    if(original_application_queue_create)return;
    auto table=*reinterpret_cast<void***>(device);void* trampoline=nullptr;
    if(!HookStatus(MH_CreateHook(table[8],reinterpret_cast<void*>(&ApplicationQueueCreate),&trampoline),"public device queue factory hook"))return;
    original_application_queue_create=reinterpret_cast<SourceQueueCreate>(trampoline);
    if(!HookStatus(MH_QueueEnableHook(table[8]),"public device queue factory enable"))return;
    HookStatus(MH_ApplyQueued(),"public device queue factory boundary");
}
