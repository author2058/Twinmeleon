#include "host_contract.hpp"
#include <fstream>
#include <thread>
#include <iterator>

void Require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::string Read(const std::filesystem::path& file){std::ifstream input(file,std::ios::binary);return {std::istreambuf_iterator<char>(input),{}};}
struct Fence final:ID3D12Fence {
    enum class Behavior{complete,remove,wake_early,setup_failure};
    Behavior behavior=Behavior::complete;UINT64 value=0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void** out)override{*out=nullptr;return E_NOINTERFACE;}
    ULONG STDMETHODCALLTYPE AddRef()override{return 1;}
    ULONG STDMETHODCALLTYPE Release()override{return 1;}
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID,UINT*,void*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID,UINT,const void*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID,const IUnknown*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID,void** out)override{*out=nullptr;return E_NOINTERFACE;}
    UINT64 STDMETHODCALLTYPE GetCompletedValue()override{return value;}
    HRESULT STDMETHODCALLTYPE SetEventOnCompletion(UINT64 target,HANDLE event)override {
        if(behavior==Behavior::setup_failure)return E_INVALIDARG;
        if(behavior==Behavior::complete)value=target;
        else if(behavior==Behavior::remove)value=UINT64_MAX;
        SetEvent(event);return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Signal(UINT64 target)override{value=target;return S_OK;}
};
void FenceContracts() {
    const auto event=CreateEventW(nullptr,FALSE,FALSE,nullptr);Require(event!=nullptr,"Fence event");
    Fence fence;ngx_host::WaitFence(&fence,7,event,0);Require(fence.value==7,"Completed fence was rejected");
    for(const auto behavior:{Fence::Behavior::remove,Fence::Behavior::wake_early,Fence::Behavior::setup_failure}) {
        fence.value=0;fence.behavior=behavior;bool failed=false;
        try{ngx_host::WaitFence(&fence,8,event,0);}catch(const std::runtime_error& error){failed=true;const std::string text=error.what();
            if(behavior==Fence::Behavior::remove)Require(text.find("removed during")!=std::string::npos,"Removal lost its cause");
            if(behavior==Fence::Behavior::setup_failure)Require(text.find("HRESULT=2147942487")!=std::string::npos,"Setup HRESULT was masked");}
        Require(failed,"Aborted/incomplete fence was accepted");
    }
    CloseHandle(event);
}
void QueueContracts() {
    namespace gpu=twmn_gpu_shutdown;
    auto* queue=reinterpret_cast<ID3D12CommandQueue*>(uintptr_t{0x1234});
    auto* unknown=reinterpret_cast<ID3D12CommandQueue*>(uintptr_t{0x5678});
    auto& state=gpu::State();
    {std::scoped_lock lock(state.mutex);gpu::Queue row;row.address=0x1234;row.identity=1;row.known=true;state.live.emplace(row.address,row);}
    gpu::Submitted(unknown,1);Require(state.unknown.empty(),"Normal rendering accumulated diagnostic state");
    {
        gpu::Window window;
        for(unsigned i=0;i<1000;++i)gpu::Submitted(queue,2);
        {gpu::Window nested;gpu::Submitted(queue,1);Require(state.live.at(0x1234).submits==1001,"Nested shutdown reset progress");}
        gpu::Submitted(unknown,3);
        Require(state.live.at(0x1234).lists==2001,"Command-list count");
        Require(!state.unknown.at(0x5678).known,"Unknown lifetime was presented as tracked");
        gpu::Forget(queue);Require(state.live.empty()&&state.retired.size()==1,"Destroyed queue stayed live");
        gpu::Checkpoint("test","after_queue_retirement",nullptr);
    }
    const auto before=state.unknown.at(0x5678).submits;gpu::Submitted(unknown,1);
    Require(state.unknown.at(0x5678).submits==before,"Closed diagnostic window still collected submits");
    {gpu::Window next;Require(state.unknown.empty()&&state.retired.empty(),"New shutdown retained old identities");}
}
void CrashChild(const std::filesystem::path& root) {
    Require(twinmeleon::logging::Configure(root,"hard-exit"),"Child logger");
    Sleep(500); // Required process-action interval, before the durable write.
    Require(twinmeleon::logging::Checkpoint(twinmeleon::logging::Level::info,"{\"event\":\"shutdown_checkpoint_test\",\"phase\":\"before_external_close\"}"),"Child checkpoint");
    TerminateProcess(GetCurrentProcess(),0); // No logger shutdown/destructors.
    throw std::runtime_error("Self termination returned");
}
void CrashPersistence(const std::filesystem::path& root) {
    wchar_t image[32768]{};Require(GetModuleFileNameW(nullptr,image,32768)!=0,"Own image");
    auto command=L"\""+std::wstring(image)+L"\" --crash-child \""+root.native()+L"\"";
    STARTUPINFOW startup{sizeof(startup)};PROCESS_INFORMATION child{};
    Sleep(500);Require(CreateProcessW(image,command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child)!=FALSE,"Child start");
    CloseHandle(child.hThread);Sleep(500);
    Require(WaitForSingleObject(child.hProcess,10000)==WAIT_OBJECT_0,"Child did not exit");
    DWORD result=1;Require(GetExitCodeProcess(child.hProcess,&result)!=FALSE&&result==0,"Child failed");CloseHandle(child.hProcess);
    std::string text;for(const auto& file:std::filesystem::directory_iterator(root))if(file.path().extension()==L".jsonl")text+=Read(file.path());
    Require(text.find("before_external_close")!=std::string::npos,"Hard exit lost durable checkpoint");
}
int wmain(int argc,wchar_t** argv) {
    try {
        if(argc==3 && std::wstring_view(argv[1])==L"--crash-child"){CrashChild(argv[2]);return 2;}
        Require(argc==2,"Expected project Temp test directory");
        const auto root=std::filesystem::absolute(argv[1])/(L"shutdown-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(root);
        Require(twinmeleon::logging::Configure(root/L"normal","shutdown-test"),"Logger configure");
        twmn_gpu_shutdown::Checkpoint("test","immediate_visibility",nullptr);
        Require(Read(twinmeleon::logging::File()).find("immediate_visibility")!=std::string::npos,"Checkpoint returned before file write");
        FenceContracts();QueueContracts();
        twinmeleon::logging::Shutdown();
        std::string text;for(const auto& file:std::filesystem::directory_iterator(root/L"normal"))if(file.path().extension()==L".jsonl")text+=Read(file.path());
        Require(text.find("\"global_gpu_idle_proven\":false")!=std::string::npos,"Snapshot overclaimed GPU completion");
        Require(text.find("\"retired\":true")!=std::string::npos,"Queue retirement missing");
        size_t count=0,at=0;while((at=text.find("\"event\":\"gpu_shutdown_first_submission\"",at))!=std::string::npos){++count;++at;}
        Require(count==2,"Submission logging was not once per queue per shutdown window");
        Require(text.find("gpu_fence_wait_failed")!=std::string::npos,"Fence failure missing from ordinary logs");
        CrashPersistence(root/L"crash");
        std::cout<<"shutdown diagnostics tests passed; evidence="<<root.string()<<std::endl;return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<std::endl;return 1;}
}
