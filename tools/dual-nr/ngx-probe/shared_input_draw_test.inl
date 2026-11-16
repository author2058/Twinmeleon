// Exercise the production binding path with a private render target and the
// native input heap. A private resource in unused t1 must not change t0 or
// allocate/copy a private shader heap. The unused resource stays in UAV state.
void SharedInputDrawTest(Gpu& gpu,State& state,ID3D12Resource* unused,ID3D12Resource* input) {
    const char vertex_code[]="float4 main(uint id:SV_VertexID):SV_Position{float2 p=float2((id<<1)&2,id&2);return float4(p*float2(2,-2)+float2(-1,1),0,1);}";
    const char pixel_code[]="Texture2D<uint> source:register(t0);float4 main():SV_Target{return float4(source.Load(int3(0,0,0))/255.0,0,0,1);}";
    ComPtr<ID3DBlob> vertex,pixel,error,root_blob;
    Check(D3DCompile(vertex_code,sizeof(vertex_code)-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&vertex,&error),"shared input vertex shader");
    Check(D3DCompile(pixel_code,sizeof(pixel_code)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&pixel,&error),"shared input pixel shader");
    D3D12_DESCRIPTOR_RANGE range{};range.RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;range.NumDescriptors=2;
    D3D12_ROOT_PARAMETER parameter{};parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameter.DescriptorTable={1,&range};parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC root_shape{};root_shape.NumParameters=1;root_shape.pParameters=&parameter;
    Check(D3D12SerializeRootSignature(&root_shape,D3D_ROOT_SIGNATURE_VERSION_1,&root_blob,&error),"shared input root bytes");
    ComPtr<ID3D12RootSignature> root;
    Check(gpu.device->CreateRootSignature(0,root_blob->GetBufferPointer(),root_blob->GetBufferSize(),IID_PPV_ARGS(&root)),"shared input root");
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline{};pipeline.pRootSignature=root.Get();
    pipeline.VS={vertex->GetBufferPointer(),vertex->GetBufferSize()};pipeline.PS={pixel->GetBufferPointer(),pixel->GetBufferSize()};
    pipeline.SampleMask=UINT_MAX;pipeline.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pipeline.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;pipeline.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;pipeline.RasterizerState.DepthClipEnable=TRUE;
    pipeline.BlendState.RenderTarget[0].RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    auto& blend=pipeline.BlendState.RenderTarget[0];blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;
    blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.LogicOp=D3D12_LOGIC_OP_NOOP;
    pipeline.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_LESS;
    pipeline.NumRenderTargets=1;pipeline.RTVFormats[0]=DXGI_FORMAT_R8G8B8A8_UNORM;pipeline.SampleDesc.Count=1;
    ComPtr<ID3D12PipelineState> pso;Check(gpu.device->CreateGraphicsPipelineState(&pipeline,IID_PPV_ARGS(&pso)),"shared input PSO");
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=2;
    Table table;table.backing=std::make_shared<Backing>();
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&table.backing->original)),"shared input CPU heap");
    heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;ComPtr<ID3D12DescriptorHeap> shader;
    Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&shader)),"shared input GPU heap");
    const auto stride=gpu.device->GetDescriptorHandleIncrementSize(heap.Type);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};srv.Format=DXGI_FORMAT_R32_UINT;srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;srv.Texture2D.MipLevels=1;
    for(UINT i=0;i<2;++i) {
        const D3D12_CPU_DESCRIPTOR_HANDLE from{table.backing->original->GetCPUDescriptorHandleForHeapStart().ptr+SIZE_T(i)*stride};
        const D3D12_CPU_DESCRIPTOR_HANDLE to{shader->GetCPUDescriptorHandleForHeapStart().ptr+SIZE_T(i)*stride};
        gpu.device->CreateShaderResourceView(i?unused:input,&srv,from);gpu.device->CopyDescriptorsSimple(1,to,from,heap.Type);
    }
    table.views.resize(2);table.declared.resize(2);table.declared.set(0,true);
    table.views.set(0,std::make_shared<View>(View{input}));table.views.set(1,std::make_shared<View>(View{unused}));
    table.backing->resources[input].insert(0);table.backing->resources[unused].insert(1);table.backing->ranges={{0,2}};
    Context context;context.graphics_prepared.key={88};context.heaps={shader.Get()};context.native_heaps=context.heaps;
    context.graphics_tables[0]=shader->GetGPUDescriptorHandleForHeapStart();Drawing draw;draw.tables.push_back(table);
    const auto versions=state.private_descriptor_versions;prepare_private_descriptors(state,context,draw,false);
    if(draw.shader || !draw.original_bindings || state.private_descriptor_versions!=versions)
        throw std::runtime_error("Unused private slot duplicated native shader inputs");
    D3D12_RESOURCE_DESC shape{};shape.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;shape.Width=shape.Height=4;
    shape.DepthOrArraySize=shape.MipLevels=shape.SampleDesc.Count=1;shape.Format=DXGI_FORMAT_R8G8B8A8_UNORM;shape.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    std::array<ComPtr<ID3D12Resource>,2> outputs;for(auto& output:outputs)output=Texture(gpu.device.Get(),shape,false,D3D12_RESOURCE_STATE_RENDER_TARGET);
    heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    ComPtr<ID3D12DescriptorHeap> rtv;Check(gpu.device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtv)),"shared input render targets");
    const auto rtv_stride=gpu.device->GetDescriptorHandleIncrementSize(heap.Type);
    gpu.Begin();gpu.list->SetPipelineState(pso.Get());gpu.list->SetGraphicsRootSignature(root.Get());
    gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    D3D12_VIEWPORT viewport{0,0,4,4,0,1};D3D12_RECT scissor{0,0,4,4};gpu.list->RSSetViewports(1,&viewport);gpu.list->RSSetScissorRects(1,&scissor);
    auto readable=Transition(input,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);gpu.list->ResourceBarrier(1,&readable);
    for(UINT i=0;i<2;++i) {
        const D3D12_CPU_DESCRIPTOR_HANDLE target{rtv->GetCPUDescriptorHandleForHeapStart().ptr+SIZE_T(i)*rtv_stride};
        gpu.device->CreateRenderTargetView(outputs[i].Get(),nullptr,target);
        bind_operation_descriptors(state,context,draw,gpu.list.Get(),false);
        gpu.list->OMSetRenderTargets(1,&target,FALSE,nullptr);gpu.list->DrawInstanced(3,1,0,0);
    }
    std::swap(readable.Transition.StateBefore,readable.Transition.StateAfter);gpu.list->ResourceBarrier(1,&readable);gpu.Submit();
    for(const auto& output:outputs)gpu.Verify(output.Get(),D3D12_RESOURCE_STATE_RENDER_TARGET,0xff000016);
    std::cout<<"{\"sharedNativeShaderInputs\":true,\"unusedPrivateSlotIgnored\":true,\"newShaderHeaps\":0,\"nativeAndPrivatePixels\":22}"<<std::endl;
}
