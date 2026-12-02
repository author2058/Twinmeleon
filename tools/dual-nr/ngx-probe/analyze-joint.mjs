import fs from 'node:fs';
import path from 'node:path';

export function checkResourceBanks(snapshots,created,banks,errors) {
  for(const bank of banks) {
    const source=snapshots.find(row=>row.generation===created.generation && row.input_stage===bank.input_stage
      && row.resource_banks?.some(item=>item.lane===created.lane && item.epoch===created.epoch && item.resource_generation===bank.resource_generation));
    if(!source || !Number.isFinite(source.output_width) || !Number.isFinite(source.output_height) || !Number.isFinite(source.output_format))
      errors.push(`Host ${created.pid} stage ${bank.input_stage} resource generation ${bank.resource_generation} lacks source shape evidence`);
    else if(bank.width!==source.output_width || bank.height!==source.output_height || bank.format!==source.output_format)
      errors.push(`Host ${created.pid} changed stage ${bank.input_stage} resource shape`);
  }
}

export function checkInputOwnership(hostRows,errors,label) {
  const suppressed=new Set(),active=new Map(),rejected=new Set();
  let replayPolicy='auto';
  for(const row of hostRows) {
    if(row.event==='host_replay_policy' && row.applied_before_plugin_load===true) {
      replayPolicy=row.policy;
    } else if(row.event==='host_input_ownership') {
      const index=hostRows.indexOf(row);
      const preceding=hostRows.slice(0,index);
      const create=preceding.findLast(x=>x.event==='host_ngx_request_origin' && x.operation==='CreateFeature.list' && x.module===row.module && x.parameters===row.parameters);
      const evaluation=preceding.findLast(x=>x.event==='host_ngx_request_origin' && x.operation==='EvaluateFeature.list' && x.module===row.module && x.parameters===row.parameters && x.handle===row.handle);
      const output=hostRows.find(x=>x.event==='host_output_evidence' && x.sequence===row.sequence && x.gpu_completed===true && x.writes===row.scene_writes);
      if(row.owner!=='plugin_scene_request' || row.feature!==1 || row.early_supply!==(replayPolicy==='always') || !row.scene_writes || !output
          || create?.feature!==1 || create.origin!=='outside_game_replay' || create.host_sequence_at_call!==row.creation_sequence
          || evaluation?.origin!=='outside_game_replay' || !['scene_fx','scene_present'].includes(evaluation.host_phase_at_call)
          || evaluation.host_sequence_at_call!==row.sequence || row.evaluation_sequence!==row.sequence || evaluation.list!==create.list || evaluation.list!==row.list
          || !evaluation.color || !evaluation.output || evaluation.color!==row.color || evaluation.output!==row.output || evaluation.color_result!==1 || evaluation.output_result!==1) {
        errors.push(`${label} input ownership lacks public request and submitted scene evidence ${row.sequence}`);
      } else active.set(row.parameters,row);
    } else if(row.event==='host_input_ownership_retired') {
      for(const [key,request] of active)if(request.handle===row.object || request.parameters===row.object)active.delete(key);
      if(active.size || row.early_supply!==(replayPolicy!=='never'))errors.push(`${label} retired input ownership without its public object lifetime`);
    } else if(row.event==='host_optional_ngx_create_failed') {
      if(replayPolicy!=='auto' || row.policy!=='auto' || (row.result>>>20)!==0xbad || row.device_status!==0 || row.partial_feature!==false
          || row.input_stage!==0 || row.scene_continues!==true || row.native_game_continues!==true || !Number.isFinite(row.feature_id))
        errors.push(`${label} optional creation rejection lacks a live scene and normal provider failure ${row.sequence}`);
      else {rejected.add(row.feature_id);suppressed.add(row.sequence);}
    } else if(row.event==='host_source_request_suppressed') {
      const automatic=replayPolicy==='auto' && active.size && row.reason==='observed_scene_owned_request';
      const explicit=replayPolicy==='never' && row.reason==='user_disabled_replay';
      const declined=replayPolicy==='auto' && rejected.has(row.feature_id) && row.reason==='auto_creation_rejected';
      if((!automatic && !explicit && !declined) || row.input_stage!==0 || row.native_game_continues!==true)
        errors.push(`${label} skipped source request without observed independent ownership ${row.sequence}`);
      else suppressed.add(row.sequence);
    }
  }
  return suppressed;
}

