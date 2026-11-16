// Included inside continuation after CallNativeSlot. Normalize ordinary render
// passes so the existing adjacent private/native operations can change targets.
// The original recorded list remains untouched and is used if preparation fails.
namespace render_pass_tape {
struct Pass {
    std::vector<D3D12_RENDER_PASS_RENDER_TARGET_DESC> colors;
    std::optional<D3D12_RENDER_PASS_DEPTH_STENCIL_DESC> depth;
    std::shared_ptr<ngx_command_tape::FrozenDescriptors> color_views,depth_view;
    D3D12_RENDER_PASS_FLAGS flags{};
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> targets;
    std::vector<std::vector<D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS>> resolve_ranges;
    std::vector<ComPtr<ID3D12Resource>> resolve_resources;
    void Validate() const {
        if(flags&~D3D12_RENDER_PASS_FLAG_ALLOW_UAV_WRITES)
            throw twinmeleon::downstream_replay::unsupported_operation("Render pass flags "+std::to_string(flags));
        const auto access=[](D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE begin,D3D12_RENDER_PASS_ENDING_ACCESS_TYPE end,bool no_access) {
            if((begin==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_DISCARD || begin==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE || begin==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR) &&
               (end==D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_DISCARD || end==D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE))return;
            if(no_access && begin==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS && end==D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_NO_ACCESS)return;
            throw twinmeleon::downstream_replay::unsupported_operation("Render pass access "+std::to_string(begin)+"/"+std::to_string(end));
        };
        for(const auto& color:colors)access(color.BeginningAccess.Type,color.EndingAccess.Type,false);
        if(depth) {
            access(depth->DepthBeginningAccess.Type,depth->DepthEndingAccess.Type,true);
            access(depth->StencilBeginningAccess.Type,depth->StencilEndingAccess.Type,true);
        }
    }
    template<class Color,class Depth> void Clears(Color color,Depth clear_depth) const {
        for(const auto& target:colors)if(target.BeginningAccess.Type==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR)
            color(target.cpuDescriptor,target.BeginningAccess.Clear.ClearValue.Color);
        if(!depth)return;
        unsigned planes=0;
        if(depth->DepthBeginningAccess.Type==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR)planes|=D3D12_CLEAR_FLAG_DEPTH;
        if(depth->StencilBeginningAccess.Type==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR)planes|=D3D12_CLEAR_FLAG_STENCIL;
        if(planes)clear_depth(depth->cpuDescriptor,static_cast<D3D12_CLEAR_FLAGS>(planes),
            planes&D3D12_CLEAR_FLAG_DEPTH?depth->DepthBeginningAccess.Clear.ClearValue.DepthStencil.Depth:1.0F,
            planes&D3D12_CLEAR_FLAG_STENCIL?depth->StencilBeginningAccess.Clear.ClearValue.DepthStencil.Stencil:UINT8(0));
    }
    const D3D12_CPU_DESCRIPTOR_HANDLE* DepthTarget() const {
        return depth && (depth->DepthBeginningAccess.Type!=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS ||
            depth->StencilBeginningAccess.Type!=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS)?&depth->cpuDescriptor:nullptr;
    }
    void Private(ID3D12GraphicsCommandList* to) const {
        const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
        try { Validate(); }
        catch(const twinmeleon::downstream_replay::unsupported_operation& error) {
            if(tap && tap->unsupported)tap->unsupported(error.what());
            twinmeleon::downstream_replay::native_only_render_pass=1;
            return;
        }
        if(!tap)return;
        tap->targets(to,UINT(targets.size()),targets.data(),FALSE,DepthTarget());
        Clears([&](auto handle,const FLOAT* color){tap->clear_target(to,handle,color,0,nullptr);},
            [&](auto handle,auto planes,auto value,auto stencil){tap->clear_depth(to,handle,planes,value,stencil,0,nullptr);});
        static std::atomic<bool> reported=false;
        if(!reported.exchange(true)) {
            std::string detail="Downstream render pass normalized: targets="+std::to_string(colors.size())+", flags="+std::to_string(flags);
            for(const auto& color:colors)detail+=", access="+std::to_string(color.BeginningAccess.Type)+"/"+std::to_string(color.EndingAccess.Type);
            twinmeleon::logging::Write(twinmeleon::logging::Level::info,detail);
        }
    }
    void Native(ID3D12GraphicsCommandList* to) const {
        if(twinmeleon::downstream_replay::native_only_render_pass) {
            ComPtr<ID3D12GraphicsCommandList4> pass_list;
            Check(to->QueryInterface(IID_PPV_ARGS(&pass_list)),"native-only render pass interface");
            pass_list->BeginRenderPass(UINT(colors.size()),colors.data(),depth?&*depth:nullptr,flags);
            return;
        }
        using Bind=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
        CallNativeSlot<Bind>(46,to,UINT(targets.size()),targets.data(),FALSE,DepthTarget());
        Clears([&](auto handle,const FLOAT* color){
            using Clear=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,const FLOAT*,UINT,const D3D12_RECT*);
            CallNativeSlot<Clear>(48,to,handle,color,0,nullptr);
        },[&](auto handle,auto planes,auto value,auto stencil){
            using Clear=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,D3D12_CPU_DESCRIPTOR_HANDLE,D3D12_CLEAR_FLAGS,FLOAT,UINT8,UINT,const D3D12_RECT*);
            CallNativeSlot<Clear>(47,to,handle,planes,value,stencil,0,nullptr);
        });
        // DISCARD permits preserving old contents. No replacement clear is
        // invented; PRESERVE and the original draw ordering remain unchanged.
    }
};
inline std::shared_ptr<Pass> Capture(ID3D12GraphicsCommandList* list,UINT count,
    const D3D12_RENDER_PASS_RENDER_TARGET_DESC* colors,const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC* depth,D3D12_RENDER_PASS_FLAGS flags) {
    auto pass=std::make_shared<Pass>();pass->flags=flags;
    if(count)pass->colors.assign(colors,colors+count);
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> handles;
    for(const auto& color:pass->colors)handles.push_back(color.cpuDescriptor);
    // NO_ACCESS render targets are rejected at execution, before these saved
    // handles are consumed. Their descriptor is allowed to be null at capture.
    if(std::none_of(pass->colors.begin(),pass->colors.end(),[](const auto& value){return value.BeginningAccess.Type==D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS;})) {
        pass->color_views=ngx_command_tape::Freeze(list,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,count,handles.data());
        for(UINT i=0;i<count;++i)pass->colors[i].cpuDescriptor=pass->color_views->values[i];
    }
    for(const auto& color:pass->colors)pass->targets.push_back(color.cpuDescriptor);
    if(depth) {
        pass->depth=*depth;
        if(depth->DepthBeginningAccess.Type!=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS || depth->StencilBeginningAccess.Type!=D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS) {
            pass->depth_view=ngx_command_tape::Freeze(list,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1,&depth->cpuDescriptor);
            pass->depth->cpuDescriptor=pass->depth_view->values[0];
        }
    }
    const auto freeze_resolve=[&](D3D12_RENDER_PASS_ENDING_ACCESS& ending) {
        if(ending.Type!=D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE)return;
        auto& resolve=ending.Resolve;
        pass->resolve_ranges.emplace_back(resolve.pSubresourceParameters,resolve.pSubresourceParameters+resolve.SubresourceCount);
        resolve.pSubresourceParameters=pass->resolve_ranges.back().data();
        pass->resolve_resources.emplace_back(resolve.pSrcResource);pass->resolve_resources.emplace_back(resolve.pDstResource);
        ngx_command_tape::Reference(resolve.pSrcResource);ngx_command_tape::Reference(resolve.pDstResource);
    };
    for(auto& color:pass->colors)freeze_resolve(color.EndingAccess);
    if(pass->depth){freeze_resolve(pass->depth->DepthEndingAccess);freeze_resolve(pass->depth->StencilEndingAccess);}
    return pass;
}
inline void EndPrivate(ID3D12GraphicsCommandList* to) {
    if(twinmeleon::downstream_replay::native_only_render_pass)return;
    if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed))tap->targets(to,0,nullptr,FALSE,nullptr);
}
inline void EndNative(ID3D12GraphicsCommandList* to) {
    if(twinmeleon::downstream_replay::native_only_render_pass) {
        ComPtr<ID3D12GraphicsCommandList4> pass_list;Check(to->QueryInterface(IID_PPV_ARGS(&pass_list)),"native-only render pass end interface");
        pass_list->EndRenderPass();twinmeleon::downstream_replay::native_only_render_pass=0;return;
    }
    using Bind=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,BOOL,const D3D12_CPU_DESCRIPTOR_HANDLE*);
    CallNativeSlot<Bind>(46,to,0,nullptr,FALSE,nullptr);
}
}
