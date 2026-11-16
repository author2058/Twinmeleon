std::string diagnostic_dependency(ID3D12Resource* resource) {
    std::string result="null";
    invoke([&](State& s){if(!s.validation)return;
        for(const auto& branch:s.branches)if(const auto found=branch.images.find(native(resource).Get());found!=branch.images.end() && found->second.epoch==s.epoch) {
            const auto& image=found->second;
            result="{\"source\":"+std::to_string(s.source)+",\"epoch\":"+std::to_string(s.epoch)+",\"origin\":\""+image.state_origin+
                "\",\"first_writer\":"+(image.diagnostic_first_writer.empty()?"null":image.diagnostic_first_writer)+
                ",\"writer\":"+(image.diagnostic_writer.empty()?"null":image.diagnostic_writer)+"}";break;
        }
    });return result;
}
std::string buffer_writer_evidence(State& s,const Context& context,ID3D12GraphicsCommandList* list,
    const std::vector<Table>& bound,bool compute,bool dependent) {
    if(!s.validation)return {};
    bool buffer_write=false;
    for(const auto& table:bound)for(UINT i=0;i<table.views.size();++i)if(const auto& view=table.views[i];
        table.declared[i] && view && !view->retired() && view->kind==3 && view->resource &&
        view->resource->GetDesc().Dimension==D3D12_RESOURCE_DIMENSION_BUFFER)buffer_write=true;
    if(!buffer_write)return {};
    std::ostringstream value;value<<"{\"source\":"<<s.source<<",\"epoch\":"<<s.epoch<<",\"operation\":\""<<(compute?"dispatch":"draw")<<"\",\"pipeline\":"<<reinterpret_cast<uintptr_t>(context.program_source)
        <<",\"list\":"<<reinterpret_cast<uintptr_t>(list)<<",\"observed_dependency_before_write\":"<<(dependent?"true":"false")
        <<",\"reflection_status\":"<<static_cast<unsigned>(context.program?context.program->status:E_NOINTERFACE)<<",\"shader_bindings\":[";
    bool comma=false;
    if(context.program)for(const auto& binding:context.program->bindings){if(comma)value<<',';comma=true;
        value<<"{\"first\":"<<binding.first<<",\"count\":"<<binding.count<<",\"space\":"<<binding.space<<",\"kind\":"<<binding.kind<<'}';}
    value<<"],\"views\":[";comma=false;
    for(const auto& table:bound)for(UINT i=0;i<table.views.size();++i)if(const auto& view=table.views[i];table.declared[i] && view && !view->retired()) {
        if(comma)value<<',';comma=true;const auto shape=view->resource?view->resource->GetDesc():D3D12_RESOURCE_DESC{};
        value<<"{\"parameter\":"<<table.parameter<<",\"index\":"<<i<<",\"kind\":"<<view->kind<<",\"resource\":"<<reinterpret_cast<uintptr_t>(view->resource)
            <<",\"dimension\":"<<shape.Dimension<<",\"width\":"<<shape.Width<<",\"height\":"<<shape.Height
            <<",\"private_before_write\":"<<(view->resource && owns(s,view->resource)?"true":"false")<<",\"is_ngx_seed\":"<<(view->resource==s.seed?"true":"false")<<'}';
    }
    value<<"]}";return value.str();
}
std::string copy_writer_evidence(State& s,ID3D12GraphicsCommandList* list,ID3D12Resource* destination,ID3D12Resource* source) {
    if(!s.validation || destination->GetDesc().Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER)return {};
    return "{\"source\":"+std::to_string(s.source)+",\"epoch\":"+std::to_string(s.epoch)+",\"operation\":\"copy\",\"list\":"+
        std::to_string(reinterpret_cast<uintptr_t>(list))+",\"input\":"+std::to_string(reinterpret_cast<uintptr_t>(source))+
        ",\"input_dimension\":"+std::to_string(source->GetDesc().Dimension)+",\"input_private\":"+(owns(s,source)?"true":"false")+
        ",\"input_is_seed\":"+(source==s.seed?"true":"false")+",\"output_private_before_write\":"+(owns(s,destination)?"true":"false")+"}";
}
// The existing finite pixel request also records the potential resource graph.
// No graph, table walk or text is produced by ordinary audience publishing.
void record_operation_dependencies(State& s,const Context& context,ID3D12GraphicsCommandList* list,
    const std::vector<Table>& bound,bool compute,bool selected,bool argument_dependency) {
    if(!s.manual_capture || s.captured || s.branch || s.directory.empty())return;
    std::map<ID3D12Resource*,std::pair<UINT,UINT>> inputs;
    std::set<ID3D12Resource*> outputs;
    UINT64 descriptors=0,declared=0;
    for(const auto& table:bound) {
        descriptors+=table.views.size();
        for(const auto& [resource,image]:s.work().images) {
            if(image.epoch!=s.epoch)continue;
            const auto slots=table.backing->resources.find(resource);
            if(slots==table.backing->resources.end())continue;
            for(const auto slot:slots->second)if(const auto& view=table.views[slot];view && !view->retired() && view->resource==resource) {
                auto& count=inputs[resource];++(table.declared[slot]?count.first:count.second);
            }
        }
        for(UINT slot=0;slot<table.views.size();++slot)if(table.declared[slot]) {
            ++declared;
            if(const auto& view=table.views[slot];view && !view->retired() && view->kind==3 && view->resource)outputs.insert(view->resource);
        }
    }
    bool target_private=false;
    if(!compute) {
        for(const auto handle:context.targets)if(const auto resource=lookup(s,handle,true).resource) {
            outputs.insert(resource);target_private|=owns(s,resource);
        }
        if(context.depth.ptr)if(const auto resource=lookup(s,context.depth,true).resource) {
            outputs.insert(resource);target_private|=owns(s,resource);
        }
    }
    std::ostringstream value;value<<"\"event\":\"operation_dependencies\",\"source\":"<<s.source
        <<",\"epoch\":"<<s.epoch<<",\"serial\":"<<s.serial<<",\"pipeline\":"<<reinterpret_cast<uintptr_t>(context.program_source)
        <<",\"list\":"<<reinterpret_cast<uintptr_t>(list)<<",\"kind\":"<<operation_trace::current_kind()
        <<",\"compute\":"<<(compute?"true":"false")<<",\"selected\":"<<(selected?"true":"false")
        <<",\"argument_dependency\":"<<(argument_dependency?"true":"false")<<",\"target_private\":"<<(target_private?"true":"false")
        <<",\"descriptors\":"<<descriptors<<",\"declared\":"<<declared<<",\"potential_private_inputs\":[";
    bool comma=false;
    for(const auto& [resource,count]:inputs) {
        if(comma)value<<',';comma=true;
        value<<"{\"resource\":"<<reinterpret_cast<uintptr_t>(resource)<<",\"declared_slots\":"<<count.first
            <<",\"undeclared_slots\":"<<count.second<<",\"seed\":"<<(resource==s.seed?"true":"false")
            <<",\"private_state\":"<<s.work().images.at(resource).current_state(0)<<'}';
    }
    value<<"],\"outputs\":[";comma=false;
    for(auto* resource:outputs) {
        if(comma)value<<',';comma=true;const auto shape=resource->GetDesc();
        value<<"{\"resource\":"<<reinterpret_cast<uintptr_t>(resource)<<",\"private_before\":"<<(owns(s,resource)?"true":"false")
            <<",\"dimension\":"<<shape.Dimension<<",\"width\":"<<shape.Width<<",\"height\":"<<shape.Height<<'}';
    }
    value<<']';s.event(value.str());
}