export function checkSourceCaller(sourceRows,hostRows,frames,errors,label,suppressed=new Set()) {
  const callers=hostRows.filter(row=>row.event==='host_source_ngx_caller');
  if(!callers.length) {
    if(frames.some(row=>row.ngx===true))errors.push(`${label} replayed NGX without a source caller activation`);
    return false;
  }
  const rejected=new Set(hostRows.filter(row=>row.event==='host_optional_ngx_create_failed').map(row=>row.sequence));
  const caller=callers[0],firstEarly=frames.find(row=>row.input_stage===0 && (!suppressed.has(row.sequence) || rejected.has(row.sequence)));
  if(callers.length!==1 || !hostRows.some(row=>row.event==='host_backend' && row.source_ngx_caller_available===true)
      || caller.activated_by_actual_early_input!==true || !firstEarly || caller.sequence!==firstEarly.sequence || caller.source_sequence!==firstEarly.source_sequence)
    errors.push(`${label} source caller activation does not match its first real early input`);
  if(!sourceRows.some(row=>row.event==='export' && /^NVSDK_NGX_D3D(11|12)_EvaluateFeature$/.test(row.name) && row.module_path===caller.runtime)
      || !sourceRows.some(row=>row.event==='evaluate_begin' && row.evaluation===caller.source_sequence))
    errors.push(`${label} source caller lacks the game's actual provider/call evidence`);
  if(frames.some(row=>row.ngx!==(row.input_stage===0 && row.sequence>=caller.sequence && !suppressed.has(row.sequence))))
    errors.push(`${label} source caller replayed a wrong stage or skipped an early call`);
  return true;
}

