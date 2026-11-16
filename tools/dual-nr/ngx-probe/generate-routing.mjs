// Generate our forwarding adapters from the installed Windows SDK public COM ABI.
import fs from 'node:fs';
import {nativeOnly} from './generate-native-only.mjs';
const sdk = process.argv[2] || 'C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0/um/d3d12.h';
const text = new TextDecoder('utf-8', {fatal:true}).decode(fs.readFileSync(sdk));
const blocks = Array.from({length:11}, (_, version) => {
  const name = 'ID3D12GraphicsCommandList' + (version || '');
  const start = text.indexOf(`typedef struct ${name}Vtbl`);
  if (start < 0) throw new Error(`Missing ${name}`);
  let block = text.slice(start, text.indexOf('END_INTERFACE', start));
  // SAL annotations can contain nested expressions and commas.
  let cleaned='', cursor=0;
  const annotation=/\b_\w+_/g;
  for(let match; (match=annotation.exec(block));) {
    cleaned+=block.slice(cursor,match.index); let end=annotation.lastIndex;
    if(block[end]==='(') { let depth=1; end++; while(depth && end<block.length) { if(block[end]==='(') depth++; if(block[end]===')') depth--; end++; } if(depth) throw new Error('Unclosed SAL annotation'); }
    cursor=end; annotation.lastIndex=end;
  }
  block=cleaned+block.slice(cursor);
  return [...block.matchAll(/(\w+)\s*\(\s*STDMETHODCALLTYPE\s*\*(\w+)\s*\)\s*\(([\s\S]*?)\);/g)].map(m => {
    const declarations = m[3].split(',').map(p => p.trim().replace(/\s+/g, ' '));
    declarations.shift();
    const names = declarations.map(p => { const match = p.match(/(\w+)\s*(?:\[[^\]]+\])?$/); if (!match) throw new Error(p); return match[1]; });
    return {result:m[1], name:m[2], declarations, names};
  });
});
const methods = blocks[10];
const setup = {
  RSSetViewports:'auto saved = Copy(NumViewports, pViewports);',
  RSSetScissorRects:'auto saved = Copy(NumRects, pRects);',
  OMSetBlendFactor:'auto saved = Copy(4, BlendFactor);',
  SetDescriptorHeaps:'auto held = NativeDescriptorHeaps(NumDescriptorHeaps, ppDescriptorHeaps); std::vector<ID3D12DescriptorHeap*> saved; for(const auto& heap:held)saved.push_back(heap.Get());',
  SetComputeRoot32BitConstants:'auto saved = Copy(Num32BitValuesToSet, static_cast<const UINT*>(pSrcData));',
  SetGraphicsRoot32BitConstants:'auto saved = Copy(Num32BitValuesToSet, static_cast<const UINT*>(pSrcData));',
  IASetIndexBuffer:'auto saved = Optional(pView);',
  IASetVertexBuffers:'auto saved = state->binding_arrays.Copy(NumViews, pViews);',
  SOSetTargets:'auto saved = Copy(NumViews, pViews);',
  OMSetRenderTargets:'auto saved = Copy(RTsSingleHandleToDescriptorRange && NumRenderTargetDescriptors ? 1u : NumRenderTargetDescriptors, pRenderTargetDescriptors); auto depth = Optional(pDepthStencilDescriptor); std::shared_ptr<ngx_command_tape::FrozenDescriptors> captured_rtv,captured_dsv; ngx_command_tape::Capture(46,target,[&]{auto rtv=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,NumRenderTargetDescriptors,pRenderTargetDescriptors,RTsSingleHandleToDescriptorRange!=FALSE);auto dsv=pDepthStencilDescriptor?ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1,pDepthStencilDescriptor):nullptr;captured_rtv=std::move(rtv);captured_dsv=std::move(dsv);});',
  SetSamplePositions:'auto saved = Copy(NumSamplesPerPixel * NumPixels, pSamplePositions);',
  RSSetShadingRate:'auto saved = Copy(combiners ? 2u : 0u, combiners);',
};
const replacements = {
  pViewports:'saved.data()',pRects:'saved.data()',BlendFactor:'saved.data()',ppDescriptorHeaps:'saved.data()',
  pSrcData:'saved.data()',pView:'saved ? &*saved : nullptr',pViews:'saved.data()',
  pRenderTargetDescriptors:'captured_rtv ? captured_rtv->values.data() : saved.data()',pDepthStencilDescriptor:'captured_dsv ? captured_dsv->values.data() : depth ? &*depth : nullptr',RTsSingleHandleToDescriptorRange:'captured_rtv ? FALSE : RTsSingleHandleToDescriptorRange',pSamplePositions:'saved.data()',combiners:'saved.empty() ? nullptr : saved.data()',
};
const setters = new Set(['ClearState','IASetPrimitiveTopology','RSSetViewports','RSSetScissorRects','OMSetBlendFactor','OMSetStencilRef','SetPipelineState','SetDescriptorHeaps',
  'SetComputeRootSignature','SetGraphicsRootSignature','SetComputeRootDescriptorTable','SetGraphicsRootDescriptorTable','SetComputeRoot32BitConstant','SetGraphicsRoot32BitConstant',
  'SetComputeRoot32BitConstants','SetGraphicsRoot32BitConstants','SetComputeRootConstantBufferView','SetGraphicsRootConstantBufferView','SetComputeRootShaderResourceView','SetGraphicsRootShaderResourceView',
  'SetComputeRootUnorderedAccessView','SetGraphicsRootUnorderedAccessView','IASetIndexBuffer','IASetVertexBuffers','SOSetTargets','OMSetRenderTargets','SetPredication',
  'OMSetDepthBounds','SetSamplePositions','SetViewInstanceMask','SetProtectedResourceSession','SetPipelineState1','RSSetShadingRate','RSSetShadingRateImage','OMSetFrontAndBackStencilRef','RSSetDepthBias']);
