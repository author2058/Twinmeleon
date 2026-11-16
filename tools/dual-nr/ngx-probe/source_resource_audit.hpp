#pragma once
#include <windows.h>
#include <d3d12.h>
#include <d3d11.h>
#include <reshade.hpp>
#include <string>
#include <sstream>
#include <array>
#include <mutex>
#include <unordered_set>
#include <map>
#include <wrl/client.h>
#include "../diagnostic_logging.hpp"
#include "observation_readback_diagnostics.hpp"

// Explicit, bounded metadata diagnostic for resources outside NGX parameters.
// Does not allocate/copy GPU resources or change a plugin's processing.
namespace ngx_resource_audit {
inline bool enabled=false;
inline bool contract_reported=false;
inline void(*emit)(const char*,const std::string&)=nullptr;
inline constexpr uint64_t buffer_bytes=128,texture_pixels=256;
inline std::mutex copied_mutex;
inline std::unordered_set<uint64_t> copied_sources;
struct RepeatedUse { uint64_t count=0,reported=0,first_tick=0,last_tick=0; };
inline std::mutex use_mutex;
inline std::map<std::array<uint64_t,5>,RepeatedUse> repeated_uses;
// Preserve the first call detail and address-keyed totals instead of spending the
// finite trace budget on identical scan reads/barriers before the menu appears.
inline bool FirstUse(std::array<uint64_t,5> key) {
    std::scoped_lock lock(use_mutex);auto& use=repeated_uses[key];
    use.last_tick=GetTickCount64();if(!use.count)use.first_tick=use.last_tick;
    return ++use.count==1;
}
inline void FlushUses() {
    std::scoped_lock lock(use_mutex);
    for(auto& [key,use]:repeated_uses)if(use.count!=use.reported) {
        emit("source_resource_audit_use_summary",
        ",\"resource\":"+std::to_string(key[1])+",\"kind\":"+std::to_string(key[0])
        +",\"arguments\":["+std::to_string(key[2])+','+std::to_string(key[3])+','+std::to_string(key[4])+']'
        +",\"count\":"+std::to_string(use.count)+",\"first_tick\":"+std::to_string(use.first_tick)+",\"last_tick\":"+std::to_string(use.last_tick));
        use.reported=use.count;
    }
}
inline void Present(reshade::api::command_queue*,reshade::api::swapchain*,const reshade::api::rect*,const reshade::api::rect*,uint32_t,const reshade::api::rect*) {
    if(!enabled || !twmn_diagnostics::Detailed())return;
    static std::atomic<uint64_t> last=0;const auto now=GetTickCount64();auto previous=last.load();
    if(now-previous>=5000 && last.compare_exchange_strong(previous,now))FlushUses();
}
inline std::string Quoted(const std::string& value) {
    std::string out="\"";
    for(unsigned char c:value) {
        if(c=='"' || c=='\\') {out+='\\';out+=static_cast<char>(c);}
        else if(c<32) {char encoded[7]{};sprintf_s(encoded,"\\u%04x",c);out+=encoded;}
        else out+=static_cast<char>(c);
    }
    return out+'"';
}
inline std::string Utf8(const wchar_t* text,int length) {
    if(!length)return {};
    const int bytes=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,length,nullptr,0,nullptr,nullptr);
    if(!bytes)return {};
    std::string out(bytes,'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text,length,out.data(),bytes,nullptr,nullptr);
    return out;
}
inline bool Api(reshade::api::device* device) {
    const auto api=device->get_api();
    return api==reshade::api::device_api::d3d11 || api==reshade::api::device_api::d3d12;
}
inline bool SmallUav(const reshade::api::resource_desc& desc) {
    if((desc.usage & reshade::api::resource_usage::unordered_access)==reshade::api::resource_usage::undefined)return false;
    if(desc.type==reshade::api::resource_type::buffer)return desc.buffer.size && desc.buffer.size<=buffer_bytes;
    return desc.type==reshade::api::resource_type::texture_2d && desc.texture.width && desc.texture.height &&
        uint64_t(desc.texture.width)*desc.texture.height<=texture_pixels;
}
template<class T> inline std::string NativeName(T* resource) {
    std::array<wchar_t,512> text{};UINT bytes=static_cast<UINT>(sizeof(text));
    const auto result=resource->GetPrivateData(WKPDID_D3DDebugObjectNameW,&bytes,text.data());
    if(FAILED(result) || bytes>sizeof(text) || bytes%sizeof(wchar_t))return ",\"debug_name\":null,\"debug_name_hresult\":"+std::to_string(result);
    auto chars=bytes/sizeof(wchar_t);if(chars && !text[chars-1])--chars;
    const auto name=Utf8(text.data(),static_cast<int>(chars));
    return ",\"debug_name\":"+Quoted(name)+",\"debug_name_encoding_valid\":"+(chars && name.empty()?"false":"true");
}
inline std::string Name(reshade::api::device* device,reshade::api::resource resource) {
    // Only the native COM debug-name query differs between the APIs.
    return device->get_api()==reshade::api::device_api::d3d12
        ? NativeName(reinterpret_cast<ID3D12Object*>(resource.handle))
        : NativeName(reinterpret_cast<ID3D11DeviceChild*>(resource.handle));
}
inline std::string Stack(unsigned limit=10) {
    void* frames[32]{};const auto count=CaptureStackBackTrace(1,std::min(limit,32u),frames,nullptr);
    std::ostringstream out;out<<",\"callers\":[";
    for(USHORT i=0;i<count;++i) {
        if(i)out<<',';
        HMODULE module=nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(frames[i]),&module);
        std::array<wchar_t,32768> path{};const auto length=module?GetModuleFileNameW(module,path.data(),static_cast<DWORD>(path.size())):0;
        std::wstring_view name(path.data(),length<path.size()?length:0);
        const auto separator=name.find_last_of(L"/\\");if(separator!=std::wstring_view::npos)name.remove_prefix(separator+1);
        out<<"{\"module\":"<<Quoted(Utf8(name.data(),static_cast<int>(name.size())))
            <<",\"path\":"<<Quoted(Utf8(path.data(),static_cast<int>(length<path.size()?length:0)))
            <<",\"offset\":"<<(module?reinterpret_cast<uintptr_t>(frames[i])-reinterpret_cast<uintptr_t>(module):0)<<'}';
    }
    return out.str()+']';
}
inline std::string Methods(ID3D12Device* device) {
    auto table=*reinterpret_cast<void***>(device);
    return ",\"device\":"+std::to_string(reinterpret_cast<uintptr_t>(device))
        +",\"committed_method\":"+std::to_string(reinterpret_cast<uintptr_t>(table[27]))
        +",\"placed_method\":"+std::to_string(reinterpret_cast<uintptr_t>(table[29]));
}
inline void Device(reshade::api::device* device) {
    if(enabled && !contract_reported) {
        contract_reported=true;
        emit("source_resource_audit_contract",",\"enabled\":true,\"metadata_only\":true,\"gpu_readback\":false,\"max_buffer_bytes\":128,\"max_texture_pixels\":256,\"scope\":\"small_uav_public_creation_view_copy\",\"resource_supply\":false");
    }
    if(enabled && device->get_api()==reshade::api::device_api::d3d12)
        emit("source_resource_audit_device",Methods(reinterpret_cast<ID3D12Device*>(device->get_native())));
}
inline std::string Description(reshade::api::device* device,reshade::api::resource resource,const reshade::api::resource_desc& desc) {
    std::ostringstream out;out<<",\"api\":"<<static_cast<unsigned>(device->get_api())<<",\"resource\":"<<resource.handle
        <<",\"type\":"<<static_cast<unsigned>(desc.type)<<",\"usage\":"<<static_cast<unsigned>(desc.usage)
        <<",\"heap\":"<<static_cast<unsigned>(desc.heap)<<",\"flags\":"<<static_cast<unsigned>(desc.flags);
    if(desc.type==reshade::api::resource_type::buffer)out<<",\"bytes\":"<<desc.buffer.size<<",\"stride\":"<<desc.buffer.structured.stride;
    else out<<",\"width\":"<<desc.texture.width<<",\"height\":"<<desc.texture.height<<",\"format\":"<<static_cast<unsigned>(desc.texture.format);
    return out.str()+Name(device,resource);
}
inline void RawCreated(IUnknown* returned,const D3D12_RESOURCE_DESC* desc,D3D12_RESOURCE_STATES state,const char* kind) {
    if(!enabled || !twmn_diagnostics::Detailed() || !returned || !desc || !(desc->Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))return;
    const bool buffer=desc->Dimension==D3D12_RESOURCE_DIMENSION_BUFFER && desc->Width && desc->Width<=buffer_bytes;
    const bool texture=desc->Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc->Width && desc->Height && desc->Width*desc->Height<=texture_pixels;
    if(!buffer && !texture)return;
    const auto last_error=GetLastError();
    Microsoft::WRL::ComPtr<ID3D12Resource> resource;
    const auto queried=returned->QueryInterface(IID_PPV_ARGS(&resource));
    if(SUCCEEDED(queried)) {
        std::ostringstream out;out<<",\"api\":"<<static_cast<unsigned>(reshade::api::device_api::d3d12)
            <<",\"resource\":"<<reinterpret_cast<uintptr_t>(resource.Get())<<",\"creation_kind\":"<<Quoted(kind)
            <<",\"native_dimension\":"<<static_cast<unsigned>(desc->Dimension)<<",\"native_flags\":"<<static_cast<unsigned>(desc->Flags)
            <<",\"initial_state\":"<<static_cast<unsigned>(state)<<",\"width\":"<<desc->Width<<",\"height\":"<<desc->Height
            <<",\"format\":"<<static_cast<unsigned>(desc->Format)<<NativeName(resource.Get());
        emit("source_resource_audit_raw_create",out.str()+Stack());
    } else emit("source_resource_audit_raw_create",",\"query_resource_hresult\":"+std::to_string(queried));
    SetLastError(last_error);
}
inline void CounterView(ID3D12Resource* resource,ID3D12Resource* counter,const D3D12_UNORDERED_ACCESS_VIEW_DESC* view) {
    if(!enabled || !twmn_diagnostics::Detailed() || !counter)return;
    const auto desc=counter->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER || desc.Width>buffer_bytes)return;
    emit("source_resource_audit_counter_view",",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(counter))
        +",\"main_resource\":"+std::to_string(reinterpret_cast<uintptr_t>(resource))+",\"bytes\":"+std::to_string(desc.Width)
        +",\"counter_offset\":"+std::to_string(view && view->ViewDimension==D3D12_UAV_DIMENSION_BUFFER?view->Buffer.CounterOffsetInBytes:0)+Stack());
}
inline void Resource(reshade::api::device* device,const reshade::api::resource_desc& desc,const reshade::api::subresource_data* data,
    reshade::api::resource_usage state,reshade::api::resource resource) {
    if(!enabled || !twmn_diagnostics::Detailed() || !Api(device) || !SmallUav(desc))return;
    emit("source_resource_audit_create",Description(device,resource,desc)+",\"initial_usage\":"+std::to_string(static_cast<unsigned>(state))
        +",\"initial_data\":"+(data?"true":"false")
        +(device->get_api()==reshade::api::device_api::d3d12 && desc.type==reshade::api::resource_type::buffer
          ? ",\"gpu_address\":"+std::to_string(reinterpret_cast<ID3D12Resource*>(resource.handle)->GetGPUVirtualAddress()):"")+Stack());
}
inline void View(reshade::api::device* device,reshade::api::resource resource,reshade::api::resource_usage usage,
    const reshade::api::resource_view_desc& view,reshade::api::resource_view handle) {
    if(!enabled || !twmn_diagnostics::Detailed() || !Api(device) || !resource.handle || usage!=reshade::api::resource_usage::unordered_access)return;
    const auto desc=device->get_resource_desc(resource);if(!SmallUav(desc))return;
    std::ostringstream out;out<<Description(device,resource,desc)<<",\"view\":"<<handle.handle
        <<",\"view_type\":"<<static_cast<unsigned>(view.type)<<",\"view_format\":"<<static_cast<unsigned>(view.format);
    if(desc.type==reshade::api::resource_type::buffer) {
        out<<",\"view_offset\":"<<view.buffer.offset;
        if(view.format==reshade::api::format::unknown)out<<",\"view_stride\":"<<view.buffer.structured.stride<<",\"view_count\":"<<view.buffer.structured.count;
        else out<<",\"view_bytes\":"<<view.buffer.size;
    }
    emit("source_resource_audit_view",out.str()+Stack());
}
inline bool Copy(reshade::api::command_list* commands,reshade::api::resource source,uint64_t offset,
    reshade::api::resource destination,uint64_t destination_offset,uint64_t bytes) {
    if(!enabled || !twmn_diagnostics::Detailed() || !source.handle || !Api(commands->get_device()))return false;
    const auto device=commands->get_device();const auto desc=device->get_resource_desc(source);
    if(destination.handle) {
        const auto target=device->get_resource_desc(destination);
        if(SmallUav(target))emit("source_resource_audit_write",Description(device,destination,target)
            +",\"operation\":\"copy_buffer_region\",\"commands\":"+std::to_string(commands->get_native())
            +",\"source\":"+std::to_string(source.handle)+",\"source_offset\":"+std::to_string(offset)
            +",\"destination_offset\":"+std::to_string(destination_offset)+",\"copy_bytes\":"+std::to_string(bytes)+Stack());
    }
    if(!SmallUav(desc))return false;
    if(!FirstUse({0,source.handle,offset,destination.handle,bytes}))return false;
    bool first=false;{std::scoped_lock lock(copied_mutex);first=copied_sources.insert(source.handle).second;}
    if(first && device->get_api()==reshade::api::device_api::d3d12) {
        Microsoft::WRL::ComPtr<ID3D12Device> owner;
        const auto result=reinterpret_cast<ID3D12Resource*>(source.handle)->GetDevice(IID_PPV_ARGS(&owner));
        emit("source_resource_audit_copy_owner",",\"resource\":"+std::to_string(source.handle)
            +",\"context_device\":"+std::to_string(device->get_native())
            +(SUCCEEDED(result)?Methods(owner.Get()):",\"get_device_hresult\":"+std::to_string(result)));
    }
    emit("source_resource_audit_copy",Description(device,source,desc)+",\"source_offset\":"+std::to_string(offset)
        +",\"destination\":"+std::to_string(destination.handle)+",\"destination_offset\":"+std::to_string(destination_offset)
        +",\"copy_bytes\":"+std::to_string(bytes)+Stack());
    return false;
}
inline bool CopyResource(reshade::api::command_list* commands,reshade::api::resource source,reshade::api::resource destination) {
    if(!enabled || !twmn_diagnostics::Detailed() || !destination.handle || !Api(commands->get_device()))return false;
    const auto device=commands->get_device();const auto desc=device->get_resource_desc(destination);
    if(SmallUav(desc))emit("source_resource_audit_write",Description(device,destination,desc)
        +",\"operation\":\"copy_resource\",\"commands\":"+std::to_string(commands->get_native())
        +",\"source\":"+std::to_string(source.handle)+Stack());
    return false;
}
inline bool QueryResults(reshade::api::command_list* commands,reshade::api::query_heap heap,reshade::api::query_type type,
    uint32_t first,uint32_t count,reshade::api::resource destination,uint64_t offset,uint32_t stride) {
    if(!enabled || !twmn_diagnostics::Detailed() || !destination.handle || !Api(commands->get_device()))return false;
    const auto device=commands->get_device();const auto desc=device->get_resource_desc(destination);
    if(SmallUav(desc))emit("source_resource_audit_write",Description(device,destination,desc)
        +",\"operation\":\"query_results\",\"commands\":"+std::to_string(commands->get_native())
        +",\"query_heap\":"+std::to_string(heap.handle)+",\"query_type\":"+std::to_string(static_cast<unsigned>(type))
        +",\"first\":"+std::to_string(first)+",\"count\":"+std::to_string(count)
        +",\"destination_offset\":"+std::to_string(offset)+",\"stride\":"+std::to_string(stride)+Stack());
    return false;
}
inline void Barriers(reshade::api::command_list* commands,uint32_t count,const reshade::api::resource* resources,
    const reshade::api::resource_usage* before,const reshade::api::resource_usage* after) {
    if(!enabled || !twmn_diagnostics::Detailed() || !Api(commands->get_device()))return;
    const auto device=commands->get_device();
    for(uint32_t i=0;i<count;++i)if(resources[i].handle) {
        const auto desc=device->get_resource_desc(resources[i]);if(!SmallUav(desc))continue;
        if(!FirstUse({1,resources[i].handle,static_cast<unsigned>(before[i]),static_cast<unsigned>(after[i]),0}))continue;
        // State transitions are usage evidence, not proof that a shader wrote bytes.
        emit("source_resource_audit_barrier",",\"resource\":"+std::to_string(resources[i].handle)
            +",\"commands\":"+std::to_string(commands->get_native())+",\"before\":"+std::to_string(static_cast<unsigned>(before[i]))
            +",\"after\":"+std::to_string(static_cast<unsigned>(after[i])));
    }
}
template<class T> inline bool Clear(reshade::api::command_list* commands,reshade::api::resource_view view,const T[4],uint32_t,const reshade::api::rect*) {
    if(!enabled || !twmn_diagnostics::Detailed() || !Api(commands->get_device()))return false;
    const auto device=commands->get_device();const auto resource=device->get_resource_from_view(view);if(!resource.handle)return false;
    const auto desc=device->get_resource_desc(resource);
    if(SmallUav(desc))emit("source_resource_audit_write",Description(device,resource,desc)
        +",\"operation\":\"clear_uav\",\"commands\":"+std::to_string(commands->get_native())+Stack());
    return false;
}
inline void Map(reshade::api::device* device,reshade::api::resource resource,uint64_t offset,uint64_t bytes,reshade::api::map_access access,void**) {
    if(!enabled || !twmn_diagnostics::Detailed() || !Api(device))return;
    const auto desc=device->get_resource_desc(resource);if(!SmallUav(desc))return;
    emit("source_resource_audit_map",Description(device,resource,desc)+",\"offset\":"+std::to_string(offset)
        +",\"map_bytes\":"+std::to_string(bytes)+",\"access\":"+std::to_string(static_cast<unsigned>(access))+Stack());
}
inline void RootUav(reshade::api::command_list* commands,reshade::api::shader_stage stages,reshade::api::pipeline_layout,uint32_t parameter,const reshade::api::descriptor_table_update& update) {
    if(!enabled || !twmn_diagnostics::Detailed() || commands->get_device()->get_api()!=reshade::api::device_api::d3d12
        || update.type!=reshade::api::descriptor_type::buffer_unordered_access_view)return;
    // ReShade API 20 D3D12 root UAV events currently carry GPU addresses, not
    // descriptor handles (d3d12_command_list.cpp). Diagnostic only; no dereference.
    const auto addresses=static_cast<const uint64_t*>(update.descriptors);
    for(uint32_t i=0;i<update.count;++i)if(FirstUse({2,addresses[i],static_cast<unsigned>(stages),parameter,0}))
        emit("source_resource_audit_root_uav",",\"gpu_address\":"+std::to_string(addresses[i])
            +",\"stages\":"+std::to_string(static_cast<unsigned>(stages))+",\"parameter\":"+std::to_string(parameter)+Stack());
}
inline void Install(void(*writer)(const char*,const std::string&)) {
    wchar_t setting[2]{};enabled=GetEnvironmentVariableW(L"TWINMELEON_GPU_RESOURCE_AUDIT",setting,2)==1 && setting[0]==L'1';
    if(!enabled)return;
    emit=writer;
    if(ngx_readback_audit::Enabled()) {
        ngx_readback_audit::emit=writer;
        reshade::register_event<reshade::addon_event::copy_buffer_region>(ngx_readback_audit::Copy);
        reshade::register_event<reshade::addon_event::map_buffer_region>(ngx_readback_audit::Map);
        reshade::register_event<reshade::addon_event::destroy_resource>(ngx_readback_audit::Destroy);
    }
    reshade::register_event<reshade::addon_event::init_resource>(Resource);
    reshade::register_event<reshade::addon_event::init_resource_view>(View);
    reshade::register_event<reshade::addon_event::copy_buffer_region>(Copy);
    reshade::register_event<reshade::addon_event::copy_resource>(CopyResource);
    reshade::register_event<reshade::addon_event::copy_query_heap_results>(QueryResults);
    reshade::register_event<reshade::addon_event::barrier>(Barriers);
    reshade::register_event<reshade::addon_event::clear_unordered_access_view_uint>(Clear<uint32_t>);
    reshade::register_event<reshade::addon_event::clear_unordered_access_view_float>(Clear<float>);
    reshade::register_event<reshade::addon_event::map_buffer_region>(Map);
    reshade::register_event<reshade::addon_event::push_descriptors>(RootUav);
    reshade::register_event<reshade::addon_event::present>(Present);
}
inline void Uninstall() {
    if(!enabled)return;
    FlushUses();
    reshade::unregister_event<reshade::addon_event::copy_buffer_region>(ngx_readback_audit::Copy);
    reshade::unregister_event<reshade::addon_event::map_buffer_region>(ngx_readback_audit::Map);
    reshade::unregister_event<reshade::addon_event::destroy_resource>(ngx_readback_audit::Destroy);
    reshade::unregister_event<reshade::addon_event::init_resource>(Resource);
    reshade::unregister_event<reshade::addon_event::init_resource_view>(View);
    reshade::unregister_event<reshade::addon_event::copy_buffer_region>(Copy);
    reshade::unregister_event<reshade::addon_event::copy_resource>(CopyResource);
    reshade::unregister_event<reshade::addon_event::copy_query_heap_results>(QueryResults);
    reshade::unregister_event<reshade::addon_event::barrier>(Barriers);
    reshade::unregister_event<reshade::addon_event::clear_unordered_access_view_uint>(Clear<uint32_t>);
    reshade::unregister_event<reshade::addon_event::clear_unordered_access_view_float>(Clear<float>);
    reshade::unregister_event<reshade::addon_event::map_buffer_region>(Map);
    reshade::unregister_event<reshade::addon_event::push_descriptors>(RootUav);
    reshade::unregister_event<reshade::addon_event::present>(Present);
    enabled=false;
}
}
