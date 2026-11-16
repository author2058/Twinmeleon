UINT subresources(State &s,ID3D12Resource* resource) {
    const auto shape=resource->GetDesc();
    if(shape.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)return 1;
    D3D12_FEATURE_DATA_FORMAT_INFO info{shape.Format,0};
    Check(s.device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_INFO,&info,sizeof(info)),"Downstream format planes");
    return shape.MipLevels*(shape.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE3D?1:shape.DepthOrArraySize)*info.PlaneCount;
}
void change_all(State &s,ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES before,const std::map<UINT,D3D12_RESOURCE_STATES>& before_parts,
    D3D12_RESOURCE_STATES after,const std::map<UINT,D3D12_RESOURCE_STATES>& after_parts) {
    if(before_parts.empty() && after_parts.empty()){change(list,resource,before,after);return;}
    const UINT count=subresources(s,resource);
    for(UINT part=0;part<count;++part) {
        const auto b=before_parts.contains(part)?before_parts.at(part):before;
        const auto a=after_parts.contains(part)?after_parts.at(part):after;
        if(a==b)continue;
        auto barrier=ngx_pixels::Change(resource,b,a);barrier.Transition.Subresource=part;list->ResourceBarrier(1,&barrier);
    }
}
void declare_seed_entry(State &s,Image &image,D3D12_RESOURCE_STATES required) {
    if(!image.pending_seed)return;
    auto &point=s.seed_points.at(image.pending_seed);
    if(point.entry_known && point.state!=required)
        throw std::runtime_error("Downstream seed branches require different entry states");
    point.state=required;point.entry_known=true;image.reset_state(required);image.pending_seed=0;
}
WritableTarget acquire_writable(State& s,ID3D12GraphicsCommandList* list,Image& image,ID3D12Resource* resource,
    D3D12_RESOURCE_STATES entry,bool preserve_borrowed) {
    const auto borrowed=image.borrowed_?image.resource_:ComPtr<ID3D12Resource>{};
    const auto borrowed_state=image.current_state(0);
    if(borrowed) {
        image.resource_=std::move(image.spare_);image.reset_state(image.spare_state_);image.borrowed_=false;
    }
    const auto shape=resource->GetDesc();
    const auto previous=image.resource_?image.resource_->GetDesc():D3D12_RESOURCE_DESC{};
    const bool allocated=!image.resource_ || previous.Flags!=shape.Flags || !input_probe::SameShape(previous,shape);
    if(allocated) {
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        const auto initial=borrowed?D3D12_RESOURCE_STATE_COMMON:entry;
        image.resource_.Reset();
        Check(s.device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&shape,initial,
            nullptr,IID_PPV_ARGS(&image.resource_)),"Downstream writable image");++s.private_allocations;
        image.resource_->SetName(s.branch?L"Twmn.G3.Private.B":L"Twmn.G3.Private.A");image.reset_state(initial);
    }
    if(borrowed && preserve_borrowed) {
        change(list,image.writable(),image.current_state(0),D3D12_RESOURCE_STATE_COPY_DEST);
        change(list,borrowed.Get(),borrowed_state,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyResource(image.writable(),borrowed.Get());
        change(list,borrowed.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,borrowed_state);
        change(list,image.writable(),D3D12_RESOURCE_STATE_COPY_DEST,entry);image.reset_state(entry);
    }
    return {image.writable(),allocated};
}
Image &clone(State &s, ID3D12GraphicsCommandList *list, ID3D12Resource *resource,
    D3D12_RESOURCE_STATES original_state, const std::map<UINT,D3D12_RESOURCE_STATES> *use_parts = nullptr, bool refresh = false) {
    ngx_cost::Scope cost(ngx_cost::replay_clone);
    auto &image = s.work().images[resource];
    // A shared native snapshot is read-only, even when this side changes stage.
    if(image.borrowed() && image.epoch!=s.epoch)image.release_borrow();
    if(image.borrowed()) {
        acquire_writable(s,list,image,resource,original_state,true);
        for(UINT part=0;part<subresources(s,resource);++part)image.initialized.insert(part);
    }
    const bool new_lifetime=image.forgotten;
    const auto shape = resource->GetDesc();
    const auto count=subresources(s,resource);
    std::map<UINT,D3D12_RESOURCE_STATES> selected;
    if(use_parts)selected=*use_parts;
    else for(UINT part=0;part<count;++part)selected[part]=s.substates[resource].contains(part)?s.substates[resource].at(part):original_state;
    if(image.epoch!=s.epoch || refresh || new_lifetime){image.initialized.clear();image.diagnostic_use_lists.clear();image.diagnostic_writer.clear();image.diagnostic_first_writer.clear();}
    if (image.epoch == s.epoch && !refresh) {
        if(image.pending_seed && use_parts && !use_parts->empty())declare_seed_entry(s,image,use_parts->begin()->second);
        image.presentation=s.serial+1;
        if(use_parts) {
            for(const auto &[part,value]:*use_parts) {
                if(!image.initialized.contains(part))continue;
                const auto current=image.current_state(part);
                if(current!=value) {
                    d3d12_replay_resource_parts::transition(list,image.writable(),part,current,value);
                    image.set_part(part,value);touch(s,list);
                    image.state_source=s.source;image.state_list=list;image.state_origin="view_use";image.state_stack_frames=0;
                }
            }
        }
    }
    for(auto it=selected.begin();it!=selected.end();) {
        if(it->first>=count)throw std::runtime_error("Downstream copy view exceeds resource subresources");
        if(image.initialized.contains(it->first))it=selected.erase(it);else ++it;
    }
    if(selected.empty())return image;
    if(!s.directory.empty())s.event("\"event\":\"clone\",\"source\":" + std::to_string(s.source) +
        ",\"side\":" + std::to_string(s.branch) + ",\"list\":" + std::to_string(reinterpret_cast<uintptr_t>(list)) +
        ",\"thread\":" + std::to_string(GetCurrentThreadId()) + ",\"selected_state\":" + std::to_string(original_state) + state_evidence(s,resource));
    if(acquire_writable(s,list,image,resource,D3D12_RESOURCE_STATE_COPY_DEST).allocated) {
        image.immediate_range={};
        image.initialized.clear();
    }
    if(s.validation && s.branch==0 && shape.MipLevels>1 && !s.reported_multimip_copy) {
        std::string parts="[",uses="[";
        for(UINT part=0;part<count;++part){if(part)parts+=',';parts+=std::to_string(s.substates[resource].contains(part)?s.substates[resource].at(part):original_state);}
        for(const auto& [part,value]:selected){if(uses.size()>1)uses+=',';uses+=std::to_string(part);}
        logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_multimip_copy\",\"source\":"+std::to_string(s.source)+
            ",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(resource))+",\"width\":"+std::to_string(shape.Width)+
            ",\"height\":"+std::to_string(shape.Height)+",\"flags\":"+std::to_string(shape.Flags)+",\"states\":"+parts+"],\"writable_parts\":"+uses+"]}");
        s.reported_multimip_copy=true;
    }
    // A native pointer can be reused for a new buffer while its old private
    // allocation is still reusable. Its GPU address belongs to the new lifetime.
    if(shape.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER && (new_lifetime || !image.immediate_range.original))
        image.immediate_range={resource->GetGPUVirtualAddress(),image.read()->GetGPUVirtualAddress(),shape.Width};
    auto source_states=selected;
    if(command_replay_depth)for(auto &[part,value]:source_states)
        if(!s.enhanced_layouts.find(resource,part))value=native_state(s,resource,part);
    d3d12_enhanced_layouts::LegacyCopy enhanced_copy(list,resource,source_states,s.enhanced_layouts,interleaved_commands_depth!=0);
    if(enhanced_copy.active())++s.enhanced_copy_bridges;
    if(s.validation && s.branch==0) {
        ComPtr<ID3D12DebugCommandList> debug;
        auto actual=native(list);const auto unwrapped=actual.Get();
        if(const auto resolve=native_recording_resolver.load(std::memory_order_acquire))actual=resolve(actual.Get());
        Check(actual->QueryInterface(IID_PPV_ARGS(&debug)),"Downstream validation command list");
        if(!s.reported_validation_list) {
            logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_validation_recording\",\"public_list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+
                ",\"unwrapped_list\":"+std::to_string(reinterpret_cast<uintptr_t>(unwrapped))+
                ",\"recording_list\":"+std::to_string(reinterpret_cast<uintptr_t>(actual.Get()))+"}");s.reported_validation_list=true;
        }
        bool matches=true;
        for(const auto& [part,value]:source_states)matches&=debug->AssertResourceState(resource,part,value)!=FALSE;
        if(!matches) {
            std::string parts="[";for(const auto &[part,value]:source_states){if(parts.size()>1)parts+=',';parts+="{\"part\":"+std::to_string(part)+",\"state\":"+std::to_string(value)+"}";}
            logging::Checkpoint(logging::Level::error,"{\"event\":\"g3_clone_state_assert\",\"source\":"+std::to_string(s.source)+
                ",\"list\":"+std::to_string(reinterpret_cast<uintptr_t>(list))+",\"copy_state\":"+std::to_string(original_state)+
                ",\"copy_parts\":"+parts+"]"+state_evidence(s,resource)+"}");
            throw std::runtime_error("Downstream original copy state differs from API validation");
        }
    }
    image.copy_parts(list,resource,source_states);
    for(const auto &[part,value]:selected) {
        const auto before=image.current_state(part);
        d3d12_replay_resource_parts::transition(list,image.writable(),part,before,value);image.set_part(part,value);
    }
    for(const auto& [part,value]:selected)image.initialized.insert(part);
    image.epoch = s.epoch; image.presentation=s.serial+1;image.forgotten = false;
    image.state_source=s.source;image.state_list=list;image.state_before=image.state_after=original_state;image.state_origin="clone";
    if(s.validation) {
        image.diagnostic_use_lists.insert(native(list).Get());
        image.state_stack_frames=CaptureStackBackTrace(0,static_cast<DWORD>(image.state_stack.size()),image.state_stack.data(),nullptr);
        for(const auto &[part,value]:selected)remember_state(s,resource,list,part,value,value,"clone");
    }
    touch(s, list);
    return image;
}
std::map<UINT,D3D12_RESOURCE_STATES> writable_parts(const View &view) {
    const auto shape=view.resource->GetDesc();
    UINT mip=0,first=0,count=1,plane=0;
    if(view.implicit)count=shape.Dimension==D3D12_RESOURCE_DIMENSION_TEXTURE3D?1:shape.DepthOrArraySize;
    else if(view.kind==3)switch(view.uav.ViewDimension) {
    case D3D12_UAV_DIMENSION_TEXTURE1D: mip=view.uav.Texture1D.MipSlice;break;
    case D3D12_UAV_DIMENSION_TEXTURE1DARRAY: mip=view.uav.Texture1DArray.MipSlice;first=view.uav.Texture1DArray.FirstArraySlice;count=view.uav.Texture1DArray.ArraySize;break;
    case D3D12_UAV_DIMENSION_TEXTURE2D: mip=view.uav.Texture2D.MipSlice;plane=view.uav.Texture2D.PlaneSlice;break;
    case D3D12_UAV_DIMENSION_TEXTURE2DARRAY: mip=view.uav.Texture2DArray.MipSlice;first=view.uav.Texture2DArray.FirstArraySlice;count=view.uav.Texture2DArray.ArraySize;plane=view.uav.Texture2DArray.PlaneSlice;break;
    case D3D12_UAV_DIMENSION_TEXTURE3D: mip=view.uav.Texture3D.MipSlice;break;
    default:break;
    }
    else switch(view.rtv.ViewDimension) {
    case D3D12_RTV_DIMENSION_TEXTURE1D: mip=view.rtv.Texture1D.MipSlice;break;
    case D3D12_RTV_DIMENSION_TEXTURE1DARRAY: mip=view.rtv.Texture1DArray.MipSlice;first=view.rtv.Texture1DArray.FirstArraySlice;count=view.rtv.Texture1DArray.ArraySize;break;
    case D3D12_RTV_DIMENSION_TEXTURE2D: mip=view.rtv.Texture2D.MipSlice;plane=view.rtv.Texture2D.PlaneSlice;break;
    case D3D12_RTV_DIMENSION_TEXTURE2DARRAY: mip=view.rtv.Texture2DArray.MipSlice;first=view.rtv.Texture2DArray.FirstArraySlice;count=view.rtv.Texture2DArray.ArraySize;plane=view.rtv.Texture2DArray.PlaneSlice;break;
    case D3D12_RTV_DIMENSION_TEXTURE2DMSARRAY: first=view.rtv.Texture2DMSArray.FirstArraySlice;count=view.rtv.Texture2DMSArray.ArraySize;break;
    case D3D12_RTV_DIMENSION_TEXTURE3D: mip=view.rtv.Texture3D.MipSlice;break;
    default: break;
    }
    if(count==UINT_MAX) {
        static std::atomic<bool> reported=false;
        if(!reported.exchange(true,std::memory_order_relaxed))
            logging::Checkpoint(logging::Level::info,"{\"event\":\"postfx_writable_range_normalized\",\"resource\":"+
                std::to_string(reinterpret_cast<uintptr_t>(view.resource))+",\"kind\":"+std::to_string(view.kind)+
                ",\"dimension\":"+std::to_string(shape.Dimension)+",\"mips\":"+std::to_string(shape.MipLevels)+
                ",\"arrays\":"+std::to_string(shape.DepthOrArraySize)+",\"first\":"+std::to_string(first)+
                ",\"count\":"+std::to_string(count)+"}");
    }
    return d3d12_replay_resource_parts::writable_range(shape,mip,first,count,plane,
        view.kind==3?D3D12_RESOURCE_STATE_UNORDERED_ACCESS:D3D12_RESOURCE_STATE_RENDER_TARGET);
}
D3D12_RESOURCE_STATES known(State &s, ID3D12Resource *resource) {
    const auto found = s.states.find(resource);
    if (found == s.states.end()) {
        if(deferred_commands_enabled.load(std::memory_order_relaxed)) {
            // This resource may have reached its entry state in an upstream
            // original list, outside the private branch. Import that real
            // queue state rather than CPU recording order or guessed COMMON.
            const auto count=subresources(s,resource);std::map<UINT,D3D12_RESOURCE_STATES> parts;
            for(UINT part=0;part<count;++part)parts[part]=native_state(s,resource,part);
            const auto base=parts.at(0);s.states[resource]=base;s.substates[resource]=std::move(parts);
            if(s.validation && !s.submitted_import_reported){logging::Checkpoint(logging::Level::info,"{\"event\":\"g3_imported_submitted_state\",\"resource\":"+std::to_string(reinterpret_cast<uintptr_t>(resource))+",\"source\":"+std::to_string(s.source)+",\"parts\":"+std::to_string(count)+",\"base\":"+std::to_string(base)+"}");s.submitted_import_reported=true;}
            return base;
        }
        throw std::runtime_error("Downstream resource state has no observed transition resource=" +
            std::to_string(reinterpret_cast<uintptr_t>(resource)));
    }
    if(auto parts=s.substates.find(resource);parts!=s.substates.end() && subresources(s,resource)==1 && parts->second.contains(0))
        return parts->second.at(0);
    return found->second;
}
D3D12_RESOURCE_STATES private_entry_state(State& s,ID3D12Resource* resource) {
    // This is the independent legacy shadow's state after its seed copy, not
    // an interpretation of the original enhanced layout. LegacyCopy performs
    // and restores the real native COMMON handoff around that copy.
    return s.enhanced_layouts.contains(resource)?D3D12_RESOURCE_STATE_COMMON:known(s,resource);
}