const beforeReplay = {
  ClearState:'tap->reset(target);tap->pipeline(target,pPipelineState);',
  SetPipelineState:'tap->pipeline(target,pPipelineState);',
  SetDescriptorHeaps:'tap->heaps(target,NumDescriptorHeaps,saved.data());',
  SetGraphicsRootSignature:'tap->root(target,pRootSignature);',
  SetGraphicsRootDescriptorTable:'tap->table(target,RootParameterIndex,BaseDescriptor);',
  SetComputeRootSignature:'tap->compute_root(target,pRootSignature);',
  SetComputeRootDescriptorTable:'tap->compute_table(target,RootParameterIndex,BaseDescriptor);',
  OMSetRenderTargets:'tap->targets(target,NumRenderTargetDescriptors,pRenderTargetDescriptors,RTsSingleHandleToDescriptorRange,pDepthStencilDescriptor);',
  ResourceBarrier:'tap->barriers(target,NumBarriers,pBarriers);',
  DrawInstanced:'tap->before_draw(target);',
  DrawIndexedInstanced:'tap->before_draw(target);',
  CopyTextureRegion:'tap->before_copy(target,pDst->pResource,pSrc->pResource);',
  CopyResource:'tap->before_copy(target,pDstResource,pSrcResource);',
  Dispatch:'tap->dispatch(target);',
  ExecuteIndirect:'tap->before_indirect(target,pCommandSignature,pArgumentBuffer,pCountBuffer);',
  DispatchRays:'tap->ray_dispatch(target,pDesc);',
};
const afterReplay = {
  ExecuteIndirect:'tap->after_indirect(target,pCommandSignature,MaxCommandCount,pArgumentBuffer,ArgumentBufferOffset,pCountBuffer,CountBufferOffset);',
  Dispatch:'tap->after_dispatch(target,ThreadGroupCountX,ThreadGroupCountY,ThreadGroupCountZ);',
  DrawInstanced:'tap->after_draw(target,false,VertexCountPerInstance,InstanceCount,StartVertexLocation,0,StartInstanceLocation);',
  DrawIndexedInstanced:'tap->after_draw(target,true,IndexCountPerInstance,InstanceCount,StartIndexLocation,BaseVertexLocation,StartInstanceLocation);',
  ClearRenderTargetView:'tap->clear_target(target,RenderTargetView,ColorRGBA,NumRects,pRects);',
  ClearDepthStencilView:'tap->clear_depth(target,DepthStencilView,ClearFlags,Depth,Stencil,NumRects,pRects);',
  ClearUnorderedAccessViewFloat:'if(tap->clear_float)tap->clear_float(target,ViewCPUHandle,pResource,Values,NumRects,pRects);',
  WriteBufferImmediate:'if(tap->write_immediate)tap->write_immediate(target,Count,pParams,pModes);',
  CopyTextureRegion:'tap->copy_texture(target,pDst,DstX,DstY,DstZ,pSrc,pSrcBox);',
  CopyResource:'tap->copy_resource(target,pDstResource,pSrcResource);',
};
function recordTape(m,slot) {
  const name=m.name;
  if(name==='Barrier')return `if(ngx_command_tape::Capturing()){auto barriers=std::make_shared<ngx_native_only::Barriers>(NumBarrierGroups,pBarrierGroups);RecordTape(*state,[=](ID3D12GraphicsCommandList* to){if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);tap && tap->observe_enhanced_barriers)tap->observe_enhanced_barriers(to,NumBarrierGroups,barriers->groups.data());ngx_command_tape::Unsupported("Barrier");},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(${slot},to,NumBarrierGroups,barriers->groups.data());});}`;
  if(name==='WriteBufferImmediate')return `if(ngx_command_tape::Capturing()){auto writes=Copy(Count,pParams);auto modes=Copy(Count,pModes);for(const auto& write:writes)state->tape->addresses.push_back(write.Dest);RecordTape(*state,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap || !tap->write_immediate){ngx_command_tape::Unsupported("WriteBufferImmediate has no replay observer");return;}tap->write_immediate(to,Count,writes.data(),modes.empty()?nullptr:modes.data());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(${slot},to,Count,writes.data(),modes.empty()?nullptr:modes.data());});}`;
  if(name==='ClearUnorderedAccessViewFloat')return `if(ngx_command_tape::Capturing()){auto held=Keep(pResource);auto frozen=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,&ViewCPUHandle);auto values=Copy(4,Values);auto rects=Copy(NumRects,pRects);RecordTape(*state,[=](ID3D12GraphicsCommandList* to){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap || !tap->clear_float){ngx_command_tape::Unsupported("ClearUnorderedAccessViewFloat has no replay observer");return;}tap->clear_float(to,frozen->values[0],held.Get(),values.data(),NumRects,rects.empty()?nullptr:rects.data());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(${slot},to,ViewGPUHandleInCurrentHeap,frozen->values[0],held.Get(),values.data(),NumRects,rects.empty()?nullptr:rects.data());});}`;
  if(name==='DispatchRays')return `if(ngx_command_tape::Capturing()){const auto saved=*pDesc;RecordTape(*state,[saved](ID3D12GraphicsCommandList* to){if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed))tap->ray_dispatch(to,&saved);},[saved](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(${slot},to,&saved);});}`;
  if(name==='BeginRenderPass')return `if(ngx_command_tape::Capturing()){auto pass=render_pass_tape::Capture(target,NumRenderTargets,pRenderTargets,pDepthStencil,Flags);RecordTape(*state,[pass](ID3D12GraphicsCommandList* to){pass->Private(to);},[pass](ID3D12GraphicsCommandList* to){pass->Native(to);});}`;
  if(name==='EndRenderPass')return `if(ngx_command_tape::Capturing())RecordTape(*state,render_pass_tape::EndPrivate,render_pass_tape::EndNative);`;
  if(name==='ClearUnorderedAccessViewUint')return `if(ngx_command_tape::Capturing()){auto held=Keep(pResource);auto frozen=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,1,&ViewCPUHandle);auto values=Copy(4,Values);auto rects=Copy(NumRects,pRects);RecordTape(*state,[held](ID3D12GraphicsCommandList*){const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap || !tap->dependent_resource){ngx_command_tape::Unsupported("ClearUnorderedAccessViewUint has no resource dependency observer");return;}const bool dependent=tap->dependent_resource(held.Get());static bool reported[2]{};if(!reported[dependent]){reported[dependent]=true;const auto shape=held->GetDesc();twinmeleon::logging::Write(twinmeleon::logging::Level::info,"Downstream unordered clear: private="+std::to_string(dependent)+", resource="+std::to_string(reinterpret_cast<uintptr_t>(held.Get()))+", width="+std::to_string(shape.Width)+", height="+std::to_string(shape.Height)+", format="+std::to_string(shape.Format));}if(dependent)ngx_command_tape::Unsupported("ClearUnorderedAccessViewUint writes a private resource");},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(${slot},to,ViewGPUHandleInCurrentHeap,frozen->values[0],held.Get(),values.data(),NumRects,rects.data());});}`;
  if(name==='BuildRaytracingAccelerationStructure')return `if(ngx_command_tape::Capturing()){auto observed=ngx_raytracing_observation::Capture(pDesc,NumPostbuildInfoDescs,pPostbuildInfoDescs);RecordTape(*state,[observed](ID3D12GraphicsCommandList*){ngx_raytracing_observation::Executed(observed);if(ngx_raytracing_observation::RequiresPrivateBuild(observed))ngx_command_tape::Unsupported("BuildRaytracingAccelerationStructure consumes private GPU addresses");},[observed](ID3D12GraphicsCommandList* to){const auto description=observed->Description();CallNativeSlot<Fn>(${slot},to,&description,UINT(observed->postbuild.size()),observed->postbuild.data());});}`;
  if(setters.has(name)) {
    if(name==='SetPredication')return 'if(ngx_command_tape::Capturing()){ngx_command_tape::Reference(pBuffer);RecordTape(*state,state->bindings.back());}';
    return 'if(ngx_command_tape::Capturing())RecordTape(*state,state->bindings.back());';
  }
  const tap='const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);if(!tap)return;';
  const operation={
    DrawInstanced:'ngx_command_tape::BeforeGraphics();tap->before_draw(to);tap->after_draw(to,false,VertexCountPerInstance,InstanceCount,StartVertexLocation,0,StartInstanceLocation);',
    DrawIndexedInstanced:'ngx_command_tape::BeforeGraphics();tap->before_draw(to);tap->after_draw(to,true,IndexCountPerInstance,InstanceCount,StartIndexLocation,BaseVertexLocation,StartInstanceLocation);',
    Dispatch:'tap->dispatch(to);tap->after_dispatch(to,ThreadGroupCountX,ThreadGroupCountY,ThreadGroupCountZ);',
    CopyResource:'tap->before_copy(to,held_destination.Get(),held_source.Get());tap->copy_resource(to,held_destination.Get(),held_source.Get());',
    CopyBufferRegion:'tap->before_copy(to,held_destination.Get(),held_source.Get());tap->copy_buffer(to,held_destination.Get(),DstOffset,held_source.Get(),SrcOffset,NumBytes);',
    ExecuteIndirect:'tap->before_indirect(to,held_signature.Get(),held_arguments.Get(),held_count.Get());tap->after_indirect(to,held_signature.Get(),MaxCommandCount,held_arguments.Get(),ArgumentBufferOffset,held_count.Get(),CountBufferOffset);',
    ResourceBarrier:'tap->barriers(to,NumBarriers,tape_snapshot->barriers.data());',
    CopyTextureRegion:'tap->before_copy(to,tape_destination.pResource,tape_source.pResource);tap->copy_texture(to,&tape_destination,DstX,DstY,DstZ,&tape_source,tape_box?&*tape_box:nullptr);',
    ClearRenderTargetView:'tap->clear_target(to,tape_views->values[0],tape_color.data(),NumRects,tape_rects.data());',
    ClearDepthStencilView:'tap->clear_depth(to,tape_views->values[0],ClearFlags,Depth,Stencil,NumRects,tape_rects.data());',
  }[name];
  if(operation) {
    const nativeArgs={
      DrawInstanced:'VertexCountPerInstance,InstanceCount,StartVertexLocation,StartInstanceLocation',
      DrawIndexedInstanced:'IndexCountPerInstance,InstanceCount,StartIndexLocation,BaseVertexLocation,StartInstanceLocation',
      Dispatch:'ThreadGroupCountX,ThreadGroupCountY,ThreadGroupCountZ',
      CopyResource:'held_destination.Get(),held_source.Get()',
      CopyBufferRegion:'held_destination.Get(),DstOffset,held_source.Get(),SrcOffset,NumBytes',
      ExecuteIndirect:'held_signature.Get(),MaxCommandCount,held_arguments.Get(),ArgumentBufferOffset,held_count.Get(),CountBufferOffset',
      ResourceBarrier:'NumBarriers,tape_snapshot->barriers.data()',
      CopyTextureRegion:'&tape_destination,DstX,DstY,DstZ,&tape_source,tape_box?&*tape_box:nullptr',
      ClearRenderTargetView:'tape_views->values[0],tape_color.data(),NumRects,tape_rects.data()',
      ClearDepthStencilView:'tape_views->values[0],ClearFlags,Depth,Stencil,NumRects,tape_rects.data()',
    }[name];
    let prepare='';
    if(name==='DrawInstanced' || name==='DrawIndexedInstanced' || name==='ExecuteIndirect' || name==='Dispatch')prepare='if(state->tape->draw_origin.empty() && ngx_command_tape::capture_origin)state->tape->draw_origin=ngx_command_tape::capture_origin();';
    if(name==='CopyResource')prepare='auto held_destination=Keep(pDstResource),held_source=Keep(pSrcResource);';
    if(name==='CopyBufferRegion')prepare='auto held_destination=Keep(pDstBuffer),held_source=Keep(pSrcBuffer);';
    if(name==='ExecuteIndirect')prepare='auto held_signature=Keep(pCommandSignature);auto held_arguments=Keep(pArgumentBuffer),held_count=Keep(pCountBuffer);';
    if(name==='ResourceBarrier')prepare='auto tape_snapshot=ngx_command_tape::FreezeBarriers(NumBarriers,pBarriers);';
    if(name==='CopyTextureRegion')prepare='auto tape_destination=*pDst,tape_source=*pSrc;auto tape_box=Optional(pSrcBox);auto held_destination=Keep(pDst->pResource),held_source=Keep(pSrc->pResource);';
    if(name==='ClearRenderTargetView')prepare='auto tape_views=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1,&RenderTargetView);auto tape_color=Copy(4,ColorRGBA);auto tape_rects=Copy(NumRects,pRects);';
    if(name==='ClearDepthStencilView')prepare='auto tape_views=ngx_command_tape::Freeze(target,D3D12_DESCRIPTOR_HEAP_TYPE_DSV,1,&DepthStencilView);auto tape_rects=Copy(NumRects,pRects);';
    const unused=(name==='CopyTextureRegion'?'(void)held_destination;(void)held_source;':'');
    return `if(ngx_command_tape::Capturing()){${prepare}RecordTape(*state,[=](ID3D12GraphicsCommandList* to){${unused}${tap}${operation}},[=](ID3D12GraphicsCommandList* to){${unused}CallNativeSlot<Fn>(${slot},to,${nativeArgs});});}`;
  }
  if(['SetMarker','BeginEvent','EndEvent'].includes(name))return ''; // Debug annotations do not affect private pixels.
  if(name==='BeginQuery' || name==='EndQuery')return `if(ngx_command_tape::Capturing()){auto held_query=Keep(pQueryHeap);RecordTape(*state,[=](ID3D12GraphicsCommandList*){if(ngx_command_tape::CpuQuerySink(held_query.Get(),Type))return;const auto detail=std::string("${name} has no CPU-only query sink type=")+std::to_string(Type);ngx_command_tape::Unsupported(detail.c_str());},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(${slot},to,held_query.Get(),Type,Index);});}`;
  if(name==='ResolveQueryData')return `if(ngx_command_tape::Capturing()){ngx_command_tape::ObserveQueryResolve(pQueryHeap,Type,pDestinationBuffer);auto held_query=Keep(pQueryHeap);auto held_destination=Keep(pDestinationBuffer);RecordTape(*state,[=](ID3D12GraphicsCommandList*){if(!twinmeleon::d3d12_replay_resource_parts::cpu_readback(held_destination.Get()))ngx_command_tape::Unsupported("GPU-consumed ResolveQueryData");},[=](ID3D12GraphicsCommandList* to){CallNativeSlot<Fn>(${slot},to,held_query.Get(),Type,StartIndex,NumQueries,held_destination.Get(),AlignedDestinationBufferOffset);});}`;
  return nativeOnly(m,slot);
}
let out = '// Generated own forwarding/state adapters; public Windows SDK 10.0.26100.0 COM ABI.\n';
const presentationWrites={
  DrawInstanced:'if(VertexCountPerInstance && InstanceCount)PresentationDraw(*state);',
  DrawIndexedInstanced:'if(IndexCountPerInstance && InstanceCount)PresentationDraw(*state);',
  DispatchMesh:'if(ThreadGroupCountX && ThreadGroupCountY && ThreadGroupCountZ)PresentationDraw(*state);',
  ExecuteIndirect:'if(MaxCommandCount)PresentationDraw(*state);',
  ExecuteBundle:'PresentationDraw(*state);',
  OMSetRenderTargets:'PresentationTargets(*state,NumRenderTargetDescriptors,pRenderTargetDescriptors,RTsSingleHandleToDescriptorRange);',
  BeginRenderPass:'PresentationPass(*state,NumRenderTargets,pRenderTargets);',
  ClearRenderTargetView:'PresentationClear(*state,RenderTargetView);',
  CopyTextureRegion:'PresentationWrite(*state,pDst->pResource);',
  CopyResource:'PresentationWrite(*state,pDstResource);',
  ResolveSubresource:'PresentationWrite(*state,pDstResource);',
  ResolveSubresourceRegion:'PresentationWrite(*state,pDstResource);',
  ClearState:'state->presentation_targets.clear();++state->presentation_bind_version;',
};
for (let i=9;i<methods.length;i++) {
  const m=methods[i];
  if (['Close','Reset'].includes(m.name)) continue;
  const comma=m.declarations.length ? ', ' : '';
  out += `${m.result} STDMETHODCALLTYPE Route_${m.name}(ID3D12GraphicsCommandList* self${comma}${m.declarations.join(', ')}) {\n`;
  if(beforeReplay[m.name] || afterReplay[m.name] || presentationWrites[m.name]) out += '    const twinmeleon::downstream_replay::public_observation_scope observation_scope;\n';
  out += `    auto state = Find(self); using Fn = ${m.result}(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*${comma}${m.declarations.join(', ')});\n`;
  out += `    auto target = Target(*state); const auto call = reinterpret_cast<Fn>(target==self ? state->original[${i}] : (*reinterpret_cast<void***>(target))[${i}]);\n`;
  if(presentationWrites[m.name])out += `    if(observation_scope.owner){${presentationWrites[m.name]}}\n`;
  if (setters.has(m.name)) {
    if (setup[m.name]) out += `    ${setup[m.name]}\n`;
    const objects=m.declarations.filter(p => /ID3D12\w+ \*\w+$/.test(p));
    for (const p of objects) { const n=p.match(/(\w+)$/)[1]; out += `    auto held_${n} = Keep(${n});\n`; }
    const replay=m.names.map(n => (setup[m.name] && replacements[n]) || (objects.some(p=>p.endsWith('*'+n)) ? `held_${n}.Get()` : n));
    const capture=m.name==='IASetVertexBuffers' || setup[m.name]?.includes('auto saved = Copy(') ? '[=, saved=std::move(saved)]' : '[=]';
    const translation=Object.fromEntries(m.names.map((n,index)=>[n,replay[index]]));translation.target='to';
    const metadata=(beforeReplay[m.name]||'').replace(/\b\w+\b/g,n=>translation[n]||n);
    const observe=metadata?`const twinmeleon::downstream_replay::public_observation_scope observation; if(twinmeleon::downstream_replay::command_replay_depth)if(const auto* tap=twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed)){${metadata}} `:'';
    const diagnose=m.name==='IASetPrimitiveTopology'?'if(twinmeleon::downstream_replay::command_replay_depth){ngx_command_tape::applied_topology=PrimitiveTopology;++ngx_command_tape::topology_bindings;} ':m.name==='ClearState'?'if(twinmeleon::downstream_replay::command_replay_depth){ngx_command_tape::applied_topology=0;++ngx_command_tape::clear_bindings;} ':'';
    out += `    state->bindings.emplace_back(${capture}(ID3D12GraphicsCommandList* to) mutable { ${m.name==='SetDescriptorHeaps'?'(void)held; ':''}${observe}${diagnose}CallNativeSlot<Fn>(${i},to${comma}${replay.join(', ')}); });\n`;
    const first=m.names.includes('RootParameterIndex')?'RootParameterIndex':m.names.includes('StartSlot')?'StartSlot':'0';
    const count=m.name==='IASetVertexBuffers'?'NumViews':'0';
    out += `    ngx_source_consumption::BindingAdded(state->binding_consumption,${i},${first},${count});\n`;
  }
  if (m.name==='BeginQuery') out += '    state->queries.emplace(pQueryHeap, Index);\n';
  if (m.name==='EndQuery') out += '    state->queries.erase({pQueryHeap, Index});\n';
  if (m.name==='BeginRenderPass') out += '    state->render_pass = true;\n';
  if (m.name==='EndRenderPass') out += '    state->render_pass = false;\n';
  if (m.name==='ResourceBarrier') out += '    TrackBarriers(*state, NumBarriers, pBarriers);\n';
  if(['SetComputeRootShaderResourceView','SetGraphicsRootShaderResourceView','SetComputeRootUnorderedAccessView','SetGraphicsRootUnorderedAccessView'].includes(m.name))out += `    if(ngx_command_tape::Capturing())ngx_raytracing_observation::Use("${m.name}",BufferLocation,RootParameterIndex,target);\n`;
  let tape=recordTape(m,i);
  if(tape) {
    const gate='if(ngx_command_tape::Capturing())';
    if(!tape.startsWith(gate))throw new Error(`Capture boundary missing: ${m.name}`);
    tape=tape.slice(gate.length);
    if(tape.startsWith('{'))tape=tape.slice(1,-1);
    out += `    ngx_command_tape::Capture(${i},target,*state->tape,[&]{${tape.replaceAll('RecordTape(*state,',`RecordTypedTape(*state,${i},`)}});\n`;
  }
  if (['ExecuteBundle','SetProgram'].includes(m.name)) out += `    state->untracked_binding = "${m.name}";\n`;
  const immediate=m.name==='SetDescriptorHeaps' ? m.names.map(n=>n==='ppDescriptorHeaps'?'saved.data()':n) : m.names;
  if(beforeReplay[m.name] || afterReplay[m.name]) {
    const metadata = ['ClearState','SetPipelineState','SetDescriptorHeaps','SetGraphicsRootSignature','SetGraphicsRootDescriptorTable','SetComputeRootSignature','SetComputeRootDescriptorTable','OMSetRenderTargets'].includes(m.name);
    out += `    const auto* tap=ngx_command_tape::Capturing()?nullptr:${metadata?'':'!observation_scope.owner?nullptr:'}twinmeleon::downstream_replay::route_observer.load(std::memory_order_relaxed);\n`;
  }
  if(beforeReplay[m.name])out += `    if(tap) { ${beforeReplay[m.name]} }\n`;
  out += `    ${m.result==='void'?'':'return '}CallOriginal(*state,call,target${comma}${immediate.join(', ')});\n`;
  if(afterReplay[m.name])out += `    if(tap) { ${afterReplay[m.name]} }\n`;
  if(m.name==='CopyBufferRegion') out += '    if(ngx_observation_copy::enabled) if(auto entry=ngx_observation_copy::Copied(pDstBuffer,DstOffset,pSrcBuffer,SrcOffset,NumBytes,[&](auto destination,auto to,auto source,auto from,auto bytes){CallOriginal(*state,call,target,destination,to,source,from,bytes);})) state->observation_writes.push_back(std::move(entry));\n';
  if(m.name==='CopyBufferRegion') out += '    if(ngx_observation_copy::enabled) if(auto entry=ngx_observation_copy::Copied(pSrcBuffer,SrcOffset,pSrcBuffer,SrcOffset,NumBytes,[&](auto destination,auto to,auto source,auto from,auto bytes){CallOriginal(*state,call,target,destination,to,source,from,bytes);})) state->observation_writes.push_back(std::move(entry));\n';
  out += '}\n';
}
out += `inline constexpr unsigned version_slots[] = {${blocks.map(b=>b.length).join(', ')}};\n`;
out += 'void SetRoutes(State& state) {\n    state.routed = state.original;\n    state.routed[9] = reinterpret_cast<void*>(&RouteClose); state.routed[10] = reinterpret_cast<void*>(&RouteReset);\n';
for(let i=11;i<methods.length;i++) out += `    if (state.routed.size() > ${i}) state.routed[${i}] = reinterpret_cast<void*>(&Route_${methods[i].name});\n`;
out += '}\n';
fs.writeFileSync(new URL('./routing.generated.hpp',import.meta.url),out,{encoding:'utf8'});
const names='// Generated from the public Windows SDK command-list ABI. IDs are vtable slots.\n#pragma once\n#include <array>\n#include <string_view>\nnamespace twinmeleon::downstream_replay::operation_trace {\ninline constexpr std::array<std::string_view,'+methods.length+'> names={\n'+methods.map(m=>'    "'+m.name+'",').join('\n')+'\n};\ninline std::string_view name(unsigned kind) noexcept { return kind && kind<names.size()?names[kind]:"Processing condition"; }\n}\n';
fs.writeFileSync(new URL('../../../src/discovery/d3d12_replay_operation_names.hpp',import.meta.url),names,{encoding:'utf8'});
process.stdout.write(JSON.stringify({methods:methods.length, versions:blocks.map(b=>b.length)})+'\n');
