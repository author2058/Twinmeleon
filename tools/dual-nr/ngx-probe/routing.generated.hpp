// Generated own forwarding/state adapters; public Windows SDK 10.0.26100.0 COM ABI.
void STDMETHODCALLTYPE Route_ClearState(ID3D12GraphicsCommandList* self, ID3D12PipelineState *pPipelineState) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12PipelineState *pPipelineState);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[11] : (*reinterpret_cast<void***>(target))[11]);
    if(observation_scope.owner){state->presentation_targets.clear();++state->presentation_bind_version;}
    auto held_pPipelineState = Keep(pPipelineState);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->reset(to);tap->pipeline(to,held_pPipelineState.Get());} if(twinmeleon::downstream_replay::command_replay_depth){ngx_command_tape::applied_topology=0;++ngx_command_tape::clear_bindings;} CallNativeSlot<Fn>(11,to, held_pPipelineState.Get()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,11,0,0);
    ngx_command_tape::Capture(11,target,*state->tape,[&]{RecordTypedTape(*state,11,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->reset(target);tap->pipeline(target,pPipelineState); }
    CallOriginal(*state,call,target, pPipelineState);
}
void STDMETHODCALLTYPE Route_DrawInstanced(ID3D12GraphicsCommandList* self, UINT VertexCountPerInstance, UINT InstanceCount, UINT StartVertexLocation, UINT StartInstanceLocation) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT VertexCountPerInstance, UINT InstanceCount, UINT StartVertexLocation, UINT StartInstanceLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[12] : (*reinterpret_cast<void***>(target))[12]);
    if(observation_scope.owner){if(VertexCountPerInstance && InstanceCount)PresentationDraw(*state);}
    ngx_command_tape::Capture(12,target,*state->tape,[&]{if(state->tape->draw_origin.empty() && ngx_command_tape::capture_origin)state->tape->draw_origin=ngx_command_tape::capture_origin();RecordTypedTape(*state,12,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;ngx_command_tape::BeforeGraphics();tap->before_draw(to);tap->after_draw(to,false,VertexCountPerInstance,InstanceCount,StartVertexLocation,0,StartInstanceLocation);},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(12,to,VertexCountPerInstance,InstanceCount,StartVertexLocation,StartInstanceLocation);});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->before_draw(target); }
    CallOriginal(*state,call,target, VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation);
    if(tap) { tap->after_draw(target,false,VertexCountPerInstance,InstanceCount,StartVertexLocation,0,StartInstanceLocation); }
}
void STDMETHODCALLTYPE Route_DrawIndexedInstanced(ID3D12GraphicsCommandList* self, UINT IndexCountPerInstance, UINT InstanceCount, UINT StartIndexLocation, INT BaseVertexLocation, UINT StartInstanceLocation) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT IndexCountPerInstance, UINT InstanceCount, UINT StartIndexLocation, INT BaseVertexLocation, UINT StartInstanceLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[13] : (*reinterpret_cast<void***>(target))[13]);
    if(observation_scope.owner){if(IndexCountPerInstance && InstanceCount)PresentationDraw(*state);}
    ngx_command_tape::Capture(13,target,*state->tape,[&]{if(state->tape->draw_origin.empty() && ngx_command_tape::capture_origin)state->tape->draw_origin=ngx_command_tape::capture_origin();RecordTypedTape(*state,13,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;ngx_command_tape::BeforeGraphics();tap->before_draw(to);tap->after_draw(to,true,IndexCountPerInstance,InstanceCount,StartIndexLocation,BaseVertexLocation,StartInstanceLocation);},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(13,to,IndexCountPerInstance,InstanceCount,StartIndexLocation,BaseVertexLocation,StartInstanceLocation);});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->before_draw(target); }
    CallOriginal(*state,call,target, IndexCountPerInstance, InstanceCount, StartIndexLocation, BaseVertexLocation, StartInstanceLocation);
    if(tap) { tap->after_draw(target,true,IndexCountPerInstance,InstanceCount,StartIndexLocation,BaseVertexLocation,StartInstanceLocation); }
}
void STDMETHODCALLTYPE Route_Dispatch(ID3D12GraphicsCommandList* self, UINT ThreadGroupCountX, UINT ThreadGroupCountY, UINT ThreadGroupCountZ) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT ThreadGroupCountX, UINT ThreadGroupCountY, UINT ThreadGroupCountZ);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[14] : (*reinterpret_cast<void***>(target))[14]);
    ngx_command_tape::Capture(14,target,*state->tape,[&]{if(state->tape->draw_origin.empty() && ngx_command_tape::capture_origin)state->tape->draw_origin=ngx_command_tape::capture_origin();RecordTypedTape(*state,14,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->dispatch(to);tap->after_dispatch(to,ThreadGroupCountX,ThreadGroupCountY,ThreadGroupCountZ);},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(14,to,ThreadGroupCountX,ThreadGroupCountY,ThreadGroupCountZ);});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->dispatch(target); }
    CallOriginal(*state,call,target, ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);
    if(tap) { tap->after_dispatch(target,ThreadGroupCountX,ThreadGroupCountY,ThreadGroupCountZ); }
}
void STDMETHODCALLTYPE Route_CopyBufferRegion(ID3D12GraphicsCommandList* self, ID3D12Resource *pDstBuffer, UINT64 DstOffset, ID3D12Resource *pSrcBuffer, UINT64 SrcOffset, UINT64 NumBytes) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pDstBuffer, UINT64 DstOffset, ID3D12Resource *pSrcBuffer, UINT64 SrcOffset, UINT64 NumBytes);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[15] : (*reinterpret_cast<void***>(target))[15]);
    ngx_command_tape::Capture(15,target,*state->tape,[&]{auto held_destination=Keep(pDstBuffer),held_source=Keep(pSrcBuffer);RecordTypedTape(*state,15,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->before_copy(to,held_destination.Get(),held_source.Get());tap->copy_buffer(to,held_destination.Get(),DstOffset,held_source.Get(),SrcOffset,NumBytes);},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(15,to,held_destination.Get(),DstOffset,held_source.Get(),SrcOffset,NumBytes);});});
    CallOriginal(*state,call,target, pDstBuffer, DstOffset, pSrcBuffer, SrcOffset, NumBytes);
    if(ngx_observation_copy::enabled) if(auto entry=ngx_observation_copy::Copied(pDstBuffer,DstOffset,pSrcBuffer,SrcOffset,NumBytes,[&](auto destination,auto to,auto source,auto from,auto bytes){CallOriginal(*state,call,target,destination,to,source,from,bytes);})) state->observation_writes.push_back(std::move(entry));
    if(ngx_observation_copy::enabled) if(auto entry=ngx_observation_copy::Copied(pSrcBuffer,SrcOffset,pSrcBuffer,SrcOffset,NumBytes,[&](auto destination,auto to,auto source,auto from,auto bytes){CallOriginal(*state,call,target,destination,to,source,from,bytes);})) state->observation_writes.push_back(std::move(entry));
}
void STDMETHODCALLTYPE Route_CopyTextureRegion(ID3D12GraphicsCommandList* self, const D3D12_TEXTURE_COPY_LOCATION *pDst, UINT DstX, UINT DstY, UINT DstZ, const D3D12_TEXTURE_COPY_LOCATION *pSrc, const D3D12_BOX *pSrcBox) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const D3D12_TEXTURE_COPY_LOCATION *pDst, UINT DstX, UINT DstY, UINT DstZ, const D3D12_TEXTURE_COPY_LOCATION *pSrc, const D3D12_BOX *pSrcBox);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[16] : (*reinterpret_cast<void***>(target))[16]);
    if(observation_scope.owner){PresentationWrite(*state,pDst->pResource);}
    ngx_command_tape::Capture(16,target,*state->tape,[&]{auto tape_destination=*pDst,tape_source=*pSrc;auto tape_box=Optional(pSrcBox);auto held_destination=Keep(pDst->pResource),held_source=Keep(pSrc->pResource);RecordTypedTape(*state,16,[=](ID3D12GraphicsCommandList* to){(void)held_destination;(void)held_source;const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->before_copy(to,tape_destination.pResource,tape_source.pResource);tap->copy_texture(to,&tape_destination,DstX,DstY,DstZ,&tape_source,tape_box?&*tape_box:nullptr);},[=](ID3D12GraphicsCommandList* to){(void)held_destination;(void)held_source;CallNativeSlot<Fn>(16,to,&tape_destination,DstX,DstY,DstZ,&tape_source,tape_box?&*tape_box:nullptr);});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->before_copy(target,pDst->pResource,pSrc->pResource); }
    CallOriginal(*state,call,target, pDst, DstX, DstY, DstZ, pSrc, pSrcBox);
    if(tap) { tap->copy_texture(target,pDst,DstX,DstY,DstZ,pSrc,pSrcBox); }
}
void STDMETHODCALLTYPE Route_CopyResource(ID3D12GraphicsCommandList* self, ID3D12Resource *pDstResource, ID3D12Resource *pSrcResource) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pDstResource, ID3D12Resource *pSrcResource);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[17] : (*reinterpret_cast<void***>(target))[17]);
    if(observation_scope.owner){PresentationWrite(*state,pDstResource);}
    ngx_command_tape::Capture(17,target,*state->tape,[&]{auto held_destination=Keep(pDstResource),held_source=Keep(pSrcResource);RecordTypedTape(*state,17,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->before_copy(to,held_destination.Get(),held_source.Get());tap->copy_resource(to,held_destination.Get(),held_source.Get());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(17,to,held_destination.Get(),held_source.Get());});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->before_copy(target,pDstResource,pSrcResource); }
    CallOriginal(*state,call,target, pDstResource, pSrcResource);
    if(tap) { tap->copy_resource(target,pDstResource,pSrcResource); }
}
void STDMETHODCALLTYPE Route_CopyTiles(ID3D12GraphicsCommandList* self, ID3D12Resource *pTiledResource, const D3D12_TILED_RESOURCE_COORDINATE *pTileRegionStartCoordinate, const D3D12_TILE_REGION_SIZE *pTileRegionSize, ID3D12Resource *pBuffer, UINT64 BufferStartOffsetInBytes, D3D12_TILE_COPY_FLAGS Flags) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pTiledResource, const D3D12_TILED_RESOURCE_COORDINATE *pTileRegionStartCoordinate, const D3D12_TILE_REGION_SIZE *pTileRegionSize, ID3D12Resource *pBuffer, UINT64 BufferStartOffsetInBytes, D3D12_TILE_COPY_FLAGS Flags);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[18] : (*reinterpret_cast<void***>(target))[18]);
    ngx_command_tape::Capture(18,target,*state->tape,[&]{auto held_pTiledResource=Keep(pTiledResource);auto held_pBuffer=Keep(pBuffer);auto saved_pTileRegionStartCoordinate=Optional(pTileRegionStartCoordinate);auto saved_pTileRegionSize=Optional(pTileRegionSize);RecordTypedTape(*state,18,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("CopyTiles");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(18,to,held_pTiledResource.Get(),saved_pTileRegionStartCoordinate?&*saved_pTileRegionStartCoordinate:nullptr,saved_pTileRegionSize?&*saved_pTileRegionSize:nullptr,held_pBuffer.Get(),BufferStartOffsetInBytes,Flags);});});
    CallOriginal(*state,call,target, pTiledResource, pTileRegionStartCoordinate, pTileRegionSize, pBuffer, BufferStartOffsetInBytes, Flags);
}
void STDMETHODCALLTYPE Route_ResolveSubresource(ID3D12GraphicsCommandList* self, ID3D12Resource *pDstResource, UINT DstSubresource, ID3D12Resource *pSrcResource, UINT SrcSubresource, DXGI_FORMAT Format) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pDstResource, UINT DstSubresource, ID3D12Resource *pSrcResource, UINT SrcSubresource, DXGI_FORMAT Format);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[19] : (*reinterpret_cast<void***>(target))[19]);
    if(observation_scope.owner){PresentationWrite(*state,pDstResource);}
    ngx_command_tape::Capture(19,target,*state->tape,[&]{auto held_pDstResource=Keep(pDstResource);auto held_pSrcResource=Keep(pSrcResource);RecordTypedTape(*state,19,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("ResolveSubresource");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(19,to,held_pDstResource.Get(),DstSubresource,held_pSrcResource.Get(),SrcSubresource,Format);});});
    CallOriginal(*state,call,target, pDstResource, DstSubresource, pSrcResource, SrcSubresource, Format);
}
void STDMETHODCALLTYPE Route_IASetPrimitiveTopology(ID3D12GraphicsCommandList* self, D3D12_PRIMITIVE_TOPOLOGY PrimitiveTopology) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_PRIMITIVE_TOPOLOGY PrimitiveTopology);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[20] : (*reinterpret_cast<void***>(target))[20]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { if(twinmeleon::downstream_replay::command_replay_depth){ngx_command_tape::applied_topology=PrimitiveTopology;++ngx_command_tape::topology_bindings;} CallNativeSlot<Fn>(20,to, PrimitiveTopology); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,20,0,0);
    ngx_command_tape::Capture(20,target,*state->tape,[&]{RecordTypedTape(*state,20,state->bindings.back());});
    CallOriginal(*state,call,target, PrimitiveTopology);
}
void STDMETHODCALLTYPE Route_RSSetViewports(ID3D12GraphicsCommandList* self, UINT NumViewports, const D3D12_VIEWPORT *pViewports) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT NumViewports, const D3D12_VIEWPORT *pViewports);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[21] : (*reinterpret_cast<void***>(target))[21]);
    auto saved = Copy(NumViewports, pViewports);
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(21,to, NumViewports, saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,21,0,0);
    ngx_command_tape::Capture(21,target,*state->tape,[&]{RecordTypedTape(*state,21,state->bindings.back());});
    CallOriginal(*state,call,target, NumViewports, pViewports);
}
void STDMETHODCALLTYPE Route_RSSetScissorRects(ID3D12GraphicsCommandList* self, UINT NumRects, const D3D12_RECT *pRects) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT NumRects, const D3D12_RECT *pRects);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[22] : (*reinterpret_cast<void***>(target))[22]);
    auto saved = Copy(NumRects, pRects);
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(22,to, NumRects, saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,22,0,0);
    ngx_command_tape::Capture(22,target,*state->tape,[&]{RecordTypedTape(*state,22,state->bindings.back());});
    CallOriginal(*state,call,target, NumRects, pRects);
}
void STDMETHODCALLTYPE Route_OMSetBlendFactor(ID3D12GraphicsCommandList* self, const FLOAT BlendFactor[ 4 ]) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const FLOAT BlendFactor[ 4 ]);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[23] : (*reinterpret_cast<void***>(target))[23]);
    auto saved = Copy(4, BlendFactor);
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(23,to, saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,23,0,0);
    ngx_command_tape::Capture(23,target,*state->tape,[&]{RecordTypedTape(*state,23,state->bindings.back());});
    CallOriginal(*state,call,target, BlendFactor);
}
void STDMETHODCALLTYPE Route_OMSetStencilRef(ID3D12GraphicsCommandList* self, UINT StencilRef) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT StencilRef);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[24] : (*reinterpret_cast<void***>(target))[24]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(24,to, StencilRef); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,24,0,0);
    ngx_command_tape::Capture(24,target,*state->tape,[&]{RecordTypedTape(*state,24,state->bindings.back());});
    CallOriginal(*state,call,target, StencilRef);
}
void STDMETHODCALLTYPE Route_SetPipelineState(ID3D12GraphicsCommandList* self, ID3D12PipelineState *pPipelineState) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12PipelineState *pPipelineState);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[25] : (*reinterpret_cast<void***>(target))[25]);
    auto held_pPipelineState = Keep(pPipelineState);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->pipeline(to,held_pPipelineState.Get());} CallNativeSlot<Fn>(25,to, held_pPipelineState.Get()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,25,0,0);
    ngx_command_tape::Capture(25,target,*state->tape,[&]{RecordTypedTape(*state,25,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->pipeline(target,pPipelineState); }
    CallOriginal(*state,call,target, pPipelineState);
}
void STDMETHODCALLTYPE Route_ResourceBarrier(ID3D12GraphicsCommandList* self, UINT NumBarriers, const D3D12_RESOURCE_BARRIER *pBarriers) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT NumBarriers, const D3D12_RESOURCE_BARRIER *pBarriers);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[26] : (*reinterpret_cast<void***>(target))[26]);
    TrackBarriers(*state, NumBarriers, pBarriers);
    ngx_command_tape::Capture(26,target,*state->tape,[&]{auto tape_snapshot=ngx_command_tape::FreezeBarriers(NumBarriers,pBarriers);RecordTypedTape(*state,26,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->barriers(to,NumBarriers,tape_snapshot->barriers.data());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(26,to,NumBarriers,tape_snapshot->barriers.data());});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->barriers(target,NumBarriers,pBarriers); }
    CallOriginal(*state,call,target, NumBarriers, pBarriers);
}
void STDMETHODCALLTYPE Route_ExecuteBundle(ID3D12GraphicsCommandList* self, ID3D12GraphicsCommandList *pCommandList) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12GraphicsCommandList *pCommandList);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[27] : (*reinterpret_cast<void***>(target))[27]);
    if(observation_scope.owner){PresentationDraw(*state);}
    ngx_command_tape::Capture(27,target,*state->tape,[&]{auto held_pCommandList=Keep(pCommandList);RecordTypedTape(*state,27,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("ExecuteBundle");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(27,to,held_pCommandList.Get());});});
    state->untracked_binding = "ExecuteBundle";
    CallOriginal(*state,call,target, pCommandList);
}
void STDMETHODCALLTYPE Route_SetDescriptorHeaps(ID3D12GraphicsCommandList* self, UINT NumDescriptorHeaps, ID3D12DescriptorHeap *const *ppDescriptorHeaps) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT NumDescriptorHeaps, ID3D12DescriptorHeap *const *ppDescriptorHeaps);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[28] : (*reinterpret_cast<void***>(target))[28]);
    auto held = NativeDescriptorHeaps(NumDescriptorHeaps, ppDescriptorHeaps); std::vector<ID3D12DescriptorHeap*> saved; for(const auto& heap:held)saved.push_back(heap.Get());
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { (void)held; const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->heaps(to,NumDescriptorHeaps,saved.data());} CallNativeSlot<Fn>(28,to, NumDescriptorHeaps, saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,28,0,0);
    ngx_command_tape::Capture(28,target,*state->tape,[&]{RecordTypedTape(*state,28,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->heaps(target,NumDescriptorHeaps,saved.data()); }
    CallOriginal(*state,call,target, NumDescriptorHeaps, saved.data());
}
void STDMETHODCALLTYPE Route_SetComputeRootSignature(ID3D12GraphicsCommandList* self, ID3D12RootSignature *pRootSignature) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12RootSignature *pRootSignature);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[29] : (*reinterpret_cast<void***>(target))[29]);
    auto held_pRootSignature = Keep(pRootSignature);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->compute_root(to,held_pRootSignature.Get());} CallNativeSlot<Fn>(29,to, held_pRootSignature.Get()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,29,0,0);
    ngx_command_tape::Capture(29,target,*state->tape,[&]{RecordTypedTape(*state,29,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->compute_root(target,pRootSignature); }
    CallOriginal(*state,call,target, pRootSignature);
}
void STDMETHODCALLTYPE Route_SetGraphicsRootSignature(ID3D12GraphicsCommandList* self, ID3D12RootSignature *pRootSignature) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12RootSignature *pRootSignature);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[30] : (*reinterpret_cast<void***>(target))[30]);
    auto held_pRootSignature = Keep(pRootSignature);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->root(to,held_pRootSignature.Get());} CallNativeSlot<Fn>(30,to, held_pRootSignature.Get()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,30,0,0);
    ngx_command_tape::Capture(30,target,*state->tape,[&]{RecordTypedTape(*state,30,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->root(target,pRootSignature); }
    CallOriginal(*state,call,target, pRootSignature);
}
void STDMETHODCALLTYPE Route_SetComputeRootDescriptorTable(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_DESCRIPTOR_HANDLE BaseDescriptor) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_DESCRIPTOR_HANDLE BaseDescriptor);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[31] : (*reinterpret_cast<void***>(target))[31]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->compute_table(to,RootParameterIndex,BaseDescriptor);} CallNativeSlot<Fn>(31,to, RootParameterIndex, BaseDescriptor); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,31,RootParameterIndex,0);
    ngx_command_tape::Capture(31,target,*state->tape,[&]{RecordTypedTape(*state,31,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->compute_table(target,RootParameterIndex,BaseDescriptor); }
    CallOriginal(*state,call,target, RootParameterIndex, BaseDescriptor);
}
void STDMETHODCALLTYPE Route_SetGraphicsRootDescriptorTable(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_DESCRIPTOR_HANDLE BaseDescriptor) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_DESCRIPTOR_HANDLE BaseDescriptor);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[32] : (*reinterpret_cast<void***>(target))[32]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->table(to,RootParameterIndex,BaseDescriptor);} CallNativeSlot<Fn>(32,to, RootParameterIndex, BaseDescriptor); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,32,RootParameterIndex,0);
    ngx_command_tape::Capture(32,target,*state->tape,[&]{RecordTypedTape(*state,32,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->table(target,RootParameterIndex,BaseDescriptor); }
    CallOriginal(*state,call,target, RootParameterIndex, BaseDescriptor);
}
void STDMETHODCALLTYPE Route_SetComputeRoot32BitConstant(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, UINT SrcData, UINT DestOffsetIn32BitValues) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, UINT SrcData, UINT DestOffsetIn32BitValues);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[33] : (*reinterpret_cast<void***>(target))[33]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(33,to, RootParameterIndex, SrcData, DestOffsetIn32BitValues); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,33,RootParameterIndex,0);
    ngx_command_tape::Capture(33,target,*state->tape,[&]{RecordTypedTape(*state,33,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, SrcData, DestOffsetIn32BitValues);
}
void STDMETHODCALLTYPE Route_SetGraphicsRoot32BitConstant(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, UINT SrcData, UINT DestOffsetIn32BitValues) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, UINT SrcData, UINT DestOffsetIn32BitValues);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[34] : (*reinterpret_cast<void***>(target))[34]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(34,to, RootParameterIndex, SrcData, DestOffsetIn32BitValues); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,34,RootParameterIndex,0);
    ngx_command_tape::Capture(34,target,*state->tape,[&]{RecordTypedTape(*state,34,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, SrcData, DestOffsetIn32BitValues);
}
void STDMETHODCALLTYPE Route_SetComputeRoot32BitConstants(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, UINT Num32BitValuesToSet, const void *pSrcData, UINT DestOffsetIn32BitValues) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, UINT Num32BitValuesToSet, const void *pSrcData, UINT DestOffsetIn32BitValues);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[35] : (*reinterpret_cast<void***>(target))[35]);
    auto saved = Copy(Num32BitValuesToSet, static_cast<const UINT*>(pSrcData));
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(35,to, RootParameterIndex, Num32BitValuesToSet, saved.data(), DestOffsetIn32BitValues); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,35,RootParameterIndex,0);
    ngx_command_tape::Capture(35,target,*state->tape,[&]{RecordTypedTape(*state,35,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, Num32BitValuesToSet, pSrcData, DestOffsetIn32BitValues);
}
void STDMETHODCALLTYPE Route_SetGraphicsRoot32BitConstants(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, UINT Num32BitValuesToSet, const void *pSrcData, UINT DestOffsetIn32BitValues) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, UINT Num32BitValuesToSet, const void *pSrcData, UINT DestOffsetIn32BitValues);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[36] : (*reinterpret_cast<void***>(target))[36]);
    auto saved = Copy(Num32BitValuesToSet, static_cast<const UINT*>(pSrcData));
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(36,to, RootParameterIndex, Num32BitValuesToSet, saved.data(), DestOffsetIn32BitValues); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,36,RootParameterIndex,0);
    ngx_command_tape::Capture(36,target,*state->tape,[&]{RecordTypedTape(*state,36,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, Num32BitValuesToSet, pSrcData, DestOffsetIn32BitValues);
}
void STDMETHODCALLTYPE Route_SetComputeRootConstantBufferView(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[37] : (*reinterpret_cast<void***>(target))[37]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(37,to, RootParameterIndex, BufferLocation); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,37,RootParameterIndex,0);
    ngx_command_tape::Capture(37,target,*state->tape,[&]{RecordTypedTape(*state,37,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, BufferLocation);
}
void STDMETHODCALLTYPE Route_SetGraphicsRootConstantBufferView(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[38] : (*reinterpret_cast<void***>(target))[38]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(38,to, RootParameterIndex, BufferLocation); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,38,RootParameterIndex,0);
    ngx_command_tape::Capture(38,target,*state->tape,[&]{RecordTypedTape(*state,38,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, BufferLocation);
}
void STDMETHODCALLTYPE Route_SetComputeRootShaderResourceView(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[39] : (*reinterpret_cast<void***>(target))[39]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(39,to, RootParameterIndex, BufferLocation); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,39,RootParameterIndex,0);
    if(ngx_command_tape::Capturing())ngx_raytracing_observation::Use("SetComputeRootShaderResourceView",BufferLocation,RootParameterIndex,target);
    ngx_command_tape::Capture(39,target,*state->tape,[&]{RecordTypedTape(*state,39,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, BufferLocation);
}
void STDMETHODCALLTYPE Route_SetGraphicsRootShaderResourceView(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[40] : (*reinterpret_cast<void***>(target))[40]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(40,to, RootParameterIndex, BufferLocation); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,40,RootParameterIndex,0);
    if(ngx_command_tape::Capturing())ngx_raytracing_observation::Use("SetGraphicsRootShaderResourceView",BufferLocation,RootParameterIndex,target);
    ngx_command_tape::Capture(40,target,*state->tape,[&]{RecordTypedTape(*state,40,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, BufferLocation);
}
void STDMETHODCALLTYPE Route_SetComputeRootUnorderedAccessView(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[41] : (*reinterpret_cast<void***>(target))[41]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(41,to, RootParameterIndex, BufferLocation); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,41,RootParameterIndex,0);
    if(ngx_command_tape::Capturing())ngx_raytracing_observation::Use("SetComputeRootUnorderedAccessView",BufferLocation,RootParameterIndex,target);
    ngx_command_tape::Capture(41,target,*state->tape,[&]{RecordTypedTape(*state,41,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, BufferLocation);
}
void STDMETHODCALLTYPE Route_SetGraphicsRootUnorderedAccessView(ID3D12GraphicsCommandList* self, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT RootParameterIndex, D3D12_GPU_VIRTUAL_ADDRESS BufferLocation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[42] : (*reinterpret_cast<void***>(target))[42]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(42,to, RootParameterIndex, BufferLocation); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,42,RootParameterIndex,0);
    if(ngx_command_tape::Capturing())ngx_raytracing_observation::Use("SetGraphicsRootUnorderedAccessView",BufferLocation,RootParameterIndex,target);
    ngx_command_tape::Capture(42,target,*state->tape,[&]{RecordTypedTape(*state,42,state->bindings.back());});
    CallOriginal(*state,call,target, RootParameterIndex, BufferLocation);
}
void STDMETHODCALLTYPE Route_IASetIndexBuffer(ID3D12GraphicsCommandList* self, const D3D12_INDEX_BUFFER_VIEW *pView) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const D3D12_INDEX_BUFFER_VIEW *pView);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[43] : (*reinterpret_cast<void***>(target))[43]);
    auto saved = Optional(pView);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(43,to, saved ? &*saved : nullptr); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,43,0,0);
    ngx_command_tape::Capture(43,target,*state->tape,[&]{RecordTypedTape(*state,43,state->bindings.back());});
    CallOriginal(*state,call,target, pView);
}
void STDMETHODCALLTYPE Route_IASetVertexBuffers(ID3D12GraphicsCommandList* self, UINT StartSlot, UINT NumViews, const D3D12_VERTEX_BUFFER_VIEW *pViews) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT StartSlot, UINT NumViews, const D3D12_VERTEX_BUFFER_VIEW *pViews);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[44] : (*reinterpret_cast<void***>(target))[44]);
    auto saved = state->binding_arrays.Copy(NumViews, pViews);
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(44,to, StartSlot, NumViews, saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,44,StartSlot,NumViews);
    ngx_command_tape::Capture(44,target,*state->tape,[&]{RecordTypedTape(*state,44,state->bindings.back());});
    CallOriginal(*state,call,target, StartSlot, NumViews, pViews);
}
void STDMETHODCALLTYPE Route_SOSetTargets(ID3D12GraphicsCommandList* self, UINT StartSlot, UINT NumViews, const D3D12_STREAM_OUTPUT_BUFFER_VIEW *pViews) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT StartSlot, UINT NumViews, const D3D12_STREAM_OUTPUT_BUFFER_VIEW *pViews);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[45] : (*reinterpret_cast<void***>(target))[45]);
    auto saved = Copy(NumViews, pViews);
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(45,to, StartSlot, NumViews, saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,45,StartSlot,0);
    ngx_command_tape::Capture(45,target,*state->tape,[&]{RecordTypedTape(*state,45,state->bindings.back());});
    CallOriginal(*state,call,target, StartSlot, NumViews, pViews);
}
void STDMETHODCALLTYPE Route_OMSetRenderTargets(ID3D12GraphicsCommandList* self, UINT NumRenderTargetDescriptors, const D3D12_CPU_DESCRIPTOR_HANDLE *pRenderTargetDescriptors, BOOL RTsSingleHandleToDescriptorRange, const D3D12_CPU_DESCRIPTOR_HANDLE *pDepthStencilDescriptor) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT NumRenderTargetDescriptors, const D3D12_CPU_DESCRIPTOR_HANDLE *pRenderTargetDescriptors, BOOL RTsSingleHandleToDescriptorRange, const D3D12_CPU_DESCRIPTOR_HANDLE *pDepthStencilDescriptor);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[46] : (*reinterpret_cast<void***>(target))[46]);
    if(observation_scope.owner){PresentationTargets(*state,NumRenderTargetDescriptors,pRenderTargetDescriptors,RTsSingleHandleToDescriptorRange);}
    auto saved = Copy(RTsSingleHandleToDescriptorRange && NumRenderTargetDescriptors ? 1u : NumRenderTargetDescriptors, pRenderTargetDescriptors); auto depth = Optional(pDepthStencilDescriptor); std::shared_ptr<ngx_command_tape::FrozenDescriptors> captured_rtv,captured_dsv; ngx_command_tape::Capture(46,target,[&]{auto rtv=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,NumRenderTargetDescriptors,pRenderTargetDescriptors,RTsSingleHandleToDescriptorRange!=FALSE);auto dsv=pDepthStencilDescriptor?ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1,pDepthStencilDescriptor):nullptr;captured_rtv=std::move(rtv);captured_dsv=std::move(dsv);});
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){tap->targets(to,NumRenderTargetDescriptors,captured_rtv ? captured_rtv->values.data() : saved.data(),captured_rtv ? FALSE : RTsSingleHandleToDescriptorRange,captured_dsv ? captured_dsv->values.data() : depth ? &*depth : nullptr);} CallNativeSlot<Fn>(46,to, NumRenderTargetDescriptors, captured_rtv ? captured_rtv->values.data() : saved.data(), captured_rtv ? FALSE : RTsSingleHandleToDescriptorRange, captured_dsv ? captured_dsv->values.data() : depth ? &*depth : nullptr); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,46,0,0);
    ngx_command_tape::Capture(46,target,*state->tape,[&]{RecordTypedTape(*state,46,state->bindings.back());});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->targets(target,NumRenderTargetDescriptors,pRenderTargetDescriptors,RTsSingleHandleToDescriptorRange,pDepthStencilDescriptor); }
    CallOriginal(*state,call,target, NumRenderTargetDescriptors, pRenderTargetDescriptors, RTsSingleHandleToDescriptorRange, pDepthStencilDescriptor);
}
void STDMETHODCALLTYPE Route_ClearDepthStencilView(ID3D12GraphicsCommandList* self, D3D12_CPU_DESCRIPTOR_HANDLE DepthStencilView, D3D12_CLEAR_FLAGS ClearFlags, FLOAT Depth, UINT8 Stencil, UINT NumRects, const D3D12_RECT *pRects) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_CPU_DESCRIPTOR_HANDLE DepthStencilView, D3D12_CLEAR_FLAGS ClearFlags, FLOAT Depth, UINT8 Stencil, UINT NumRects, const D3D12_RECT *pRects);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[47] : (*reinterpret_cast<void***>(target))[47]);
    ngx_command_tape::Capture(47,target,*state->tape,[&]{auto tape_views=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1,&DepthStencilView);auto tape_rects=Copy(NumRects,pRects);RecordTypedTape(*state,47,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->clear_depth(to,tape_views->values[0],ClearFlags,Depth,Stencil,NumRects,tape_rects.data());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(47,to,tape_views->values[0],ClearFlags,Depth,Stencil,NumRects,tape_rects.data());});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    CallOriginal(*state,call,target, DepthStencilView, ClearFlags, Depth, Stencil, NumRects, pRects);
    if(tap) { tap->clear_depth(target,DepthStencilView,ClearFlags,Depth,Stencil,NumRects,pRects); }
}
void STDMETHODCALLTYPE Route_ClearRenderTargetView(ID3D12GraphicsCommandList* self, D3D12_CPU_DESCRIPTOR_HANDLE RenderTargetView, const FLOAT ColorRGBA[ 4 ], UINT NumRects, const D3D12_RECT *pRects) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_CPU_DESCRIPTOR_HANDLE RenderTargetView, const FLOAT ColorRGBA[ 4 ], UINT NumRects, const D3D12_RECT *pRects);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[48] : (*reinterpret_cast<void***>(target))[48]);
    if(observation_scope.owner){PresentationClear(*state,RenderTargetView);}
    ngx_command_tape::Capture(48,target,*state->tape,[&]{auto tape_views=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,&RenderTargetView);auto tape_color=Copy(4,ColorRGBA);auto tape_rects=Copy(NumRects,pRects);RecordTypedTape(*state,48,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->clear_target(to,tape_views->values[0],tape_color.data(),NumRects,tape_rects.data());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(48,to,tape_views->values[0],tape_color.data(),NumRects,tape_rects.data());});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    CallOriginal(*state,call,target, RenderTargetView, ColorRGBA, NumRects, pRects);
    if(tap) { tap->clear_target(target,RenderTargetView,ColorRGBA,NumRects,pRects); }
}
void STDMETHODCALLTYPE Route_ClearUnorderedAccessViewUint(ID3D12GraphicsCommandList* self, D3D12_GPU_DESCRIPTOR_HANDLE ViewGPUHandleInCurrentHeap, D3D12_CPU_DESCRIPTOR_HANDLE ViewCPUHandle, ID3D12Resource *pResource, const UINT Values[ 4 ], UINT NumRects, const D3D12_RECT *pRects) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_GPU_DESCRIPTOR_HANDLE ViewGPUHandleInCurrentHeap, D3D12_CPU_DESCRIPTOR_HANDLE ViewCPUHandle, ID3D12Resource *pResource, const UINT Values[ 4 ], UINT NumRects, const D3D12_RECT *pRects);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[49] : (*reinterpret_cast<void***>(target))[49]);
    ngx_command_tape::Capture(49,target,*state->tape,[&]{auto held=Keep(pResource);auto frozen=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,&ViewCPUHandle);auto values=Copy(4,Values);auto rects=Copy(NumRects,pRects);RecordTypedTape(*state,49,[held](ID3D12GraphicsCommandList*){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap || !tap->dependent_resource){ngx_command_tape::Unsupported("ClearUnorderedAccessViewUint has no resource dependency observer");return;}const bool dependent=tap->dependent_resource(held.Get());static bool reported[2]{};if(!reported[dependent]){reported[dependent]=true;const auto shape=held->GetDesc();twinmeleon::logging::Write(twinmeleon::logging::Level::info,"Downstream unordered clear: private="+std::to_string(dependent)+", resource="+std::to_string(reinterpret_cast<uintptr_t>(held.Get()))+", width="+std::to_string(shape.Width)+", height="+std::to_string(shape.Height)+", format="+std::to_string(shape.Format));}if(dependent)ngx_command_tape::Unsupported("ClearUnorderedAccessViewUint writes a private resource");},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(49,to,ViewGPUHandleInCurrentHeap,frozen->values[0],held.Get(),values.data(),NumRects,rects.data());});});
    CallOriginal(*state,call,target, ViewGPUHandleInCurrentHeap, ViewCPUHandle, pResource, Values, NumRects, pRects);
}
void STDMETHODCALLTYPE Route_ClearUnorderedAccessViewFloat(ID3D12GraphicsCommandList* self, D3D12_GPU_DESCRIPTOR_HANDLE ViewGPUHandleInCurrentHeap, D3D12_CPU_DESCRIPTOR_HANDLE ViewCPUHandle, ID3D12Resource *pResource, const FLOAT Values[ 4 ], UINT NumRects, const D3D12_RECT *pRects) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_GPU_DESCRIPTOR_HANDLE ViewGPUHandleInCurrentHeap, D3D12_CPU_DESCRIPTOR_HANDLE ViewCPUHandle, ID3D12Resource *pResource, const FLOAT Values[ 4 ], UINT NumRects, const D3D12_RECT *pRects);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[50] : (*reinterpret_cast<void***>(target))[50]);
    ngx_command_tape::Capture(50,target,*state->tape,[&]{auto held=Keep(pResource);auto frozen=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,&ViewCPUHandle);auto values=Copy(4,Values);auto rects=Copy(NumRects,pRects);RecordTypedTape(*state,50,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap || !tap->clear_float){ngx_command_tape::Unsupported("ClearUnorderedAccessViewFloat has no replay observer");return;}tap->clear_float(to,frozen->values[0],held.Get(),values.data(),NumRects,rects.empty()?nullptr:rects.data());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(50,to,ViewGPUHandleInCurrentHeap,frozen->values[0],held.Get(),values.data(),NumRects,rects.empty()?nullptr:rects.data());});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    CallOriginal(*state,call,target, ViewGPUHandleInCurrentHeap, ViewCPUHandle, pResource, Values, NumRects, pRects);
    if(tap) { if(tap->clear_float)tap->clear_float(target,ViewCPUHandle,pResource,Values,NumRects,pRects); }
}
void STDMETHODCALLTYPE Route_DiscardResource(ID3D12GraphicsCommandList* self, ID3D12Resource *pResource, const D3D12_DISCARD_REGION *pRegion) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pResource, const D3D12_DISCARD_REGION *pRegion);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[51] : (*reinterpret_cast<void***>(target))[51]);
    ngx_command_tape::Capture(51,target,*state->tape,[&]{auto held_pResource=Keep(pResource);auto region=std::make_shared<ngx_native_only::Discard>(pRegion);RecordTypedTape(*state,51,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("DiscardResource");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(51,to,held_pResource.Get(),region->Get());});});
    CallOriginal(*state,call,target, pResource, pRegion);
}
void STDMETHODCALLTYPE Route_BeginQuery(ID3D12GraphicsCommandList* self, ID3D12QueryHeap *pQueryHeap, D3D12_QUERY_TYPE Type, UINT Index) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12QueryHeap *pQueryHeap, D3D12_QUERY_TYPE Type, UINT Index);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[52] : (*reinterpret_cast<void***>(target))[52]);
    state->queries.emplace(pQueryHeap, Index);
    ngx_command_tape::Capture(52,target,*state->tape,[&]{auto held_query=Keep(pQueryHeap);RecordTypedTape(*state,52,[=](ID3D12GraphicsCommandList*){if(ngx_command_tape::CpuQuerySink(held_query.Get(),Type))return;const auto detail=std::string("BeginQuery has no CPU-only query sink type=")+std::to_string(Type);ngx_command_tape::Unsupported(detail.c_str());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(52,to,held_query.Get(),Type,Index);});});
    CallOriginal(*state,call,target, pQueryHeap, Type, Index);
}
void STDMETHODCALLTYPE Route_EndQuery(ID3D12GraphicsCommandList* self, ID3D12QueryHeap *pQueryHeap, D3D12_QUERY_TYPE Type, UINT Index) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12QueryHeap *pQueryHeap, D3D12_QUERY_TYPE Type, UINT Index);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[53] : (*reinterpret_cast<void***>(target))[53]);
    state->queries.erase({pQueryHeap, Index});
    ngx_command_tape::Capture(53,target,*state->tape,[&]{auto held_query=Keep(pQueryHeap);RecordTypedTape(*state,53,[=](ID3D12GraphicsCommandList*){if(ngx_command_tape::CpuQuerySink(held_query.Get(),Type))return;const auto detail=std::string("EndQuery has no CPU-only query sink type=")+std::to_string(Type);ngx_command_tape::Unsupported(detail.c_str());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(53,to,held_query.Get(),Type,Index);});});
    CallOriginal(*state,call,target, pQueryHeap, Type, Index);
}
void STDMETHODCALLTYPE Route_ResolveQueryData(ID3D12GraphicsCommandList* self, ID3D12QueryHeap *pQueryHeap, D3D12_QUERY_TYPE Type, UINT StartIndex, UINT NumQueries, ID3D12Resource *pDestinationBuffer, UINT64 AlignedDestinationBufferOffset) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12QueryHeap *pQueryHeap, D3D12_QUERY_TYPE Type, UINT StartIndex, UINT NumQueries, ID3D12Resource *pDestinationBuffer, UINT64 AlignedDestinationBufferOffset);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[54] : (*reinterpret_cast<void***>(target))[54]);
    ngx_command_tape::Capture(54,target,*state->tape,[&]{ngx_command_tape::ObserveQueryResolve(pQueryHeap,Type,pDestinationBuffer);auto held_query=Keep(pQueryHeap);auto held_destination=Keep(pDestinationBuffer);RecordTypedTape(*state,54,[=](ID3D12GraphicsCommandList*){if(!twinmeleon::d3d12_replay_resource_parts::cpu_readback(held_destination.Get()))ngx_command_tape::Unsupported("GPU-consumed ResolveQueryData");},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(54,to,held_query.Get(),Type,StartIndex,NumQueries,held_destination.Get(),AlignedDestinationBufferOffset);});});
    CallOriginal(*state,call,target, pQueryHeap, Type, StartIndex, NumQueries, pDestinationBuffer, AlignedDestinationBufferOffset);
}
void STDMETHODCALLTYPE Route_SetPredication(ID3D12GraphicsCommandList* self, ID3D12Resource *pBuffer, UINT64 AlignedBufferOffset, D3D12_PREDICATION_OP Operation) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pBuffer, UINT64 AlignedBufferOffset, D3D12_PREDICATION_OP Operation);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[55] : (*reinterpret_cast<void***>(target))[55]);
    auto held_pBuffer = Keep(pBuffer);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(55,to, held_pBuffer.Get(), AlignedBufferOffset, Operation); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,55,0,0);
    ngx_command_tape::Capture(55,target,*state->tape,[&]{ngx_command_tape::Reference(pBuffer);RecordTypedTape(*state,55,state->bindings.back());});
    CallOriginal(*state,call,target, pBuffer, AlignedBufferOffset, Operation);
}
void STDMETHODCALLTYPE Route_SetMarker(ID3D12GraphicsCommandList* self, UINT Metadata, const void *pData, UINT Size) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT Metadata, const void *pData, UINT Size);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[56] : (*reinterpret_cast<void***>(target))[56]);
    CallOriginal(*state,call,target, Metadata, pData, Size);
}
void STDMETHODCALLTYPE Route_BeginEvent(ID3D12GraphicsCommandList* self, UINT Metadata, const void *pData, UINT Size) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT Metadata, const void *pData, UINT Size);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[57] : (*reinterpret_cast<void***>(target))[57]);
    CallOriginal(*state,call,target, Metadata, pData, Size);
}
void STDMETHODCALLTYPE Route_EndEvent(ID3D12GraphicsCommandList* self) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[58] : (*reinterpret_cast<void***>(target))[58]);
    CallOriginal(*state,call,target);
}
void STDMETHODCALLTYPE Route_ExecuteIndirect(ID3D12GraphicsCommandList* self, ID3D12CommandSignature *pCommandSignature, UINT MaxCommandCount, ID3D12Resource *pArgumentBuffer, UINT64 ArgumentBufferOffset, ID3D12Resource *pCountBuffer, UINT64 CountBufferOffset) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12CommandSignature *pCommandSignature, UINT MaxCommandCount, ID3D12Resource *pArgumentBuffer, UINT64 ArgumentBufferOffset, ID3D12Resource *pCountBuffer, UINT64 CountBufferOffset);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[59] : (*reinterpret_cast<void***>(target))[59]);
    if(observation_scope.owner){if(MaxCommandCount)PresentationDraw(*state);}
    ngx_command_tape::Capture(59,target,*state->tape,[&]{auto held_signature=Keep(pCommandSignature);auto held_arguments=Keep(pArgumentBuffer),held_count=Keep(pCountBuffer);RecordTypedTape(*state,59,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;tap->before_indirect(to,held_signature.Get(),held_arguments.Get(),held_count.Get());tap->after_indirect(to,held_signature.Get(),MaxCommandCount,held_arguments.Get(),ArgumentBufferOffset,held_count.Get(),CountBufferOffset);},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(59,to,held_signature.Get(),MaxCommandCount,held_arguments.Get(),ArgumentBufferOffset,held_count.Get(),CountBufferOffset);});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->before_indirect(target,pCommandSignature,pArgumentBuffer,pCountBuffer); }
    CallOriginal(*state,call,target, pCommandSignature, MaxCommandCount, pArgumentBuffer, ArgumentBufferOffset, pCountBuffer, CountBufferOffset);
    if(tap) { tap->after_indirect(target,pCommandSignature,MaxCommandCount,pArgumentBuffer,ArgumentBufferOffset,pCountBuffer,CountBufferOffset); }
}
void STDMETHODCALLTYPE Route_AtomicCopyBufferUINT(ID3D12GraphicsCommandList* self, ID3D12Resource *pDstBuffer, UINT64 DstOffset, ID3D12Resource *pSrcBuffer, UINT64 SrcOffset, UINT Dependencies, ID3D12Resource *const *ppDependentResources, const D3D12_SUBRESOURCE_RANGE_UINT64 *pDependentSubresourceRanges) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pDstBuffer, UINT64 DstOffset, ID3D12Resource *pSrcBuffer, UINT64 SrcOffset, UINT Dependencies, ID3D12Resource *const *ppDependentResources, const D3D12_SUBRESOURCE_RANGE_UINT64 *pDependentSubresourceRanges);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[60] : (*reinterpret_cast<void***>(target))[60]);
    ngx_command_tape::Capture(60,target,*state->tape,[&]{auto held_pDstBuffer=Keep(pDstBuffer);auto held_pSrcBuffer=Keep(pSrcBuffer);auto saved_ppDependentResources=Copy(Dependencies,ppDependentResources);auto saved_pDependentSubresourceRanges=Copy(Dependencies,pDependentSubresourceRanges);auto held_dependencies=Hold(saved_ppDependentResources);RecordTypedTape(*state,60,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("AtomicCopyBufferUINT");},[=](ID3D12GraphicsCommandList* to) mutable {(void)held_dependencies;CallNativeSlot<Fn>(60,to,held_pDstBuffer.Get(),DstOffset,held_pSrcBuffer.Get(),SrcOffset,Dependencies,saved_ppDependentResources.empty()?nullptr:saved_ppDependentResources.data(),saved_pDependentSubresourceRanges.empty()?nullptr:saved_pDependentSubresourceRanges.data());});});
    CallOriginal(*state,call,target, pDstBuffer, DstOffset, pSrcBuffer, SrcOffset, Dependencies, ppDependentResources, pDependentSubresourceRanges);
}
void STDMETHODCALLTYPE Route_AtomicCopyBufferUINT64(ID3D12GraphicsCommandList* self, ID3D12Resource *pDstBuffer, UINT64 DstOffset, ID3D12Resource *pSrcBuffer, UINT64 SrcOffset, UINT Dependencies, ID3D12Resource *const *ppDependentResources, const D3D12_SUBRESOURCE_RANGE_UINT64 *pDependentSubresourceRanges) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pDstBuffer, UINT64 DstOffset, ID3D12Resource *pSrcBuffer, UINT64 SrcOffset, UINT Dependencies, ID3D12Resource *const *ppDependentResources, const D3D12_SUBRESOURCE_RANGE_UINT64 *pDependentSubresourceRanges);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[61] : (*reinterpret_cast<void***>(target))[61]);
    ngx_command_tape::Capture(61,target,*state->tape,[&]{auto held_pDstBuffer=Keep(pDstBuffer);auto held_pSrcBuffer=Keep(pSrcBuffer);auto saved_ppDependentResources=Copy(Dependencies,ppDependentResources);auto saved_pDependentSubresourceRanges=Copy(Dependencies,pDependentSubresourceRanges);auto held_dependencies=Hold(saved_ppDependentResources);RecordTypedTape(*state,61,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("AtomicCopyBufferUINT64");},[=](ID3D12GraphicsCommandList* to) mutable {(void)held_dependencies;CallNativeSlot<Fn>(61,to,held_pDstBuffer.Get(),DstOffset,held_pSrcBuffer.Get(),SrcOffset,Dependencies,saved_ppDependentResources.empty()?nullptr:saved_ppDependentResources.data(),saved_pDependentSubresourceRanges.empty()?nullptr:saved_pDependentSubresourceRanges.data());});});
    CallOriginal(*state,call,target, pDstBuffer, DstOffset, pSrcBuffer, SrcOffset, Dependencies, ppDependentResources, pDependentSubresourceRanges);
}
void STDMETHODCALLTYPE Route_OMSetDepthBounds(ID3D12GraphicsCommandList* self, FLOAT Min, FLOAT Max) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, FLOAT Min, FLOAT Max);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[62] : (*reinterpret_cast<void***>(target))[62]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(62,to, Min, Max); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,62,0,0);
    ngx_command_tape::Capture(62,target,*state->tape,[&]{RecordTypedTape(*state,62,state->bindings.back());});
    CallOriginal(*state,call,target, Min, Max);
}
void STDMETHODCALLTYPE Route_SetSamplePositions(ID3D12GraphicsCommandList* self, UINT NumSamplesPerPixel, UINT NumPixels, D3D12_SAMPLE_POSITION *pSamplePositions) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT NumSamplesPerPixel, UINT NumPixels, D3D12_SAMPLE_POSITION *pSamplePositions);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[63] : (*reinterpret_cast<void***>(target))[63]);
    auto saved = Copy(NumSamplesPerPixel * NumPixels, pSamplePositions);
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(63,to, NumSamplesPerPixel, NumPixels, saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,63,0,0);
    ngx_command_tape::Capture(63,target,*state->tape,[&]{RecordTypedTape(*state,63,state->bindings.back());});
    CallOriginal(*state,call,target, NumSamplesPerPixel, NumPixels, pSamplePositions);
}
void STDMETHODCALLTYPE Route_ResolveSubresourceRegion(ID3D12GraphicsCommandList* self, ID3D12Resource *pDstResource, UINT DstSubresource, UINT DstX, UINT DstY, ID3D12Resource *pSrcResource, UINT SrcSubresource, D3D12_RECT *pSrcRect, DXGI_FORMAT Format, D3D12_RESOLVE_MODE ResolveMode) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *pDstResource, UINT DstSubresource, UINT DstX, UINT DstY, ID3D12Resource *pSrcResource, UINT SrcSubresource, D3D12_RECT *pSrcRect, DXGI_FORMAT Format, D3D12_RESOLVE_MODE ResolveMode);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[64] : (*reinterpret_cast<void***>(target))[64]);
    if(observation_scope.owner){PresentationWrite(*state,pDstResource);}
    ngx_command_tape::Capture(64,target,*state->tape,[&]{auto held_pDstResource=Keep(pDstResource);auto held_pSrcResource=Keep(pSrcResource);auto saved_pSrcRect=Optional(pSrcRect);RecordTypedTape(*state,64,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("ResolveSubresourceRegion");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(64,to,held_pDstResource.Get(),DstSubresource,DstX,DstY,held_pSrcResource.Get(),SrcSubresource,saved_pSrcRect?&*saved_pSrcRect:nullptr,Format,ResolveMode);});});
    CallOriginal(*state,call,target, pDstResource, DstSubresource, DstX, DstY, pSrcResource, SrcSubresource, pSrcRect, Format, ResolveMode);
}
void STDMETHODCALLTYPE Route_SetViewInstanceMask(ID3D12GraphicsCommandList* self, UINT Mask) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT Mask);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[65] : (*reinterpret_cast<void***>(target))[65]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(65,to, Mask); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,65,0,0);
    ngx_command_tape::Capture(65,target,*state->tape,[&]{RecordTypedTape(*state,65,state->bindings.back());});
    CallOriginal(*state,call,target, Mask);
}
void STDMETHODCALLTYPE Route_WriteBufferImmediate(ID3D12GraphicsCommandList* self, UINT Count, const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER *pParams, const D3D12_WRITEBUFFERIMMEDIATE_MODE *pModes) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT Count, const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER *pParams, const D3D12_WRITEBUFFERIMMEDIATE_MODE *pModes);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[66] : (*reinterpret_cast<void***>(target))[66]);
    ngx_command_tape::Capture(66,target,*state->tape,[&]{auto writes=Copy(Count,pParams);auto modes=Copy(Count,pModes);for(const auto& write:writes)state->tape->addresses.push_back(write.Dest);RecordTypedTape(*state,66,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap || !tap->write_immediate){ngx_command_tape::Unsupported("WriteBufferImmediate has no replay observer");return;}tap->write_immediate(to,Count,writes.data(),modes.empty()?nullptr:modes.data());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(66,to,Count,writes.data(),modes.empty()?nullptr:modes.data());});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    CallOriginal(*state,call,target, Count, pParams, pModes);
    if(tap) { if(tap->write_immediate)tap->write_immediate(target,Count,pParams,pModes); }
}
void STDMETHODCALLTYPE Route_SetProtectedResourceSession(ID3D12GraphicsCommandList* self, ID3D12ProtectedResourceSession *pProtectedResourceSession) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12ProtectedResourceSession *pProtectedResourceSession);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[67] : (*reinterpret_cast<void***>(target))[67]);
    auto held_pProtectedResourceSession = Keep(pProtectedResourceSession);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(67,to, held_pProtectedResourceSession.Get()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,67,0,0);
    ngx_command_tape::Capture(67,target,*state->tape,[&]{RecordTypedTape(*state,67,state->bindings.back());});
    CallOriginal(*state,call,target, pProtectedResourceSession);
}
void STDMETHODCALLTYPE Route_BeginRenderPass(ID3D12GraphicsCommandList* self, UINT NumRenderTargets, const D3D12_RENDER_PASS_RENDER_TARGET_DESC *pRenderTargets, const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC *pDepthStencil, D3D12_RENDER_PASS_FLAGS Flags) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT NumRenderTargets, const D3D12_RENDER_PASS_RENDER_TARGET_DESC *pRenderTargets, const D3D12_RENDER_PASS_DEPTH_STENCIL_DESC *pDepthStencil, D3D12_RENDER_PASS_FLAGS Flags);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[68] : (*reinterpret_cast<void***>(target))[68]);
    if(observation_scope.owner){PresentationPass(*state,NumRenderTargets,pRenderTargets);}
    state->render_pass = true;
    ngx_command_tape::Capture(68,target,*state->tape,[&]{auto pass=render_pass_tape::Capture(target,NumRenderTargets,pRenderTargets,pDepthStencil,Flags);RecordTypedTape(*state,68,[pass](ID3D12GraphicsCommandList* to){pass->Private(to);},[pass](ID3D12GraphicsCommandList* to){pass->Native(to);});});
    CallOriginal(*state,call,target, NumRenderTargets, pRenderTargets, pDepthStencil, Flags);
}
void STDMETHODCALLTYPE Route_EndRenderPass(ID3D12GraphicsCommandList* self) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[69] : (*reinterpret_cast<void***>(target))[69]);
    state->render_pass = false;
    ngx_command_tape::Capture(69,target,*state->tape,[&]{RecordTypedTape(*state,69,render_pass_tape::EndPrivate,render_pass_tape::EndNative);});
    CallOriginal(*state,call,target);
}
void STDMETHODCALLTYPE Route_InitializeMetaCommand(ID3D12GraphicsCommandList* self, ID3D12MetaCommand *pMetaCommand, const void *pInitializationParametersData, SIZE_T InitializationParametersDataSizeInBytes) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12MetaCommand *pMetaCommand, const void *pInitializationParametersData, SIZE_T InitializationParametersDataSizeInBytes);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[70] : (*reinterpret_cast<void***>(target))[70]);
    ngx_command_tape::Capture(70,target,*state->tape,[&]{auto held_pMetaCommand=Keep(pMetaCommand);auto saved_pInitializationParametersData=Copy(InitializationParametersDataSizeInBytes,static_cast<const BYTE*>(pInitializationParametersData));RecordTypedTape(*state,70,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("InitializeMetaCommand");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(70,to,held_pMetaCommand.Get(),saved_pInitializationParametersData.empty()?nullptr:saved_pInitializationParametersData.data(),InitializationParametersDataSizeInBytes);});});
    CallOriginal(*state,call,target, pMetaCommand, pInitializationParametersData, InitializationParametersDataSizeInBytes);
}
void STDMETHODCALLTYPE Route_ExecuteMetaCommand(ID3D12GraphicsCommandList* self, ID3D12MetaCommand *pMetaCommand, const void *pExecutionParametersData, SIZE_T ExecutionParametersDataSizeInBytes) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12MetaCommand *pMetaCommand, const void *pExecutionParametersData, SIZE_T ExecutionParametersDataSizeInBytes);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[71] : (*reinterpret_cast<void***>(target))[71]);
    ngx_command_tape::Capture(71,target,*state->tape,[&]{auto held_pMetaCommand=Keep(pMetaCommand);auto saved_pExecutionParametersData=Copy(ExecutionParametersDataSizeInBytes,static_cast<const BYTE*>(pExecutionParametersData));RecordTypedTape(*state,71,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("ExecuteMetaCommand");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(71,to,held_pMetaCommand.Get(),saved_pExecutionParametersData.empty()?nullptr:saved_pExecutionParametersData.data(),ExecutionParametersDataSizeInBytes);});});
    CallOriginal(*state,call,target, pMetaCommand, pExecutionParametersData, ExecutionParametersDataSizeInBytes);
}
void STDMETHODCALLTYPE Route_BuildRaytracingAccelerationStructure(ID3D12GraphicsCommandList* self, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC *pDesc, UINT NumPostbuildInfoDescs, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC *pPostbuildInfoDescs) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC *pDesc, UINT NumPostbuildInfoDescs, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC *pPostbuildInfoDescs);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[72] : (*reinterpret_cast<void***>(target))[72]);
    ngx_command_tape::Capture(72,target,*state->tape,[&]{auto observed=ngx_raytracing_observation::Capture(pDesc,NumPostbuildInfoDescs,pPostbuildInfoDescs);RecordTypedTape(*state,72,[observed](ID3D12GraphicsCommandList*){ngx_raytracing_observation::Executed(observed);if(ngx_raytracing_observation::RequiresPrivateBuild(observed))ngx_command_tape::Unsupported("BuildRaytracingAccelerationStructure consumes private GPU addresses");},[observed](ID3D12GraphicsCommandList* to){const auto description=observed->Description();CallNativeSlot<Fn>(72,to,&description,UINT(observed->postbuild.size()),observed->postbuild.data());});});
    CallOriginal(*state,call,target, pDesc, NumPostbuildInfoDescs, pPostbuildInfoDescs);
}
void STDMETHODCALLTYPE Route_EmitRaytracingAccelerationStructurePostbuildInfo(ID3D12GraphicsCommandList* self, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC *pDesc, UINT NumSourceAccelerationStructures, const D3D12_GPU_VIRTUAL_ADDRESS *pSourceAccelerationStructureData) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC *pDesc, UINT NumSourceAccelerationStructures, const D3D12_GPU_VIRTUAL_ADDRESS *pSourceAccelerationStructureData);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[73] : (*reinterpret_cast<void***>(target))[73]);
    ngx_command_tape::Capture(73,target,*state->tape,[&]{auto saved_pDesc=Optional(pDesc);auto saved_pSourceAccelerationStructureData=Copy(NumSourceAccelerationStructures,pSourceAccelerationStructureData);RecordTypedTape(*state,73,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("EmitRaytracingAccelerationStructurePostbuildInfo");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(73,to,saved_pDesc?&*saved_pDesc:nullptr,NumSourceAccelerationStructures,saved_pSourceAccelerationStructureData.empty()?nullptr:saved_pSourceAccelerationStructureData.data());});});
    CallOriginal(*state,call,target, pDesc, NumSourceAccelerationStructures, pSourceAccelerationStructureData);
}
void STDMETHODCALLTYPE Route_CopyRaytracingAccelerationStructure(ID3D12GraphicsCommandList* self, D3D12_GPU_VIRTUAL_ADDRESS DestAccelerationStructureData, D3D12_GPU_VIRTUAL_ADDRESS SourceAccelerationStructureData, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE Mode) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_GPU_VIRTUAL_ADDRESS DestAccelerationStructureData, D3D12_GPU_VIRTUAL_ADDRESS SourceAccelerationStructureData, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE Mode);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[74] : (*reinterpret_cast<void***>(target))[74]);
    ngx_command_tape::Capture(74,target,*state->tape,[&]{RecordTypedTape(*state,74,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("CopyRaytracingAccelerationStructure");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(74,to,DestAccelerationStructureData,SourceAccelerationStructureData,Mode);});});
    CallOriginal(*state,call,target, DestAccelerationStructureData, SourceAccelerationStructureData, Mode);
}
void STDMETHODCALLTYPE Route_SetPipelineState1(ID3D12GraphicsCommandList* self, ID3D12StateObject *pStateObject) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12StateObject *pStateObject);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[75] : (*reinterpret_cast<void***>(target))[75]);
    auto held_pStateObject = Keep(pStateObject);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(75,to, held_pStateObject.Get()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,75,0,0);
    ngx_command_tape::Capture(75,target,*state->tape,[&]{RecordTypedTape(*state,75,state->bindings.back());});
    CallOriginal(*state,call,target, pStateObject);
}
void STDMETHODCALLTYPE Route_DispatchRays(ID3D12GraphicsCommandList* self, const D3D12_DISPATCH_RAYS_DESC *pDesc) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const D3D12_DISPATCH_RAYS_DESC *pDesc);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[76] : (*reinterpret_cast<void***>(target))[76]);
    ngx_command_tape::Capture(76,target,*state->tape,[&]{const auto saved=*pDesc;RecordTypedTape(*state,76,[saved](ID3D12GraphicsCommandList* to){if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed))tap->ray_dispatch(to,&saved);},[saved](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(76,to,&saved);});});
    const auto* tap=ngx_command_tape::Capturing()?nullptr:!observation_scope.owner?nullptr:twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);
    if(tap) { tap->ray_dispatch(target,pDesc); }
    CallOriginal(*state,call,target, pDesc);
}
void STDMETHODCALLTYPE Route_RSSetShadingRate(ID3D12GraphicsCommandList* self, D3D12_SHADING_RATE baseShadingRate, const D3D12_SHADING_RATE_COMBINER *combiners) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_SHADING_RATE baseShadingRate, const D3D12_SHADING_RATE_COMBINER *combiners);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[77] : (*reinterpret_cast<void***>(target))[77]);
    auto saved = Copy(combiners ? 2u : 0u, combiners);
    state->bindings.emplace_back([=, saved=std::move(saved)](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(77,to, baseShadingRate, saved.empty() ? nullptr : saved.data()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,77,0,0);
    ngx_command_tape::Capture(77,target,*state->tape,[&]{RecordTypedTape(*state,77,state->bindings.back());});
    CallOriginal(*state,call,target, baseShadingRate, combiners);
}
void STDMETHODCALLTYPE Route_RSSetShadingRateImage(ID3D12GraphicsCommandList* self, ID3D12Resource *shadingRateImage) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, ID3D12Resource *shadingRateImage);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[78] : (*reinterpret_cast<void***>(target))[78]);
    auto held_shadingRateImage = Keep(shadingRateImage);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(78,to, held_shadingRateImage.Get()); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,78,0,0);
    ngx_command_tape::Capture(78,target,*state->tape,[&]{RecordTypedTape(*state,78,state->bindings.back());});
    CallOriginal(*state,call,target, shadingRateImage);
}
void STDMETHODCALLTYPE Route_DispatchMesh(ID3D12GraphicsCommandList* self, UINT ThreadGroupCountX, UINT ThreadGroupCountY, UINT ThreadGroupCountZ) {
    const twinmeleon::downstream_replay::public_observation_scope observation_scope;
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT ThreadGroupCountX, UINT ThreadGroupCountY, UINT ThreadGroupCountZ);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[79] : (*reinterpret_cast<void***>(target))[79]);
    if(observation_scope.owner){if(ThreadGroupCountX && ThreadGroupCountY && ThreadGroupCountZ)PresentationDraw(*state);}
    ngx_command_tape::Capture(79,target,*state->tape,[&]{RecordTypedTape(*state,79,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("DispatchMesh");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(79,to,ThreadGroupCountX,ThreadGroupCountY,ThreadGroupCountZ);});});
    CallOriginal(*state,call,target, ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);
}
void STDMETHODCALLTYPE Route_Barrier(ID3D12GraphicsCommandList* self, UINT32 NumBarrierGroups, const D3D12_BARRIER_GROUP *pBarrierGroups) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT32 NumBarrierGroups, const D3D12_BARRIER_GROUP *pBarrierGroups);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[80] : (*reinterpret_cast<void***>(target))[80]);
    ngx_command_tape::Capture(80,target,*state->tape,[&]{auto barriers=std::make_shared<ngx_native_only::Barriers>(NumBarrierGroups,pBarrierGroups);RecordTypedTape(*state,80,[=](ID3D12GraphicsCommandList* to){if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);tap && tap->observe_enhanced_barriers)tap->observe_enhanced_barriers(to,NumBarrierGroups,barriers->groups.data());ngx_command_tape::Unsupported("Barrier");},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(80,to,NumBarrierGroups,barriers->groups.data());});});
    CallOriginal(*state,call,target, NumBarrierGroups, pBarrierGroups);
}
void STDMETHODCALLTYPE Route_OMSetFrontAndBackStencilRef(ID3D12GraphicsCommandList* self, UINT FrontStencilRef, UINT BackStencilRef) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, UINT FrontStencilRef, UINT BackStencilRef);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[81] : (*reinterpret_cast<void***>(target))[81]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(81,to, FrontStencilRef, BackStencilRef); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,81,0,0);
    ngx_command_tape::Capture(81,target,*state->tape,[&]{RecordTypedTape(*state,81,state->bindings.back());});
    CallOriginal(*state,call,target, FrontStencilRef, BackStencilRef);
}
void STDMETHODCALLTYPE Route_RSSetDepthBias(ID3D12GraphicsCommandList* self, FLOAT DepthBias, FLOAT DepthBiasClamp, FLOAT SlopeScaledDepthBias) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, FLOAT DepthBias, FLOAT DepthBiasClamp, FLOAT SlopeScaledDepthBias);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[82] : (*reinterpret_cast<void***>(target))[82]);
    state->bindings.emplace_back([=](ID3D12GraphicsCommandList* to) mutable { CallNativeSlot<Fn>(82,to, DepthBias, DepthBiasClamp, SlopeScaledDepthBias); });
    ngx_source_consumption::BindingAdded(state->binding_consumption,82,0,0);
    ngx_command_tape::Capture(82,target,*state->tape,[&]{RecordTypedTape(*state,82,state->bindings.back());});
    CallOriginal(*state,call,target, DepthBias, DepthBiasClamp, SlopeScaledDepthBias);
}
void STDMETHODCALLTYPE Route_IASetIndexBufferStripCutValue(ID3D12GraphicsCommandList* self, D3D12_INDEX_BUFFER_STRIP_CUT_VALUE IBStripCutValue) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, D3D12_INDEX_BUFFER_STRIP_CUT_VALUE IBStripCutValue);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[83] : (*reinterpret_cast<void***>(target))[83]);
    ngx_command_tape::Capture(83,target,*state->tape,[&]{RecordTypedTape(*state,83,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("IASetIndexBufferStripCutValue");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(83,to,IBStripCutValue);});});
    CallOriginal(*state,call,target, IBStripCutValue);
}
void STDMETHODCALLTYPE Route_SetProgram(ID3D12GraphicsCommandList* self, const D3D12_SET_PROGRAM_DESC *pDesc) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const D3D12_SET_PROGRAM_DESC *pDesc);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[84] : (*reinterpret_cast<void***>(target))[84]);
    ngx_command_tape::Capture(84,target,*state->tape,[&]{auto saved_pDesc=Optional(pDesc);RecordTypedTape(*state,84,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("SetProgram");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(84,to,saved_pDesc?&*saved_pDesc:nullptr);});});
    state->untracked_binding = "SetProgram";
    CallOriginal(*state,call,target, pDesc);
}
void STDMETHODCALLTYPE Route_DispatchGraph(ID3D12GraphicsCommandList* self, const D3D12_DISPATCH_GRAPH_DESC *pDesc) {
    auto state = Find(self); using Fn = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*, const D3D12_DISPATCH_GRAPH_DESC *pDesc);
    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[85] : (*reinterpret_cast<void***>(target))[85]);
    ngx_command_tape::Capture(85,target,*state->tape,[&]{auto graph=std::make_shared<ngx_native_only::Graph>(*pDesc);RecordTypedTape(*state,85,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("DispatchGraph");},[=](ID3D12GraphicsCommandList* to) mutable {CallNativeSlot<Fn>(85,to,&graph->description);});});
    CallOriginal(*state,call,target, pDesc);
}
inline constexpr unsigned version_slots[] = {60, 66, 67, 68, 77, 79, 80, 81, 82, 84, 86};
void SetRoutes(State& state) {
    state.routed = state.original;
    state.routed[9] = reinterpret_cast<void*>(&RouteClose); state.routed[10] = reinterpret_cast<void*>(&RouteReset);
    if (state.routed.size() > 11) state.routed[11] = reinterpret_cast<void*>(&Route_ClearState);
    if (state.routed.size() > 12) state.routed[12] = reinterpret_cast<void*>(&Route_DrawInstanced);
    if (state.routed.size() > 13) state.routed[13] = reinterpret_cast<void*>(&Route_DrawIndexedInstanced);
    if (state.routed.size() > 14) state.routed[14] = reinterpret_cast<void*>(&Route_Dispatch);
    if (state.routed.size() > 15) state.routed[15] = reinterpret_cast<void*>(&Route_CopyBufferRegion);
    if (state.routed.size() > 16) state.routed[16] = reinterpret_cast<void*>(&Route_CopyTextureRegion);
    if (state.routed.size() > 17) state.routed[17] = reinterpret_cast<void*>(&Route_CopyResource);
    if (state.routed.size() > 18) state.routed[18] = reinterpret_cast<void*>(&Route_CopyTiles);
    if (state.routed.size() > 19) state.routed[19] = reinterpret_cast<void*>(&Route_ResolveSubresource);
    if (state.routed.size() > 20) state.routed[20] = reinterpret_cast<void*>(&Route_IASetPrimitiveTopology);
    if (state.routed.size() > 21) state.routed[21] = reinterpret_cast<void*>(&Route_RSSetViewports);
    if (state.routed.size() > 22) state.routed[22] = reinterpret_cast<void*>(&Route_RSSetScissorRects);
    if (state.routed.size() > 23) state.routed[23] = reinterpret_cast<void*>(&Route_OMSetBlendFactor);
    if (state.routed.size() > 24) state.routed[24] = reinterpret_cast<void*>(&Route_OMSetStencilRef);
    if (state.routed.size() > 25) state.routed[25] = reinterpret_cast<void*>(&Route_SetPipelineState);
    if (state.routed.size() > 26) state.routed[26] = reinterpret_cast<void*>(&Route_ResourceBarrier);
    if (state.routed.size() > 27) state.routed[27] = reinterpret_cast<void*>(&Route_ExecuteBundle);
    if (state.routed.size() > 28) state.routed[28] = reinterpret_cast<void*>(&Route_SetDescriptorHeaps);
    if (state.routed.size() > 29) state.routed[29] = reinterpret_cast<void*>(&Route_SetComputeRootSignature);
    if (state.routed.size() > 30) state.routed[30] = reinterpret_cast<void*>(&Route_SetGraphicsRootSignature);
    if (state.routed.size() > 31) state.routed[31] = reinterpret_cast<void*>(&Route_SetComputeRootDescriptorTable);
    if (state.routed.size() > 32) state.routed[32] = reinterpret_cast<void*>(&Route_SetGraphicsRootDescriptorTable);
    if (state.routed.size() > 33) state.routed[33] = reinterpret_cast<void*>(&Route_SetComputeRoot32BitConstant);
    if (state.routed.size() > 34) state.routed[34] = reinterpret_cast<void*>(&Route_SetGraphicsRoot32BitConstant);
    if (state.routed.size() > 35) state.routed[35] = reinterpret_cast<void*>(&Route_SetComputeRoot32BitConstants);
    if (state.routed.size() > 36) state.routed[36] = reinterpret_cast<void*>(&Route_SetGraphicsRoot32BitConstants);
    if (state.routed.size() > 37) state.routed[37] = reinterpret_cast<void*>(&Route_SetComputeRootConstantBufferView);
    if (state.routed.size() > 38) state.routed[38] = reinterpret_cast<void*>(&Route_SetGraphicsRootConstantBufferView);
    if (state.routed.size() > 39) state.routed[39] = reinterpret_cast<void*>(&Route_SetComputeRootShaderResourceView);
    if (state.routed.size() > 40) state.routed[40] = reinterpret_cast<void*>(&Route_SetGraphicsRootShaderResourceView);
    if (state.routed.size() > 41) state.routed[41] = reinterpret_cast<void*>(&Route_SetComputeRootUnorderedAccessView);
    if (state.routed.size() > 42) state.routed[42] = reinterpret_cast<void*>(&Route_SetGraphicsRootUnorderedAccessView);
    if (state.routed.size() > 43) state.routed[43] = reinterpret_cast<void*>(&Route_IASetIndexBuffer);
    if (state.routed.size() > 44) state.routed[44] = reinterpret_cast<void*>(&Route_IASetVertexBuffers);
    if (state.routed.size() > 45) state.routed[45] = reinterpret_cast<void*>(&Route_SOSetTargets);
    if (state.routed.size() > 46) state.routed[46] = reinterpret_cast<void*>(&Route_OMSetRenderTargets);
    if (state.routed.size() > 47) state.routed[47] = reinterpret_cast<void*>(&Route_ClearDepthStencilView);
    if (state.routed.size() > 48) state.routed[48] = reinterpret_cast<void*>(&Route_ClearRenderTargetView);
    if (state.routed.size() > 49) state.routed[49] = reinterpret_cast<void*>(&Route_ClearUnorderedAccessViewUint);
    if (state.routed.size() > 50) state.routed[50] = reinterpret_cast<void*>(&Route_ClearUnorderedAccessViewFloat);
    if (state.routed.size() > 51) state.routed[51] = reinterpret_cast<void*>(&Route_DiscardResource);
    if (state.routed.size() > 52) state.routed[52] = reinterpret_cast<void*>(&Route_BeginQuery);
    if (state.routed.size() > 53) state.routed[53] = reinterpret_cast<void*>(&Route_EndQuery);
    if (state.routed.size() > 54) state.routed[54] = reinterpret_cast<void*>(&Route_ResolveQueryData);
    if (state.routed.size() > 55) state.routed[55] = reinterpret_cast<void*>(&Route_SetPredication);
    if (state.routed.size() > 56) state.routed[56] = reinterpret_cast<void*>(&Route_SetMarker);
    if (state.routed.size() > 57) state.routed[57] = reinterpret_cast<void*>(&Route_BeginEvent);
    if (state.routed.size() > 58) state.routed[58] = reinterpret_cast<void*>(&Route_EndEvent);
    if (state.routed.size() > 59) state.routed[59] = reinterpret_cast<void*>(&Route_ExecuteIndirect);
    if (state.routed.size() > 60) state.routed[60] = reinterpret_cast<void*>(&Route_AtomicCopyBufferUINT);
    if (state.routed.size() > 61) state.routed[61] = reinterpret_cast<void*>(&Route_AtomicCopyBufferUINT64);
    if (state.routed.size() > 62) state.routed[62] = reinterpret_cast<void*>(&Route_OMSetDepthBounds);
    if (state.routed.size() > 63) state.routed[63] = reinterpret_cast<void*>(&Route_SetSamplePositions);
    if (state.routed.size() > 64) state.routed[64] = reinterpret_cast<void*>(&Route_ResolveSubresourceRegion);
    if (state.routed.size() > 65) state.routed[65] = reinterpret_cast<void*>(&Route_SetViewInstanceMask);
    if (state.routed.size() > 66) state.routed[66] = reinterpret_cast<void*>(&Route_WriteBufferImmediate);
    if (state.routed.size() > 67) state.routed[67] = reinterpret_cast<void*>(&Route_SetProtectedResourceSession);
    if (state.routed.size() > 68) state.routed[68] = reinterpret_cast<void*>(&Route_BeginRenderPass);
    if (state.routed.size() > 69) state.routed[69] = reinterpret_cast<void*>(&Route_EndRenderPass);
    if (state.routed.size() > 70) state.routed[70] = reinterpret_cast<void*>(&Route_InitializeMetaCommand);
    if (state.routed.size() > 71) state.routed[71] = reinterpret_cast<void*>(&Route_ExecuteMetaCommand);
    if (state.routed.size() > 72) state.routed[72] = reinterpret_cast<void*>(&Route_BuildRaytracingAccelerationStructure);
    if (state.routed.size() > 73) state.routed[73] = reinterpret_cast<void*>(&Route_EmitRaytracingAccelerationStructurePostbuildInfo);
    if (state.routed.size() > 74) state.routed[74] = reinterpret_cast<void*>(&Route_CopyRaytracingAccelerationStructure);
    if (state.routed.size() > 75) state.routed[75] = reinterpret_cast<void*>(&Route_SetPipelineState1);
    if (state.routed.size() > 76) state.routed[76] = reinterpret_cast<void*>(&Route_DispatchRays);
    if (state.routed.size() > 77) state.routed[77] = reinterpret_cast<void*>(&Route_RSSetShadingRate);
    if (state.routed.size() > 78) state.routed[78] = reinterpret_cast<void*>(&Route_RSSetShadingRateImage);
    if (state.routed.size() > 79) state.routed[79] = reinterpret_cast<void*>(&Route_DispatchMesh);
    if (state.routed.size() > 80) state.routed[80] = reinterpret_cast<void*>(&Route_Barrier);
    if (state.routed.size() > 81) state.routed[81] = reinterpret_cast<void*>(&Route_OMSetFrontAndBackStencilRef);
    if (state.routed.size() > 82) state.routed[82] = reinterpret_cast<void*>(&Route_RSSetDepthBias);
    if (state.routed.size() > 83) state.routed[83] = reinterpret_cast<void*>(&Route_IASetIndexBufferStripCutValue);
    if (state.routed.size() > 84) state.routed[84] = reinterpret_cast<void*>(&Route_SetProgram);
    if (state.routed.size() > 85) state.routed[85] = reinterpret_cast<void*>(&Route_DispatchGraph);
}
