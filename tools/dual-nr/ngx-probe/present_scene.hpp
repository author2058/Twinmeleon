#pragma once
#include "runtime_observation.hpp"
#include "output_observation.hpp"
#include "host_contract.hpp"
#include "host_d3d11.hpp"
#include "native_ui_color.hpp"
#include "public_runtime_backend.hpp"
#include "../input-probe/native_ui_transport.hpp"
#include <functional>

namespace ngx_host {
// One scene Present per delegated frame. The public pre-GUI event separates scene
// processing from native panels without knowing the add-on or its settings.
class PresentScene {
public:
    using Exchange=std::function<bool(PresentScene&,unsigned)>;
private:
    inline static PresentScene* active_=nullptr;
    using EventFunction=void(*)(reshade::addon_event,void*);
    EventFunction unregister_=nullptr;
    PublicRuntimeBackend* public_runtime_=nullptr;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<IDXGISwapChain3> chain_;
    ComPtr<ID3D12CommandAllocator> prepare_allocator_,ui_allocator_;
    ComPtr<ID3D12GraphicsCommandList> prepare_,ui_copy_;
    ComPtr<ID3D12DescriptorHeap> rtv_;
    ComPtr<ID3D12Resource> output_,ui_image_;
    ComPtr<ID3D12Resource> native_ui_image_;
    D3D12_CPU_DESCRIPTOR_HANDLE native_ui_rtv_{};
    ngx_ui::DrawLayer native_ui_draws_;
    ComPtr<ID3D11Texture2D> native_ui_image11_;
    ComPtr<ID3D11RenderTargetView> native_ui_rtv11_;
    ngx_ui::d3d11::DrawLayer native_ui_draws11_;
    DXGI_FORMAT native_ui_format11_=DXGI_FORMAT_UNKNOWN;
    bool native_ui_reported_=false;
    reshade::api::effect_runtime* effect_runtime_=nullptr;
    reshade::api::resource depth_resource_{};
    reshade::api::resource_view depth_view_{};
    bool depth_ready_=false,reported_fx_target_=false;
    HostD3D11* d11_=nullptr;
    const LaneInputContract* input_contract_=nullptr; // The mapped lane outlives this scene.
    ComPtr<ID3D12Resource> ui_bridge_;
    ComPtr<ID3D11RenderTargetView> rtv11_;
    reshade::api::resource OutputResource() {return {d11_?reinterpret_cast<uint64_t>(d11_->View(output_.Get())):reinterpret_cast<uint64_t>(output_.Get())};}
    void BeginObservation(reshade::api::resource resource) {
        if(d11_)ngx_output::d3d11::Begin(reinterpret_cast<ID3D11Resource*>(resource.handle),reinterpret_cast<ID3D11DeviceContext*>(effect_runtime_->get_command_queue()->get_immediate_command_list()->get_native()));
        else ngx_output::Begin(reinterpret_cast<ID3D12Resource*>(resource.handle));
    }
    Kernel ui_conversion_;
    input_probe::NativeUiTransport* ui_=nullptr;
    NativeUiColor::GetConfig get_config_=nullptr;
    NativeUiColor ui_color_;
    unsigned sequence_=0,index_=0,captured_=0,effects_callbacks_=0;
    std::array<int,2> reported_color_capture_{{-1,-1}};
    unsigned present_sequence_=0;
    Exchange exchange_;
    bool exchanged_=false,closed_=false;
    std::function<void(unsigned)> return_effects_;
    bool effects_returned_=false;
    unsigned long long return_cost_ns_=0;
    std::chrono::steady_clock::time_point phase_started_{};
    unsigned long long phase_return_cost_ns_=0;
    unsigned long long present_cpu_started_=0;
    static unsigned long long ThreadCpuTicks() {
        FILETIME created{},exited{},kernel{},user{};
        if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))throw std::runtime_error("Present cost thread CPU query failed");
        return ((static_cast<unsigned long long>(kernel.dwHighDateTime)<<32)|kernel.dwLowDateTime)+
               ((static_cast<unsigned long long>(user.dwHighDateTime)<<32)|user.dwLowDateTime);
    }
    void MarkPresentPhase(ngx_cost::Metric metric) {
        if(!ngx_cost::Enabled())return;
        const auto now=std::chrono::steady_clock::now();
        const auto elapsed=static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(now-phase_started_).count());
        ngx_cost::Add(metric,elapsed-(return_cost_ns_-phase_return_cost_ns_));
        phase_started_=now;phase_return_cost_ns_=return_cost_ns_;
    }
    void CaptureScene(reshade::api::command_list* command,reshade::api::resource_usage state) {
        using Usage=reshade::api::resource_usage;
        const reshade::api::resource resources[]={effect_runtime_->get_current_back_buffer(),OutputResource()};
        const Usage before[]={state,Usage::general},copy[]={Usage::copy_source,Usage::copy_dest};
        command->barrier(2,resources,before,copy);command->copy_resource(resources[0],resources[1]);
        command->barrier(2,resources,copy,before);
    }
    void ReportColorCapture(unsigned stage,unsigned writes,bool capture) {
        auto& previous=reported_color_capture_[stage==effects_stage?1:0];
        const int captured=capture;
        if(previous==captured)return;
        previous=captured;
        twmn_diagnostics::Record(std::cout,false,twinmeleon::logging::Level::info)<<"{\"event\":\"host_scene_color_capture\",\"sequence\":"<<sequence_
            <<",\"input_stage\":"<<stage<<",\"captured\":"<<(captured?"true":"false")
            <<",\"recorded_writes\":"<<writes<<",\"reason\":\"current returned-color selection contract\"}"<<std::endl;
    }
    void ExchangePresent(reshade::api::command_list* command,reshade::api::resource_usage state) {
        if(!exchange_ || exchanged_)return;
        exchanged_=true;
        const auto recorded=ngx_output::CloseRecording();
        const bool capture=input_contract_->UsesReturnedOutput(present_stage,recorded);
        ReportColorCapture(present_stage,recorded,capture);
        // With no observed recorded/submitted write, the source already keeps
        // its own color for this stage. Callbacks and other returns still run.
        if(capture)CaptureScene(command,state);
        {twinmeleon::frame_timeline::Scope submission("host_present_return_submit");effect_runtime_->get_command_queue()->flush_immediate_command_list();}
        if(d11_)d11_->To12();
        const auto writes=ngx_output::Completed();
        if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_scene_checkpoint\",\"sequence\":"<<sequence_<<",\"boundary\":\"present\",\"writes\":"<<writes<<",\"effects_started\":false}"<<std::endl;
        if(!exchange_(*this,writes)) {closed_=true;return;}
        // The source has reached its next real public boundary. Refresh the
        // scene there before any host FX technique consumes color or DEPTH.
        using Usage=reshade::api::resource_usage;
        const reshade::api::resource resources[]={OutputResource(),effect_runtime_->get_current_back_buffer()};
        const Usage before[]={Usage::general,state},copy[]={Usage::copy_source,Usage::copy_dest};
        command->barrier(2,resources,before,copy);command->copy_resource(resources[0],resources[1]);command->barrier(2,resources,copy,before);
        BeginObservation(resources[1]);
    }
    static void AfterPresentProcessing(reshade::api::command_queue*,reshade::api::swapchain* swapchain,
                                       const reshade::api::rect*,const reshade::api::rect*,uint32_t,const reshade::api::rect*) {
        if(!active_ || !active_->sequence_ || swapchain->get_hwnd()!=active_->effect_runtime_->get_hwnd())return;
        auto& self=*active_;
        self.MarkPresentPhase(ngx_cost::host_present_callbacks);
        if(ngx_cost::Enabled())ngx_cost::Add(ngx_cost::host_present_callbacks_cpu,(ThreadCpuTicks()-self.present_cpu_started_)*100);
        self.ExchangePresent(self.effect_runtime_->get_command_queue()->get_immediate_command_list(),reshade::api::resource_usage::present);
        if(ngx_cost::Enabled()){self.phase_started_=std::chrono::steady_clock::now();self.phase_return_cost_ns_=self.return_cost_ns_;}
    }
    static void ReloadedEffects(reshade::api::effect_runtime* runtime) {
        if(active_ && runtime==active_->effect_runtime_) {active_->depth_ready_=false;active_->reported_fx_target_=false;}
    }
    static void BeforeEffects(reshade::api::effect_runtime* runtime,reshade::api::command_list* command,
                              reshade::api::resource_view,reshade::api::resource_view) {
        if(!active_ || runtime!=active_->effect_runtime_ || !active_->sequence_) return;
        auto& self=*active_;
        ++self.effects_callbacks_;
        ngx_observation::Context("scene_fx",self.sequence_);
        ngx_observation::Event("reshade_begin_effects",self.sequence_);
        // This is ReShade's public depth semantic, not a plugin's private texture.
        // Generic Depth has no original game draw history in this isolated host.
        if(self.depth_resource_.handle)command->barrier(self.depth_resource_,reshade::api::resource_usage::shader_resource_non_pixel,
                          reshade::api::resource_usage::shader_resource);
        runtime->update_texture_bindings("DEPTH",self.depth_view_,self.depth_view_);
        if(!self.depth_ready_) {
            runtime->enumerate_uniform_variables(nullptr,[&](reshade::api::effect_runtime* owner,reshade::api::effect_uniform_variable variable) {
                char source[32]{};
                if(owner->get_annotation_string_from_uniform_variable(variable,"source",source) && std::strcmp(source,"bufready_depth")==0)
                    owner->set_uniform_value_bool(variable,self.depth_view_.handle!=0);
            });
            self.depth_ready_=true;
            const auto desc=self.depth_resource_.handle?runtime->get_device()->get_resource_desc(self.depth_resource_):reshade::api::resource_desc{};
            if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_semantic_binding\",\"semantic\":\"DEPTH\",\"sequence\":"<<self.sequence_
                     <<",\"width\":"<<desc.texture.width<<",\"height\":"<<desc.texture.height
                     <<",\"format\":"<<static_cast<unsigned>(desc.texture.format)<<",\"resource\":"<<self.depth_resource_.handle<<",\"view\":"<<self.depth_view_.handle<<"}"<<std::endl;
        }
    }
    static void AfterEffects(reshade::api::effect_runtime* runtime,reshade::api::command_list* command,
                             reshade::api::resource_view,reshade::api::resource_view) {
        if(!active_ || runtime!=active_->effect_runtime_ || !active_->sequence_) return;
        if(active_->depth_resource_.handle && !active_->public_runtime_)command->barrier(active_->depth_resource_,reshade::api::resource_usage::shader_resource,
                          reshade::api::resource_usage::shader_resource_non_pixel);
        active_->ReturnEffects(command,reshade::api::resource_usage::render_target,"reshade_finish_effects");
    }
    void ReturnEffects(reshade::api::command_list* command,reshade::api::resource_usage state,const char* boundary) {
        if(!return_effects_ || effects_returned_ || closed_)return;
        const auto started=ngx_cost::Enabled()?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        effects_returned_=true;
        const auto recorded=ngx_output::CloseRecording();
        const bool capture=input_contract_->UsesReturnedOutput(effects_stage,recorded);
        ReportColorCapture(effects_stage,recorded,capture);
        if(capture)CaptureScene(command,state);
        {twinmeleon::frame_timeline::Scope submission("host_fx_return_submit");effect_runtime_->get_command_queue()->flush_immediate_command_list();}
        if(d11_)d11_->To12();
        const auto writes=ngx_output::Completed();
        if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_scene_return\",\"sequence\":"<<sequence_<<",\"present_sequence\":"<<present_sequence_
                 <<",\"boundary\":"<<std::quoted(boundary)<<",\"writes\":"<<writes<<",\"before_gui\":true}"<<std::endl;
        return_effects_(writes);
        if(ngx_cost::Enabled())return_cost_ns_+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count();
    }
    static void AfterTechnique(reshade::api::effect_runtime* runtime,reshade::api::effect_technique technique,
                               reshade::api::command_list* command,reshade::api::resource_view view,reshade::api::resource_view) {
        if(!active_ || runtime!=active_->effect_runtime_ || !active_->sequence_)return;
        char name[256]{},effect[512]{};runtime->get_technique_name(technique,name);runtime->get_technique_effect_name(technique,effect);
        if(!active_->reported_fx_target_ && runtime->get_device()->get_api()==reshade::api::device_api::d3d12) {
            active_->reported_fx_target_=true;
            const auto target=runtime->get_device()->get_resource_from_view(view);
            std::scoped_lock lock(ngx_output::mutex);
            const auto list=reinterpret_cast<ID3D12GraphicsCommandList*>(command->get_native());
            const auto found=ngx_output::recordings.find(list);
            const auto immediate=runtime->get_command_queue()->get_immediate_command_list();
            const auto table=*reinterpret_cast<void***>(list);
            std::ostringstream row;row<<"{\"event\":\"host_fx_target_evidence\",\"sequence\":"<<active_->sequence_
                <<",\"technique\":"<<std::quoted(name)<<",\"effect\":"<<std::quoted(effect)
                <<",\"target\":"<<target.handle<<",\"backbuffer\":"<<runtime->get_current_back_buffer().handle
                <<",\"observed_target\":"<<reinterpret_cast<uintptr_t>(ngx_output::target)
                <<",\"recording\":"<<(ngx_output::recording?"true":"false")<<",\"recorded_writes\":"<<ngx_output::recorded_writes
                <<",\"submitted_writes\":"<<ngx_output::submitted<<",\"list_observed\":"<<(found!=ngx_output::recordings.end()?"true":"false")
                <<",\"list\":"<<reinterpret_cast<uintptr_t>(list)<<",\"immediate_list\":"<<(immediate?immediate->get_native():0)
                <<",\"draw_address\":"<<reinterpret_cast<uintptr_t>(table[12])<<",\"bind_address\":"<<reinterpret_cast<uintptr_t>(table[46])
                <<",\"draw_hooked\":"<<(std::find(ngx_output::installed.begin(),ngx_output::installed.end(),table[12])!=ngx_output::installed.end()?"true":"false")
                <<",\"bind_hooked\":"<<(std::find(ngx_output::installed.begin(),ngx_output::installed.end(),table[46])!=ngx_output::installed.end()?"true":"false")
                <<",\"tracked_rtvs\":"<<ngx_output::rtvs.size()<<",\"target_bound\":"<<(ngx_output::RenderTarget(list)?"true":"false")<<'}';
            twmn_gpu_shutdown::Emit(row.str());
        }
        if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_technique_boundary\",\"sequence\":"<<active_->sequence_<<",\"present_sequence\":"<<active_->present_sequence_
                 <<",\"technique\":"<<std::quoted(name)<<",\"effect\":"<<std::quoted(effect)<<",\"after_technique_draw\":true}"<<std::endl;
    }
    static void BeforeGui(reshade::api::effect_runtime* runtime) {
        if(!active_ || !active_->sequence_ || runtime!=active_->effect_runtime_) return;
        auto& self=*active_;
        {std::scoped_lock lock(ngx_output::mutex);self.native_ui_draws_.End();self.native_ui_draws11_.End();}
        const auto native_draws=self.native_ui_draws_.draws+self.native_ui_draws11_.draws;
        if(native_draws && (!self.native_ui_reported_ || twmn_diagnostics::Detailed())) {
            twmn_diagnostics::Record(std::cout,self.native_ui_reported_)<<"{\"event\":\"host_native_ui_layer\",\"sequence\":"<<self.sequence_
                <<",\"draws\":"<<native_draws<<",\"api\":"<<(self.d11_?11:12)<<",\"scene_write_excluded\":true,\"extra_present\":false}"<<std::endl;
            self.native_ui_reported_=true;
        }
        self.MarkPresentPhase(ngx_cost::host_present_runtime_fx);
        self.ReturnEffects(runtime->get_command_queue()->get_immediate_command_list(),reshade::api::resource_usage::present,"reshade_overlay_without_host_effects");
        ngx_output::CloseRecording();
        ngx_observation::Event("reshade_overlay",self.sequence_);
        if(self.ui_) self.ui_color_=NativeUiColor::Read(self.get_config_,runtime,self.output_->GetDesc().Format);
        const auto image=runtime->get_current_back_buffer();
        const auto output=self.OutputResource();
        auto* command=runtime->get_command_queue()->get_immediate_command_list();
        // The public update flushes before it returns; restore depth in this
        // callback so the same submission owns the complete state transition.
        if(self.public_runtime_ && self.depth_resource_.handle)command->barrier(self.depth_resource_,reshade::api::resource_usage::shader_resource,reshade::api::resource_usage::shader_resource_non_pixel);
        using Usage=reshade::api::resource_usage;
        const reshade::api::resource resources[]={image,output};
        const Usage before[]={Usage::present,Usage::general};
        const Usage copy[]={Usage::copy_source,Usage::copy_dest};
        command->barrier(2,resources,before,copy);
        command->copy_resource(image,output);
        const Usage after[]={Usage::render_target,Usage::general};
        command->barrier(2,resources,copy,after);
        if(self.native_ui_image_ || (self.native_ui_image11_ && native_draws)) {
            // Earlier native alpha UI was drawn into this same-format private
            // layer. Seed it underneath the later public ReShade GUI instead
            // of baking it into the returned scene or executing Present twice.
            const reshade::api::resource layers[]={image,{self.d11_?reinterpret_cast<uint64_t>(self.native_ui_image11_.Get()):reinterpret_cast<uint64_t>(self.native_ui_image_.Get())}};
            const Usage states[]={Usage::render_target,Usage::render_target},copies[]={Usage::copy_dest,Usage::copy_source};
            command->barrier(2,layers,states,copies);command->copy_resource(layers[1],layers[0]);
            const Usage restored[]={Usage::present,Usage::render_target};command->barrier(2,layers,copies,restored);
        } else {
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        if(self.d11_)rtv.ptr=reinterpret_cast<SIZE_T>(self.rtv11_.Get());
        else {rtv=self.rtv_->GetCPUDescriptorHandleForHeapStart();rtv.ptr+=self.index_*self.device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);}
        const float transparent[4]{};
        command->clear_render_target_view({rtv.ptr},transparent,0,nullptr);
        command->barrier(image,Usage::render_target,Usage::present);
        }
        ++self.captured_;
    }
    static void AfterGui(reshade::api::effect_runtime* runtime) {
        if(!active_ || runtime!=active_->effect_runtime_ || !active_->sequence_ || active_->closed_ || !active_->d11_)return;
        // Preserve the rendered UI before DXGI rotates D3D11 buffer identities.
        auto& self=*active_;auto* command=runtime->get_command_queue()->get_immediate_command_list();
        command->copy_resource(runtime->get_current_back_buffer(),{reinterpret_cast<uint64_t>(self.d11_->View(self.ui_bridge_.Get()))});
    }

