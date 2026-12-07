#pragma once
#include "host_source.hpp"
#include "source_d3d11.hpp"
#include "../input-probe/native_ui_game_input.hpp"
#include "../input-probe/native_ui_hit_test.hpp"
#include "../input-probe/native_ui_badge_pixels.hpp"
#include "../../../src/ui/native_ui_overlay.hpp"
#include <fstream>

namespace ngx_source {
inline float badge_opacity=0.3F;
inline unsigned badge_colors[2]={IM_COL32(115,206,239,255),IM_COL32(203,167,245,255)};
inline input_probe::NativeGameInput game_input;
inline unsigned ui_top=1;
inline bool open_menus=false;
inline std::array<unsigned,2> menu_keys{};
inline bool exercise_input=false;
inline RECT local_panel_bounds{};
inline ImVec2 local_panel_size{};
inline bool local_panel_visible=false,local_panel_keyboard=false;
inline unsigned local_panel_buttons=0;
inline std::mutex local_panel_mutex;
inline twinmeleon::logging::Stream normal_ui_log;
inline std::ofstream experimental_ui_log;
inline std::ostream& ui_log=GetEnvironmentVariableW(L"TWINMELEON_NGX_PROBE_LOG",nullptr,0)>1?static_cast<std::ostream&>(experimental_ui_log):static_cast<std::ostream&>(normal_ui_log);
struct NativeUiPresenter {
    std::array<ComPtr<ID3D12Resource>,2> incoming,cache;
    std::array<ComPtr<ID3D12Fence>,2> incoming_ready;
    std::array<reshade::api::resource_view,2> views{};
    std::array<ComPtr<ID3D12Resource>,2> badges,badge_uploads;
    std::array<reshade::api::resource_view,2> badge_views{};
    std::array<ComPtr<ID3D11Resource>,2> imported_cache,imported_badges;
    std::array<Kernel,2> unpremultiply;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> commands;
    ComPtr<ID3D12Fence> fence;
    HANDLE done=nullptr;
    UINT64 counter=0;
    unsigned last=0,copy_mask=0;
    UINT64 copy_counter=0;
    std::array<unsigned,2> requests{},last_requested{},presented{};
    std::array<bool,2> cache_ready{};
    std::array<bool,2> ready_received{};
    struct UiMetadata {LONG open=0;unsigned candidates=0,samples=0;POINT anchor{};};
    std::array<UiMetadata,2> copying_ui{},completed_ui{};
    std::mutex overlay_mutex;
    twinmeleon::ui::native_ui_overlay completed_overlay;
    void ClearOverlay() {std::scoped_lock lock(overlay_mutex);completed_overlay={};}
    void DrawCompleted() {
        std::scoped_lock lock(overlay_mutex);
        completed_overlay.draw(*ImGui::GetBackgroundDrawList(),ImGui::GetIO().DisplaySize);
    }
    bool menus_requested=false;
    input_probe::NativeUiHitTest hit;
    bool Candidate(unsigned lane) const {
        return session && session->LaneAvailable(lane) && input_contracts[lane].stages
            && (!asynchronous_startup || startup.LaneReady(lane));
    }
    bool Ready(unsigned lane) const {return Candidate(lane) && cache_ready[lane];}
    bool MenuOpen(unsigned lane) const {
        std::scoped_lock lock(game_input.mutex);return Ready(lane) && completed_ui[lane].open;
    }
    void DetachLane(unsigned lane) {
        std::scoped_lock input_lock(game_input.mutex);
        FinishCopies(true);
        incoming[lane].Reset();incoming_ready[lane].Reset();requests[lane]=last_requested[lane]=presented[lane]=0;cache_ready[lane]=ready_received[lane]=false;
        copying_ui[lane]={};completed_ui[lane]={};ClearOverlay();
        game_input.helper_windows[lane]=nullptr;
        game_input.keyboard.retire(lane);
        game_input.RetireManualMouse(lane);
        // The host may still be consuming the acknowledgement just published
        // by FinishCopies. Hide local UI without clearing that shared record.
        if(game_input.window)game_input.Ownership(true);
    }
    void ResetLane(unsigned lane) {
        // Only after the host worker has exited (or before a fresh start).
        DetachLane(lane);
        if(session)session->shared->ui.outputs[lane]={};
    }
    void Reset(reshade::api::device* device) {
        // Caller has retired source GPU work and detached game input.
        FinishCopies(true);
        for(auto& view:views) { if(view.handle) device->destroy_resource_view(view); view={}; }
        for(auto& view:badge_views) { if(view.handle) device->destroy_resource_view(view); view={}; }
        incoming={}; incoming_ready={}; cache={}; badges={}; badge_uploads={}; imported_cache={}; imported_badges={}; unpremultiply={}; hit={};
        copying_ui={};completed_ui={};ClearOverlay();
        commands.Reset(); allocator.Reset(); fence.Reset();
        if(done) CloseHandle(done); done=nullptr; counter=copy_counter=0;last=copy_mask=0;requests={};last_requested={};presented={};cache_ready={};ready_received={};menus_requested=false;source_queue=nullptr;
    }
    void Submit(bool block=true) {
        const twinmeleon::downstream_replay::public_observation_scope internal_commands;
        Check(commands->Close(),"NGX UI source close"); ID3D12CommandList* lists[]={commands.Get()};
        {twinmeleon::frame_timeline::Scope submission("source_ui_transfer_submit",1);session->execute(source_queue,1,lists);}
        Check(source_queue->Signal(fence.Get(),++counter),"NGX UI source signal"); if(block)WaitFence(fence.Get(),counter,done,deadline);
    }
    bool FinishCopies(bool block=false) {
        if(!copy_mask)return true;
        const auto completed=fence->GetCompletedValue();
        if(completed==UINT64_MAX)throw std::runtime_error("NGX UI source copy device removed");
        if(completed<copy_counter){if(!block)return false;WaitFence(fence.Get(),copy_counter,done,deadline);}
        for(unsigned lane=0;lane<lane_count;++lane)if(copy_mask&(1u<<lane)) {
            completed_ui[lane]=copying_ui[lane];
            session->shared->ui.outputs[lane].ui_consumed=static_cast<LONG>(requests[lane]);
            if(!SetEvent(session->lanes[lane].ui_consumed))throw std::runtime_error("NGX UI consumption notification failed");
            if(!cache_ready[lane] && Candidate(lane))continuation::report("native_ui_lane_ready",",\"lane\":"+std::to_string(lane)+",\"request_sequence\":"+std::to_string(requests[lane])+",\"peer_preparing\":"+(!startup.LaneReady(1-lane)?std::string("true"):std::string("false"))+",\"gpu_copy_completed\":true,\"ui_request_polled\":true");
            cache_ready[lane]=true;last=std::max(last,requests[lane]);requests[lane]=0;ready_received[lane]=false;
        }
        copy_mask=0;
        if(game_input.window)game_input.Ownership();
        return true;
    }
    ID3D12CommandQueue* source_queue=nullptr;
    void Begin() { Check(allocator->Reset(),"NGX UI source allocator reset"); Check(commands->Reset(allocator.Get(),nullptr),"NGX UI source reset"); }
    input_probe::NativeUiHitResult Hit(POINT point) {
        const twinmeleon::downstream_replay::public_observation_scope internal_commands;
        unsigned mask=0;for(unsigned i=0;i<lane_count;++i)if(Ready(i) && cache[i] && incoming[i])mask|=1u<<i;
        if(!mask)return {};
        auto a=mask&1?cache[0].Get():cache[1].Get();auto b=mask&2?cache[1].Get():cache[0].Get();
        hit.Prepare(session->device.Get());
        FinishCopies(true);Begin();hit.Record(session->device.Get(),commands.Get(),a,b,point);Submit();auto result=hit.Read();
        result.pixels&=mask;result.interior&=mask;
        twmn_diagnostics::Record(ui_log,false,twinmeleon::logging::Level::info)
            <<"native_ui_click_hit x="<<point.x<<" y="<<point.y<<" top="<<ui_top
            <<" ready="<<mask<<" hits="<<result.pixels<<" interior="<<result.interior
            <<" cache="<<session->shared->ui.outputs[0].ui_consumed<<','<<session->shared->ui.outputs[1].ui_consumed<<std::endl;
        return result;
    }
    void PresentFrame(unsigned frame) {
        twinmeleon::frame_timeline::Mark("game_present_request",frame);
        // Plugin callbacks belong to the actual game Present, independently of
        // whether the previous immutable UI publication has been consumed.
        auto& source=*session;unsigned mask=0;
        for(unsigned i=0;i<lane_count;++i)if(Candidate(i) && presented[i]!=frame) {
            source.shared->lanes[i].present_requested=frame;
            twinmeleon::frame_timeline::LaneContext timeline_lane(lane_slots[i]);
            twinmeleon::frame_timeline::Mark("present_notify",frame);
            if(!SetEvent(source.lanes[i].present_request))throw std::runtime_error("NGX game Present request notification failed");
            mask|=1u<<i;
        }
        for(unsigned i=0;i<lane_count;++i)if(mask&(1u<<i)) {
            twinmeleon::frame_timeline::LaneContext timeline_lane(lane_slots[i]);
            auto& slot=source.shared->lanes[i];
            try {
                {ngx_cost::Scope wait_cost(i?ngx_cost::game_present_wait_b:ngx_cost::game_present_wait_a);source.Wait(source.lanes[i].present_ready,i);}
                if(slot.present_completed!=frame)throw HostFailure(i,"NGX game Present completion mismatch lane "+std::to_string(i)+" expected="+std::to_string(frame)+" received="+std::to_string(slot.present_completed));
                if(!presented[i] || twmn_diagnostics::Detailed())continuation::report(presented[i]?"native_present_synchronized":"native_present_first_synchronized",",\"lane\":"+std::to_string(i)+",\"game_frame\":"+std::to_string(frame)+",\"scene_sequence\":"+std::to_string(slot.completed)+",\"present_count\":"+std::to_string(slot.present_count)+",\"ui_publication_pending\":"+(requests[i]?std::string("true"):std::string("false")));
                presented[i]=frame;
            } catch(const HostFailure& error){if(error.lane!=i)throw;source.FailLane(i,error.what());}
        }
    }
    void Update(reshade::api::effect_runtime* runtime,unsigned game_frame,bool synchronize_present=true) {
        const twinmeleon::downstream_replay::public_observation_scope internal_commands;
        std::scoped_lock input_lock(game_input.mutex);
        if(!session || !native_ui || !lane_count || !game_frame) return;
        auto& source=*session;
        // No menu-only Present may manufacture the missing late scene. Until
        // its first real packet, the optional host UI has no captured surface.
        if(!source.has_completed)return;
        if(!allocator) {
            source_queue=ngx_source11::bridge?ngx_source11::bridge->queue.Get():reinterpret_cast<ID3D12CommandQueue*>(runtime->get_command_queue()->get_native());
            Check(source.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)),"NGX UI source allocator");
            Check(source.device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&commands)),"NGX UI source list"); Check(commands->Close(),"NGX UI source initial close");
            Check(source.device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)),"NGX UI source fence"); done=CreateEventW(nullptr,FALSE,FALSE,nullptr); if(!done) throw std::runtime_error("NGX UI source GPU event failed");
        }
        if(!game_input.window) game_input.Attach(source.shared->ui,ui_top,static_cast<HWND>(runtime->get_hwnd()),ui_log,[](const char* message){continuation::report("observer_error",",\"operation\":\"NGX native input\",\"detail\":\"input routing failed; see associated input diagnostic\""); if(twinmeleon::logging::Configured())twinmeleon::logging::Write(twinmeleon::logging::Level::error,message,false);else ui_log<<message<<std::endl;},open_menus || exercise_input);
        game_input.RefreshForeground();
        if(synchronize_present)PresentFrame(game_frame);
        const auto sequence=game_frame;
        if(!FinishCopies())return;
        if(open_menus && !menus_requested && returned_evaluation.load()>=4) for(unsigned i=0;i<lane_count;++i) {
            game_input.Post(i,WM_KEYDOWN,menu_keys[i],1); game_input.Post(i,WM_KEYUP,menu_keys[i],static_cast<LPARAM>(0xc0000001));
            continuation::report("diagnostic_menu_key",",\"lane\":"+std::to_string(i)+",\"key\":"+std::to_string(menu_keys[i]));
            menus_requested=true;
        }
        source.shared->ui.input_sequence=sequence;
        unsigned mask=0;
        for(unsigned i=0;i<lane_count;++i)if(Candidate(i)) {
            try {
                if(!requests[i] && last_requested[i]!=sequence) {
                    requests[i]=last_requested[i]=sequence;source.shared->lanes[i].ui_requested=sequence;
                    if(!SetEvent(source.lanes[i].ui_request))throw std::runtime_error("NGX UI request notification failed");
                }
                if(requests[i] && !ready_received[i] && source.Wait(source.lanes[i].ui_ready,i,false))ready_received[i]=true;
                if(requests[i] && ready_received[i]) {
                    if(source.shared->ui.outputs[i].ui_ready!=static_cast<LONG>(requests[i]))throw HostFailure(i,"NGX UI ready sequence mismatch lane "+std::to_string(i)+" expected="+std::to_string(requests[i])+" received="+std::to_string(source.shared->ui.outputs[i].ui_ready));
                    const auto& slot=source.shared->ui.outputs[i];
                    if(!incoming_ready[i]) {
                        HANDLE handle=nullptr;Check(source.device->OpenSharedHandleByName(input_probe::OutputResourceName(source.shared->producer_pid,slot.consumer_pid,1,L"ui-fence").c_str(),GENERIC_ALL,&handle),"NGX UI shared fence name");
                        const auto result=source.device->OpenSharedHandle(handle,IID_PPV_ARGS(&incoming_ready[i]));CloseHandle(handle);Check(result,"NGX UI shared fence open");
                    }
                    const auto completed=incoming_ready[i]->GetCompletedValue();
                    if(completed==UINT64_MAX)throw HostFailure(i,"NGX UI publication device removed");
                    // UI has its own immutable publication. Keep the last UI
                    // while it is pending rather than stalling scene rendering.
                    if(completed<slot.ui_publication_fence_value)continue;
                    mask|=1u<<i;
                }
            } catch(const HostFailure& error){if(error.lane!=i)throw;source.FailLane(i,error.what());requests[i]=0;}
        }
        if(!mask)return;
        {twinmeleon::frame_timeline::Scope submission("source_ui_flush_submit");runtime->get_command_queue()->flush_immediate_command_list();}
        if(ngx_source11::bridge)ngx_source11::bridge->Before12();
        Begin();
        for(unsigned i=0;i<lane_count;++i)if(mask&(1u<<i)) {
            const auto& slot=source.shared->ui.outputs[i];
            copying_ui[i]={slot.ui_open,slot.ui_menu_candidates,slot.ui_alpha_samples,slot.ui_badge_anchor};
            Check(source_queue->Wait(incoming_ready[i].Get(),slot.ui_publication_fence_value),"NGX UI GPU publication wait");
            if(!incoming[i]) {
                HANDLE handle=nullptr; Check(source.device->OpenSharedHandleByName(input_probe::OutputResourceName(source.shared->producer_pid,slot.consumer_pid,1,L"ui").c_str(),GENERIC_ALL,&handle),"NGX UI shared name");
                const auto result=source.device->OpenSharedHandle(handle,IID_PPV_ARGS(&incoming[i])); CloseHandle(handle); Check(result,"NGX UI shared open");
                if(!cache[i]) {
                const bool interop=runtime->get_device()->get_api()==reshade::api::device_api::d3d11;
                auto desc=incoming[i]->GetDesc(); desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
                if(interop)desc.Flags|=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
                cache[i]=Texture(source.device.Get(),desc,interop,D3D12_RESOURCE_STATE_COMMON);
                unpremultiply[i].Init(source.device.Get(),"Texture2D<float4> input:register(t0); RWTexture2D<float4> output:register(u0); cbuffer Size:register(b0){uint4 size;} [numthreads(8,8,1)] void main(uint3 p:SV_DispatchThreadID){if(p.x<size.z&&p.y<size.w){float4 c=input.Load(int3(p.xy,0));output[p.xy]=float4(c.a>0?c.rgb/c.a:0,c.a);}}");
                if(interop)imported_cache[i]=ngx_source11::Import(ngx_source11::bridge->source.Get(),source.device.Get(),cache[i].Get());
                const reshade::api::resource resource{interop?reinterpret_cast<uint64_t>(imported_cache[i].Get()):reinterpret_cast<uint64_t>(cache[i].Get())};
                if(!runtime->get_device()->create_resource_view(resource,reshade::api::resource_usage::shader_resource,reshade::api::resource_view_desc(reshade::api::format::r8g8b8a8_unorm),&views[i])) throw std::runtime_error("NGX UI public resource view failed");
                auto badge_desc=desc; badge_desc.Width=input_probe::badge_width; badge_desc.Height=input_probe::badge_height; badge_desc.Flags=interop?D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET:D3D12_RESOURCE_FLAG_NONE;
                badges[i]=Texture(source.device.Get(),badge_desc,interop,D3D12_RESOURCE_STATE_COPY_DEST);
                D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{}; UINT64 bytes=0; source.device->GetCopyableFootprints(&badge_desc,0,1,0,&footprint,nullptr,nullptr,&bytes);
                D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=bytes; buffer.Height=1; buffer.DepthOrArraySize=buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                D3D12_HEAP_PROPERTIES memory{}; memory.Type=D3D12_HEAP_TYPE_UPLOAD; Check(source.device->CreateCommittedResource(&memory,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&badge_uploads[i])),"NGX badge upload");
                void* mapped=nullptr; const D3D12_RANGE empty{}; Check(badge_uploads[i]->Map(0,&empty,&mapped),"NGX badge map"); const auto pixels=input_probe::BadgePixels(lane_slots[i],false,true);
                for(unsigned y=0;y<input_probe::badge_height;++y) std::memcpy(static_cast<unsigned char*>(mapped)+footprint.Offset+y*footprint.Footprint.RowPitch,pixels.data()+y*input_probe::badge_width*4,input_probe::badge_width*4); badge_uploads[i]->Unmap(0,nullptr);
                D3D12_TEXTURE_COPY_LOCATION target{}; target.pResource=badges[i].Get(); target.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                D3D12_TEXTURE_COPY_LOCATION upload{}; upload.pResource=badge_uploads[i].Get(); upload.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; upload.PlacedFootprint=footprint; commands->CopyTextureRegion(&target,0,0,0,&upload,nullptr);
                auto change=Transition(badges[i].Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON); commands->ResourceBarrier(1,&change);
                if(interop)imported_badges[i]=ngx_source11::Import(ngx_source11::bridge->source.Get(),source.device.Get(),badges[i].Get());
                if(!runtime->get_device()->create_resource_view({interop?reinterpret_cast<uint64_t>(imported_badges[i].Get()):reinterpret_cast<uint64_t>(badges[i].Get())},reshade::api::resource_usage::shader_resource,reshade::api::resource_view_desc(reshade::api::format::r8g8b8a8_unorm),&badge_views[i])) throw std::runtime_error("NGX badge public resource view failed");
                continuation::report("native_ui_badge",",\"generation\":"+std::to_string(source.shared->generation)+",\"lane\":"+std::to_string(i)+",\"slot\":"+std::to_string(lane_slots[i]));
                }
            }
            auto writable=Transition(cache[i].Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS); commands->ResourceBarrier(1,&writable);
            unpremultiply[i].Draw(source.device.Get(),commands.Get(),incoming[i].Get(),DXGI_FORMAT_R8G8B8A8_UNORM,cache[i].Get(),source.shared->ui.options.outputWidth,source.shared->ui.options.outputHeight,source.shared->ui.options.outputWidth,source.shared->ui.options.outputHeight);
            writable=Transition(cache[i].Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON); commands->ResourceBarrier(1,&writable);
        }
        Submit(false);copy_mask=mask;copy_counter=counter;
        if(ngx_source11::bridge)ngx_source11::bridge->After12();
        FinishCopies();
        if(twmn_diagnostics::Detailed()) continuation::report("native_ui",",\"game_frame\":"+std::to_string(sequence)+",\"evaluation\":"+std::to_string(returned_evaluation.load())+",\"a_open\":"+std::to_string(source.shared->ui.outputs[0].ui_open)+",\"b_open\":"+std::to_string(source.shared->ui.outputs[1].ui_open)+",\"top\":"+std::to_string(ui_top));
    }
    void Draw(unsigned game_frame) {
        std::scoped_lock input_lock(game_input.mutex);
        twinmeleon::ui::native_ui_overlay frame;
        if(!last){ClearOverlay();return;}
        auto* draw=ImGui::GetBackgroundDrawList(); const auto size=ImGui::GetIO().DisplaySize;
        unsigned drawn=0;
        for(unsigned n=0;n<lane_count;++n) {
            const auto lane=lane_count==1?0:n==0?1-ui_top:ui_top;
            if(!Ready(lane) || !incoming[lane] || !views[lane].handle)continue;
            frame.add(views[lane].handle,{0,0},{1,1});
            drawn|=1u<<lane;
            const auto& slot=completed_ui[lane];
            if(slot.open && slot.candidates) {
                const float sx=1.0F/session->shared->ui.options.outputWidth,sy=1.0F/session->shared->ui.options.outputHeight;
                // Bottom status text can connect to a tall native panel and
                // extend its left bound. The upper-right corner stays inside
                // the observed drawing region without private menu coordinates.
                const ImVec2 point((slot.anchor.x-input_probe::badge_width-8)*sx,(slot.anchor.y+8)*sy);
                frame.add(badge_views[lane].handle,point,ImVec2(point.x+input_probe::badge_width*sx,point.y+input_probe::badge_height*sy),(badge_colors[lane_slots[lane]]&0x00ffffffU)|(static_cast<unsigned>(std::clamp(badge_opacity,0.0F,1.0F)*255.0F)<<24));
            }
        }
        {std::scoped_lock lock(overlay_mutex);completed_overlay=frame;completed_overlay.draw(*draw,size);}
        if(drawn && twmn_diagnostics::Detailed())continuation::report("native_ui_draw",",\"game_frame\":"+std::to_string(game_frame)+",\"evaluation\":"+std::to_string(returned_evaluation.load())+",\"lanes\":"+std::to_string(drawn)+",\"cache_completed\":true");
    }
};
inline NativeUiPresenter ui_presenter;
inline bool NativeInputLaneAvailable(unsigned lane){return ui_presenter.Candidate(lane);}
inline bool NativePanelOpen(unsigned lane){return ui_presenter.MenuOpen(lane);}
inline bool NativeOverlayReady(unsigned lane){return ui_presenter.Ready(lane);}
inline input_probe::NativeUiHitResult HitNativeUi(POINT point) { return ui_presenter.Hit(point); }
inline bool OwnPanelInput(UINT message,WPARAM,LPARAM value) {
    std::scoped_lock lock(local_panel_mutex);
    if(!local_panel_visible) return false;
    if(message>=WM_MOUSEFIRST && message<=WM_MOUSELAST) {
        POINT point{GET_X_LPARAM(value),GET_Y_LPARAM(value)}; if(message==WM_MOUSEWHEEL || message==WM_MOUSEHWHEEL) ScreenToClient(game_input.window,&point);
        RECT client{}; if(!GetClientRect(game_input.window,&client) || client.right<=0 || client.bottom<=0) throw std::runtime_error("NGX panel client dimensions missing");
        point.x=static_cast<LONG>(point.x*local_panel_size.x/client.right); point.y=static_cast<LONG>(point.y*local_panel_size.y/client.bottom);
        const bool inside=PtInRect(&local_panel_bounds,point)!=FALSE;
        const unsigned button=message==WM_LBUTTONDOWN || message==WM_LBUTTONUP ? 1u : message==WM_RBUTTONDOWN || message==WM_RBUTTONUP ? 2u : message==WM_MBUTTONDOWN || message==WM_MBUTTONUP ? 4u : 0u;
        const bool owned=local_panel_buttons!=0;
        if(inside && (message==WM_LBUTTONDOWN || message==WM_RBUTTONDOWN || message==WM_MBUTTONDOWN)) local_panel_buttons|=button;
        if(message==WM_LBUTTONUP || message==WM_RBUTTONUP || message==WM_MBUTTONUP) local_panel_buttons&=~button;
        return inside || owned;
    }
    return local_panel_keyboard;
}
}