// Verify the source's actual stages and, when present, per-lane submitted output
// selection. Native pixel equivalence remains a separate acceptance contract.
export function analyzeJoint(input,rows,errors,checks) {
  const directory=path.dirname(input);
  const text=file=>new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,file)));
  const session=JSON.parse(text('session.json')),exit=JSON.parse(text('exit.json'));
  const snapshots=rows.filter(row=>row.event==='input_snapshot');
  const early=snapshots.filter(row=>row.input_stage===0),late=snapshots.filter(row=>row.input_stage>0);
  const returns=rows.filter(row=>row.event==='host_return');
  const contract=rows.find(row=>row.event==='source_contract');
  const split=contract?.scene_boundaries===true;
  const sourceNgxCalls=rows.filter(row=>row.event==='evaluate_begin').length;
  // Automatic startup permits games without NGX. Receiving early textures is
  // required only when the source contract requires NGX or the game uses it.
  const earlyRequired=contract?.source_ngx_required!==false || sourceNgxCalls>0;
  if(!session.normalStartup || session.bootstrapEnvironmentVariables!==false || session.windowVisible!==true)errors.push('Joint input lacks normal visible startup');
  if(exit.exitCode!==0 || exit.forced || !rows.some(row=>row.event==='source_close'))errors.push('Joint input game did not close normally');
  if(!late.length)errors.push('The source did not supply the real late input stage');
  if(earlyRequired && !early.length)errors.push('The source did not supply the required real early NGX input stage');
  for(const row of rows.filter(row=>row.event==='observer_error' || row.event==='capture_failed'))errors.push(JSON.stringify(row));
  const sources=new Map(snapshots.map(row=>[`${row.generation}/${row.evaluation}`,row]));
  const pairs=rows.filter(row=>row.event==='frame_pair');
  const boundaryOutputs=contract.result_strategy==='source_boundary_outputs';
  const deferred=new Map();
  if(boundaryOutputs)for(const row of rows.filter(row=>row.event==='boundary_layout_deferred')) {
    const key=`${row.generation}/${row.evaluation}`;
    const source=sources.get(key);
    if(deferred.has(key) || !source || source.source_sequence!==row.source_sequence ||
      source.input_stage!==row.input_stage || ![0,1].includes(row.input_stage) || !row.target || (row.input_stage===1 && !row.scene_frame))
      errors.push(`Invalid deferred source boundary ${key}`);
    deferred.set(key,row);
  }
  const expectedPairs=boundaryOutputs?snapshots.length-deferred.size:snapshots.filter(row=>row.input_stage===contract.comparison_stage).length;
  if(pairs.length!==expectedPairs)errors.push('Comparison publication differs from the selected source boundaries');
  for(const pair of pairs) {
    const source=sources.get(`${pair.generation}/${pair.evaluation}`);
    if(!source || deferred.has(`${pair.generation}/${pair.evaluation}`) || pair.input_stage!==(boundaryOutputs?source.input_stage:contract.comparison_stage) || !pair.a || !pair.b || source.sequence>=pair.sequence)errors.push(`Pair ${pair.generation}/${pair.evaluation} has no matching selected input`);
  }
  for(const frame of rows.filter(row=>row.event==='late_frame')) {
    const source=sources.get(`${frame.generation}/${frame.evaluation}`);
    const validBoundary=split?(source?.input_stage===1?frame.boundary==='present':source?.input_stage===2 && ['reshade_begin_effects','reshade_overlay_without_source_effects'].includes(frame.boundary)):frame.boundary==='reshade_begin_effects';
    if(!source || source.input_stage===0 || source.source_sequence!==frame.source_sequence || !validBoundary || !frame.game_color || frame.motion_supplied!==false)errors.push(`Late source ${frame.generation}/${frame.evaluation} is not the actual scene`);
    const nextPresent=late.find(row=>row.generation===frame.generation && row.input_stage===1 && row.evaluation>frame.evaluation);
    if(!rows.some(row=>row.event==='finish_present' && (split?row.returned_evaluation>=frame.evaluation && (!nextPresent || row.returned_evaluation<nextPresent.evaluation):row.returned_evaluation===frame.evaluation) && row.sequence>frame.sequence))errors.push(`Late source ${frame.evaluation} has no following game Present`);
  }
  for(const source of early) {
    const begin=rows.find(row=>row.event==='evaluate_begin' && row.evaluation===source.source_sequence);
    const end=rows.find(row=>row.event==='evaluate_end' && row.evaluation===source.source_sequence);
    if(!begin || end?.result!==1)errors.push(`Early source ${source.source_sequence} lacks native NGX continuation`);
  }
  const observed=boundaryOutputs || contract.result_strategy==='observed_outputs';
  const evidence=new Map(),hostLanes=[];
  for(const created of rows.filter(row=>row.event==='managed_host_started')) {
    const lane=session.lanes.find(row=>row.lane===created.lane);
    const prefix=lane.prefix;
    const subdirectory=created.generation?`generation-${created.generation}/`:'';
    const hostRows=[];
    for(const line of text(subdirectory+prefix+'.stdout.jsonl').trimEnd().split('\n')) {
      if(line.startsWith('{'))hostRows.push(JSON.parse(line));
      else if(!/^\[\d{4}-\d{2}-\d{2} /.test(line))errors.push(`Unclassified host stdout: ${line}`);
    }
    const frames=hostRows.filter(row=>row.event==='host_evaluate');
    for(const row of hostRows.filter(row=>row.event==='host_output_evidence')) {
      evidence.set(`${created.generation}/${created.lane}/${row.sequence}`,row);
      if(row.gpu_completed!==true || !row.resource || row.writes<0 || row.writes>63)
        errors.push(`Host ${created.pid} has invalid output evidence ${row.sequence}`);
    }
    const lateFrames=frames.filter(row=>row.input_stage>0);
    const earlyFrames=frames.filter(row=>row.input_stage===0);
    const backend=hostRows.find(row=>row.event==='host_backend');
    const effects=backend?.api_interface==='reshade-effects';
    const suppressed=checkInputOwnership(hostRows,errors,`Host ${created.pid}`);
    const sourceCaller=effects && checkSourceCaller(rows,hostRows,frames,errors,`Host ${created.pid}`,suppressed);
    if(!hostRows.some(row=>row.event==='host_input_contract' && row.joint_input))errors.push(`Host ${created.pid} lacks joint input identity`);
    checks.checkScenePresent(hostRows,lateFrames,`Host ${created.pid} late stage`);
    if(effects)checks.checkEffectsProcessing(hostRows,frames,`Host ${created.pid}`,sourceCaller,suppressed);
    checks.checkDriverShutdownAdapter(hostRows,lane?.driverShutdownAbi,`Host ${created.pid}`);
    const returned=returns.filter(row=>row.host_pid===created.pid);
    const stopped=rows.find(row=>row.event==='managed_host_stopped' && row.pid===created.pid && row.generation===created.generation);
    if(!stopped || stopped.exit_code!==0 || stopped.forced || hostRows.some(row=>row.event==='host_error') || !hostRows.some(row=>row.event==='host_shutdown' && row.normal))errors.push(`Host ${created.pid} failed its lifecycle`);
    if(frames.length!==returned.length)errors.push(`Host ${created.pid} return count mismatch`);
    for(let i=0;i<frames.length;++i) {
      const frame=frames[i],source=sources.get(`${created.generation}/${frame.sequence}`);
      if(frame.sequence!==i+1 || frame.result!==1 || frame.gpu_fence!==frame.sequence || !source || frame.source_sequence!==source.source_sequence || frame.input_stage!==source.input_stage)errors.push(`Host ${created.pid} input/sequence/GPU mismatch ${frame.sequence}`);
      if(frame.ngx!==((!effects || sourceCaller) && frame.input_stage===0 && !suppressed.has(frame.sequence)) || frame.present!==(frame.input_stage>0))errors.push(`Host ${created.pid} executed the wrong stage ${frame.sequence}`);
      if(!returned.some(row=>row.evaluation===frame.sequence && row.consumed_fence===frame.sequence))errors.push(`Host ${created.pid} lacks consumed return ${frame.sequence}`);
      if(frame.ngx && source) {
        const begin=rows.find(row=>row.event==='evaluate_begin' && row.evaluation===source.source_sequence);
        const createdFeature=rows.findLast(row=>row.event==='create_end' && row.handle===begin?.handle && row.sequence<begin.sequence);
        const creation=rows.findLast(row=>row.event==='parameter_snapshot' && row.phase==='create' && row.sequence<createdFeature?.sequence);
        const evaluation=rows.find(row=>row.event==='parameter_snapshot' && row.phase==='evaluate' && row.evaluation===source.source_sequence);
        const replay=hostRows.find(row=>row.event==='host_parameters' && row.sequence===frame.sequence);
        if(!creation?.from_factory || !evaluation?.from_factory || !replay || replay.creation_id!==creation.id || replay.evaluation_id!==evaluation.id || replay.resets!==evaluation.resets || replay.creation_count!==creation.values.length || replay.evaluation_count!==evaluation.values.length)errors.push(`Host ${created.pid} typed NGX replay mismatch ${frame.sequence}`);
      }
    }
    checkResourceBanks(snapshots,created,hostRows.filter(row=>row.event==='host_resource_bank'),errors);
    if(created.pid===lane?.pid && effects) {
      const plugin=text(prefix+'-ReShade.log');
      const nr=/CreateFeatureInstance end: result=0x00000001/.test(plugin) && /vendor evaluate end: result=0x00000001 threw=false/.test(plugin)
        || /feature 18 created via the signed snippet/.test(plugin) && /inline feature 18 evaluation succeeded/.test(plugin)
        || /CreateFeature\(Reserved18\) succeeded/.test(plugin) && /EvaluateFeature succeeded:.*result=0x00000001/.test(plugin);
      if(!nr)errors.push(`Host ${created.pid} lacks plugin-owned NR evidence`);
    }
    hostLanes.push({pid:created.pid,generation:created.generation,id:created.id,backend:backend?.api_interface,sourceCaller:Boolean(sourceCaller),early:earlyFrames.length,late:lateFrames.length,
      replayedSourceRequests:earlyFrames.filter(row=>row.ngx).length,suppressedSourceRequests:suppressed.size,sceneOwnedRequests:hostRows.filter(row=>row.event==='host_input_ownership').length});
  }
  const selections=rows.filter(row=>row.event==='lane_output_selected');
  if(observed) {
    if(!boundaryOutputs && (contract.comparison_stage!==1 || pairs.some(row=>row.input_stage!==1)))errors.push('Legacy joint comparison differs from its late-only contract');
    const compositions=rows.filter(row=>row.event==='boundary_composition');
    if(boundaryOutputs) {
      if(compositions.length!==pairs.length)errors.push('Actual source-boundary composition evidence is incomplete');
      for(const pair of pairs) {
        const source=sources.get(`${pair.generation}/${pair.evaluation}`);
        const composed=compositions.find(row=>row.generation===pair.generation && row.evaluation===pair.evaluation);
        const carried=composed?.continued_present_sequence && deferred.get(`${pair.generation}/${composed.continued_present_sequence}`);
        if(composed?.continued_present_sequence && (!carried || carried.input_stage!==1 || composed.input_stage!==2 ||
          carried.evaluation>=pair.evaluation || !composed.scene_frame || carried.scene_frame!==composed.scene_frame || carried.target!==composed.target))
          errors.push(`Pair ${pair.generation}/${pair.evaluation} used Present output outside its scene`);
        const prior=snapshots.filter(row=>row.generation===pair.generation && row.evaluation<pair.evaluation);
        const previousLate=prior.findLast(row=>row.input_stage===(split?2:1));
        const early=compositions.findLast(row=>row.generation===pair.generation && row.evaluation<pair.evaluation &&
          (row.input_stage===0 || (split && row.input_stage===1)) && row.evaluation>(previousLate?.evaluation??0));
        if(!composed || composed.input_stage!==source?.input_stage || composed.source_sequence!==source?.source_sequence ||
          composed.display_space!==(source?.input_stage>0 && Boolean(early)) || composed.early_display_sequence!==(source?.input_stage>0?early?.evaluation??0:0) || composed.sequence>=pair.sequence)
          errors.push(`Pair ${pair.generation}/${pair.evaluation} lacks its own source-boundary return/layout identity`);
        if(source?.input_stage===0) {
          const prefixes=rows.filter(row=>row.event==='prefix_submit' && row.evaluation===source.source_sequence && row.sequence<source.sequence);
          const returned=returns.filter(row=>row.evaluation===pair.evaluation);
          const continuation=rows.find(row=>row.event==='expanded_submit' && row.sequence>pair.sequence && row.evaluations?.includes?.(source.source_sequence));
          if(rows.some(row=>row.event==='prefix_submit') && (!prefixes.some(row=>row.capture_inputs) || !rows.some(row=>row.event==='prefix_submit' && row.evaluation===source.source_sequence && !row.capture_inputs && row.sequence>source.sequence && row.sequence<pair.sequence) || !returned.length || !continuation))
            errors.push(`Early source ${source.source_sequence} did not return between native NGX and downstream submission`);
        }
      }
    }
    for(const chosen of selections) {
      const source=sources.get(`${chosen.generation}/${chosen.evaluation}`);
      const current=evidence.get(`${chosen.generation}/${chosen.lane}/${chosen.evaluation}`);
      const priorEarly=snapshots.findLast(row=>row.generation===chosen.generation && row.input_stage===0 && row.evaluation<chosen.evaluation);
      const earlier=priorEarly && evidence.get(`${chosen.generation}/${chosen.lane}/${priorEarly.evaluation}`);
      const composed=compositions.find(row=>row.generation===chosen.generation && row.evaluation===chosen.evaluation);
      const continued=composed?.continued_present_sequence && source?.input_stage===2 && !current?.writes
        ? evidence.get(`${chosen.generation}/${chosen.lane}/${composed.continued_present_sequence}`) : null;
      const usePresent=continued?.input_stage===1 && continued.writes;
      const stage=boundaryOutputs?usePresent?1:source?.input_stage:current?.writes?1:earlier?.writes?0:1;
      const selected=boundaryOutputs?usePresent?continued:current:stage?current:earlier;
      if((!boundaryOutputs && source?.input_stage!==1) || !selected || chosen.input_stage!==stage || chosen.writes!==selected.writes ||
        chosen.source_sequence!==selected.source_sequence || chosen.result_sequence!==selected.sequence ||
        chosen.native_passthrough!==(selected.writes===0) || !chosen.resource || !chosen.width || !chosen.height || !chosen.format)
        errors.push(`Invalid observed selection ${chosen.generation}/${chosen.evaluation}/${chosen.lane}`);
    }
    for(const pair of pairs) {
      const selected=selections.filter(row=>row.generation===pair.generation && row.evaluation===pair.evaluation);
      const expected=pair.pair===0?2:1;
      if(selected.length!==expected || pair.normalized_format!==10)errors.push(`Pair ${pair.generation}/${pair.evaluation} lacks normalized lane selection`);
      const a=pair.pair===0?selected[0]:null,b=selected.at(-1);
      if((a && (a.input_stage!==pair.a_stage || a.source_sequence!==pair.a_source_sequence || a.format!==pair.a_format || a.resource!==pair.a)) ||
        !b || b.input_stage!==pair.b_stage || b.source_sequence!==pair.b_source_sequence || b.format!==pair.b_format || b.resource!==pair.b)
        errors.push(`Pair ${pair.generation}/${pair.evaluation} changed raw provenance`);
    }
    if(evidence.size!==returns.length)errors.push('Submitted output evidence is incomplete');
  }
  const selectionStages={};
  for(const row of selections) {const key=`lane${row.lane}/stage${row.input_stage}/${row.native_passthrough?'native':'processed'}`;selectionStages[key]=(selectionStages[key]??0)+1;}
  return {schemaVersion:1,source:input,passed:errors.length===0,errors,inputInterface:'NGX+ReShade',sourceApi:rows.find(row=>row.event==='late_frame')?.source_api,frames:snapshots.length,sourceNgxCalls,earlyRequired,early:early.length,late:late.length,comparisonStage:contract.comparison_stage,hostLanes,selectionStages,automaticRoutingVerified:observed&&errors.length===0,pixelEquivalenceVerified:false};
}