public:
    void Resume(unsigned sequence,ID3D12Resource* output,ID3D12Resource* depth) {
        output_=output;sequence_=sequence;
        if(d11_){d11_->To11();depth=reinterpret_cast<ID3D12Resource*>(d11_->View(depth));}
        if(depth_resource_.handle==reinterpret_cast<uint64_t>(depth))return;
        if(depth_view_.handle){effect_runtime_->update_texture_bindings("DEPTH",{},{});effect_runtime_->get_device()->destroy_resource_view(depth_view_);}
        depth_view_={};depth_resource_={reinterpret_cast<uint64_t>(depth)};depth_ready_=false;
        if(depth) {
            const auto desc=effect_runtime_->get_device()->get_resource_desc(depth_resource_);
            const reshade::api::resource_view_desc view_desc(reshade::api::format_to_default_typed(desc.texture.format,0));
            if(!effect_runtime_->get_device()->create_resource_view(depth_resource_,reshade::api::resource_usage::shader_resource,view_desc,&depth_view_))
                throw std::runtime_error("ReShade resumed DEPTH semantic view creation failed");
        }
        effect_runtime_->update_texture_bindings("DEPTH",depth_view_,depth_view_);
    }
    bool Closed() const {return closed_;}
    ~PresentScene() {
        if(public_runtime_) {
            ngx_public_events::before_gui=nullptr;
            ngx_public_events::effects_finished=nullptr;
        }
        if(unregister_) {
            unregister_(reshade::addon_event::present,reinterpret_cast<void*>(&AfterPresentProcessing));
            unregister_(reshade::addon_event::reshade_begin_effects,reinterpret_cast<void*>(&BeforeEffects));
            unregister_(reshade::addon_event::reshade_finish_effects,reinterpret_cast<void*>(&AfterEffects));
            unregister_(reshade::addon_event::reshade_render_technique,reinterpret_cast<void*>(&AfterTechnique));
            unregister_(reshade::addon_event::reshade_reloaded_effects,reinterpret_cast<void*>(&ReloadedEffects));
            unregister_(reshade::addon_event::reshade_overlay,reinterpret_cast<void*>(&BeforeGui));
            unregister_(reshade::addon_event::reshade_present,reinterpret_cast<void*>(&AfterGui));
        }
        if(depth_view_.handle) {
            effect_runtime_->update_texture_bindings("DEPTH",{},{});
            effect_runtime_->get_device()->destroy_resource_view(depth_view_);
        }
        if(active_==this) active_=nullptr;
    }
    void Init(ID3D12Device* device,ID3D12CommandQueue* queue,IDXGISwapChain1* chain,ID3D12Resource* output,
              ID3D12Resource* depth,reshade::api::effect_runtime* effect_runtime,HMODULE provider,input_probe::NativeUiTransport* ui,const LaneInputContract& input_contract,HostD3D11* d11=nullptr,PublicRuntimeBackend* public_runtime=nullptr) {
        public_runtime_=public_runtime;
        device_=device; queue_=queue; output_=output; ui_=ui;d11_=d11;input_contract_=&input_contract;
        if(d11_)depth=reinterpret_cast<ID3D12Resource*>(d11_->View(depth));
        effect_runtime_=effect_runtime;
        depth_resource_={reinterpret_cast<uint64_t>(depth)};
        auto* api_device=effect_runtime->get_device();
        if(depth) {
        const auto depth_desc=api_device->get_resource_desc(depth_resource_);
        const reshade::api::resource_view_desc view_desc(reshade::api::format_to_default_typed(depth_desc.texture.format,0));
        if(!api_device->create_resource_view(depth_resource_,reshade::api::resource_usage::shader_resource,view_desc,&depth_view_))
            throw std::runtime_error("ReShade DEPTH semantic view creation failed");
        }
        Check(chain->QueryInterface(IID_PPV_ARGS(&chain_)),"scene Present swapchain");
        Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&prepare_allocator_)),"scene Present allocator");
        Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,prepare_allocator_.Get(),nullptr,IID_PPV_ARGS(&prepare_)),"scene Present list");
        Check(prepare_->Close(),"scene Present initial close");
        DXGI_SWAP_CHAIN_DESC1 chain_desc{}; Check(chain_->GetDesc1(&chain_desc),"scene Present description");
        if(d11_) {
            // D3D11 rotates buffer identities at Present; render through buffer 0.
            ComPtr<ID3D11Texture2D> buffer;Check(chain_->GetBuffer(0,IID_PPV_ARGS(&buffer)),"D3D11 scene buffer");
            Check(d11_->device->CreateRenderTargetView(buffer.Get(),nullptr,&rtv11_),"D3D11 scene target");
            auto desc=output->GetDesc();desc.Flags=(D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            ui_bridge_=Texture(device,desc,true,D3D12_RESOURCE_STATE_COMMON);d11_->View(ui_bridge_.Get());
            if(ui){
                D3D11_TEXTURE2D_DESC native{};buffer->GetDesc(&native);native.BindFlags=D3D11_BIND_RENDER_TARGET;
                native_ui_format11_=native.Format;
                native.Usage=D3D11_USAGE_DEFAULT;native.CPUAccessFlags=native.MiscFlags=0;
                Check(d11_->device->CreateTexture2D(&native,nullptr,&native_ui_image11_),"D3D11 native UI layer");
                Check(d11_->device->CreateRenderTargetView(native_ui_image11_.Get(),nullptr,&native_ui_rtv11_),"D3D11 native UI target");
            }
        } else {
        D3D12_DESCRIPTOR_HEAP_DESC heap{}; heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors=chain_desc.BufferCount+(ui?1:0);
        Check(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv_)),"scene Present RTV heap");
        auto rtv=rtv_->GetCPUDescriptorHandleForHeapStart();
        for(unsigned i=0;i<chain_desc.BufferCount;++i) {
            ComPtr<ID3D12Resource> buffer; Check(chain_->GetBuffer(i,IID_PPV_ARGS(&buffer)),"scene Present backbuffer");
            if(buffer->GetDesc().Format!=output->GetDesc().Format) throw std::runtime_error("Scene Present must preserve the NGX output format");
            device->CreateRenderTargetView(buffer.Get(),nullptr,rtv); rtv.ptr+=device->GetDescriptorHandleIncrementSize(heap.Type);
        }
        if(ui) {
            auto desc=output->GetDesc();desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            native_ui_image_=Texture(device,desc,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
            native_ui_rtv_=rtv;device->CreateRenderTargetView(native_ui_image_.Get(),nullptr,native_ui_rtv_);
        }
        }
        if(ui) {
            get_config_=Function<NativeUiColor::GetConfig>(provider,"ReShadeGetConfigValue");
            ui_image_=ui->CaptureTarget();
            Check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&ui_allocator_)),"scene UI allocator");
            Check(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,ui_allocator_.Get(),nullptr,IID_PPV_ARGS(&ui_copy_)),"scene UI list");
            Check(ui_copy_->Close(),"scene UI initial close");
            ui_conversion_.Init(device,native_ui_color_shader);
        }
        active_=this;
        if(public_runtime_) {
            if(!ngx_public_events::HasOverlay())throw std::runtime_error("Public effect runtime exposes no observed pre-GUI boundary");
            ngx_public_events::before_gui=[](auto* runtime){input_probe::NativeOverlay(runtime);BeforeGui(runtime);};
            ngx_public_events::effects_finished=&AfterEffects;
            return;
        }
        const auto register_event=Function<EventFunction>(provider,"ReShadeRegisterEvent");
        unregister_=Function<EventFunction>(provider,"ReShadeUnregisterEvent");
        register_event(reshade::addon_event::present,reinterpret_cast<void*>(&AfterPresentProcessing));
        register_event(reshade::addon_event::reshade_begin_effects,reinterpret_cast<void*>(&BeforeEffects));
        register_event(reshade::addon_event::reshade_finish_effects,reinterpret_cast<void*>(&AfterEffects));
        register_event(reshade::addon_event::reshade_render_technique,reinterpret_cast<void*>(&AfterTechnique));
        register_event(reshade::addon_event::reshade_reloaded_effects,reinterpret_cast<void*>(&ReloadedEffects));
        register_event(reshade::addon_event::reshade_overlay,reinterpret_cast<void*>(&BeforeGui));
        register_event(reshade::addon_event::reshade_present,reinterpret_cast<void*>(&AfterGui));
    }
    unsigned Draw(unsigned sequence,DWORD(*remaining)(),POINT cursor,Exchange exchange={},std::function<void(unsigned)> return_effects={},std::function<void()> presented={}) {
        // The caller waited for the previous result before reusing these lists.
        index_=d11_?0:chain_->GetCurrentBackBufferIndex();
        ComPtr<ID3D12Resource> buffer;ComPtr<ID3D11Texture2D> buffer11;
        if(d11_) {
            Check(chain_->GetBuffer(index_,IID_PPV_ARGS(&buffer11)),"D3D11 scene current buffer");
            d11_->To11();d11_->context->CopyResource(buffer11.Get(),d11_->View(output_.Get()));buffer=ui_bridge_;
        } else {
        Check(chain_->GetBuffer(index_,IID_PPV_ARGS(&buffer)),"scene Present current buffer");
        Check(prepare_allocator_->Reset(),"scene Present allocator reset"); Check(prepare_->Reset(prepare_allocator_.Get(),nullptr),"scene Present reset");
        D3D12_RESOURCE_BARRIER before[]={Transition(output_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE),
            Transition(buffer.Get(),D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_DEST)};
        prepare_->ResourceBarrier(2,before); prepare_->CopyResource(buffer.Get(),output_.Get());
        D3D12_RESOURCE_BARRIER after[]={Transition(output_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON),
            Transition(buffer.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PRESENT)};
        prepare_->ResourceBarrier(2,after);
        if(native_ui_image_) {const float transparent[4]{};prepare_->ClearRenderTargetView(native_ui_rtv_,transparent,0,nullptr);}
        Check(prepare_->Close(),"scene Present prepare close");
        ID3D12CommandList* prepare[]={prepare_.Get()};
        {twinmeleon::frame_timeline::Scope submission("host_scene_seed_submit",1);queue_->ExecuteCommandLists(1,prepare);}
        }
        sequence_=sequence;present_sequence_=sequence; captured_=0; effects_callbacks_=0;exchange_=std::move(exchange);exchanged_=false;closed_=false;
        return_effects_=std::move(return_effects);effects_returned_=false;return_cost_ns_=0;
        BeginObservation({d11_?reinterpret_cast<uint64_t>(buffer11.Get()):reinterpret_cast<uint64_t>(buffer.Get())});
        if(native_ui_image_) {std::scoped_lock lock(ngx_output::mutex);native_ui_draws_.Begin(buffer.Get(),native_ui_rtv_,buffer->GetDesc().Format,sequence);}
        if(native_ui_image11_){std::scoped_lock lock(ngx_output::mutex);native_ui_draws11_.Begin(buffer11.Get(),native_ui_rtv11_.Get(),native_ui_format11_);}
        const auto present_started=ngx_cost::Enabled()?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
        phase_started_=present_started;phase_return_cost_ns_=0;
        if(ngx_cost::Enabled())present_cpu_started_=ThreadCpuTicks();
        {ngx_cost::Scope cost(ngx_cost::host_native_present);
            if(public_runtime_) {
                public_runtime_->PresentCallbacks();
                AfterPresentProcessing(effect_runtime_->get_command_queue(),public_runtime_,nullptr,nullptr,0,nullptr);
                auto* command=effect_runtime_->get_command_queue()->get_immediate_command_list();
                BeforeEffects(effect_runtime_,command,{},{});
                public_runtime_->Update();
            }
            Check(chain_->Present(0,0),"NGX scene Present");
        }
        if(ngx_cost::Enabled()) {
            MarkPresentPhase(ngx_cost::host_present_gui_dxgi);
            const auto elapsed=static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-present_started).count());
            ngx_cost::Add(ngx_cost::host_present_outside_return,elapsed-return_cost_ns_);
        }
        const auto returned_sequence=sequence_;sequence_=0;
        if(captured_!=1) throw std::runtime_error("Scene Present requires exactly one public pre-GUI callback; actual="+std::to_string(captured_));
        if(exchange_ && !exchanged_)throw std::runtime_error("Split scene Present lacks its public Present checkpoint");
        if(return_effects_ && !closed_ && !effects_returned_)throw std::runtime_error("Split scene Present lacks its public FX return");
        // The native Present callbacks have returned. UI conversion/capture is
        // separate transport work and must not delay the game's confirmation.
        if(!closed_ && presented)presented();
        exchange_={};
        return_effects_={};
        if(d11_ && !closed_)d11_->To12();
        if(ui_ && !closed_) {
            ngx_cost::Scope cost(ngx_cost::host_ui_conversion);
            Check(ui_allocator_->Reset(),"scene UI allocator reset"); Check(ui_copy_->Reset(ui_allocator_.Get(),nullptr),"scene UI reset");
            D3D12_RESOURCE_BARRIER begin[]={Transition(buffer.Get(),d11_?D3D12_RESOURCE_STATE_COMMON:D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                Transition(ui_image_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS)};
            ui_copy_->ResourceBarrier(2,begin);
            const auto desc=buffer->GetDesc();
            const auto constants=ui_color_.Constants(static_cast<unsigned>(desc.Width),desc.Height);
            ui_conversion_.Draw(device_.Get(),ui_copy_.Get(),buffer.Get(),desc.Format,ui_image_.Get(),static_cast<unsigned>(desc.Width),desc.Height,static_cast<unsigned>(desc.Width),desc.Height,constants.data());
            D3D12_RESOURCE_BARRIER end[]={Transition(buffer.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,d11_?D3D12_RESOURCE_STATE_COMMON:D3D12_RESOURCE_STATE_PRESENT),
                Transition(ui_image_.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON)};
            ui_copy_->ResourceBarrier(2,end);
            ui_->RecordCapture(ui_copy_.Get(),ui_image_.Get(),D3D12_RESOURCE_STATE_COMMON,cursor);
            Check(ui_copy_->Close(),"scene UI close");
            ui_->SubmitCapture(ui_copy_.Get(),returned_sequence,remaining);
        }
        if(twmn_diagnostics::Detailed()) twmn_diagnostics::Record(std::cout)<<"{\"event\":\"host_scene_present\",\"sequence\":"<<returned_sequence<<",\"present_sequence\":"<<present_sequence_<<",\"split_boundaries\":"<<(exchanged_?"true":"false")<<",\"closing\":"<<(closed_?"true":"false")<<",\"format\":"<<output_->GetDesc().Format<<",\"pre_gui_captures\":"<<captured_<<",\"effects_callbacks\":"<<effects_callbacks_<<",\"native_ui_separate\":true,\"ui_color_space\":"<<ui_color_.space<<",\"ui_hdr_brightness\":"<<ui_color_.brightness<<",\"ui_sdr_normalized\":"<<(ui_?"true":"false")<<"}"<<std::endl;
        return ngx_output::Completed();
    }
};
}
