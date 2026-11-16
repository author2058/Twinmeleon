// Freeze the application's arguments even when private replay is unsupported.
// Omitting private work must never omit or duplicate the original game call.
export function nativeOnly(m,slot) {
  const name=m.name;
  const args=[...m.names];let prepare='';
  const replace=(key,value)=>{args[args.indexOf(key)]=value;};
  for(const declaration of m.declarations.filter(p=>/ID3D12\w+ \*\w+$/.test(p))) {
    const key=declaration.match(/(\w+)$/)[1];prepare+=`auto held_${key}=Keep(${key});`;replace(key,`held_${key}.Get()`);
  }
  const array=(key,count,type='')=>{prepare+=`auto saved_${key}=Copy(${count},${type?`static_cast<const ${type}*>(${key})`:key});`;replace(key,`saved_${key}.empty()?nullptr:saved_${key}.data()`);};
  const value=key=>{prepare+=`auto saved_${key}=Optional(${key});`;replace(key,`saved_${key}?&*saved_${key}:nullptr`);};
  if(name==='CopyTiles'){value('pTileRegionStartCoordinate');value('pTileRegionSize');}
  else if(name==='ResolveSubresource' || name==='ExecuteBundle' || name==='CopyRaytracingAccelerationStructure' || name==='DispatchMesh' || name==='IASetIndexBufferStripCutValue'){}
  else if(name==='DiscardResource') {
    // The shared snapshot owns the nested pointer through all lambda copies.
    prepare+='auto region=std::make_shared<ngx_native_only::Discard>(pRegion);';replace('pRegion','region->Get()');
  } else if(name==='AtomicCopyBufferUINT' || name==='AtomicCopyBufferUINT64') {
    array('ppDependentResources','Dependencies');array('pDependentSubresourceRanges','Dependencies');prepare+='auto held_dependencies=Hold(saved_ppDependentResources);';
  } else if(name==='ResolveSubresourceRegion')value('pSrcRect');
  else if(name==='InitializeMetaCommand')array('pInitializationParametersData','InitializationParametersDataSizeInBytes','BYTE');
  else if(name==='ExecuteMetaCommand')array('pExecutionParametersData','ExecutionParametersDataSizeInBytes','BYTE');
  else if(name==='EmitRaytracingAccelerationStructurePostbuildInfo'){value('pDesc');array('pSourceAccelerationStructureData','NumSourceAccelerationStructures');}
  else if(name==='Barrier') {prepare+='auto barriers=std::make_shared<ngx_native_only::Barriers>(NumBarrierGroups,pBarrierGroups);';replace('pBarrierGroups','barriers->groups.data()');}
  else if(name==='SetProgram')value('pDesc');
  else if(name==='DispatchGraph'){prepare+='auto graph=std::make_shared<ngx_native_only::Graph>(*pDesc);';replace('pDesc','&graph->description');}
  else throw new Error(`Missing native preservation contract: ${name}`);
  const lifetime=name==='AtomicCopyBufferUINT' || name==='AtomicCopyBufferUINT64'?'(void)held_dependencies;':'';
  return `if(ngx_command_tape::Capturing()){${prepare}RecordTape(*state,[](ID3D12GraphicsCommandList*){ngx_command_tape::Unsupported("${name}");},[=](ID3D12GraphicsCommandList* to) mutable {${lifetime}CallNativeSlot<Fn>(${slot},to${args.length?',':''}${args.join(',')});});}`;
}
