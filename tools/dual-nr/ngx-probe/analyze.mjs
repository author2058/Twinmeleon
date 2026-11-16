import fs from 'node:fs';
import path from 'node:path';
const [input, output, expectedOperationOverride] = process.argv.slice(2);
if (!input || !output) throw new Error('Usage: node analyze.mjs observer.jsonl result.json');
if(expectedOperationOverride && !['NR','DLSS'].includes(expectedOperationOverride))throw new Error('Expected operation must be NR or DLSS');
const raw = fs.readFileSync(input);
if (raw.length >= 3 && raw[0] === 0xef && raw[1] === 0xbb && raw[2] === 0xbf) throw new Error('Expected UTF-8 without BOM');
const text = new TextDecoder('utf-8', { fatal: true }).decode(raw);
const rows = text.trimEnd().split('\n').map(line => JSON.parse(line));
const errors = [];
for (let i = 0; i < rows.length; i++) if (rows[i].sequence !== i + 1) errors.push(`Sequence mismatch at row ${i + 1}`);
// Preserve original event order and predicates while avoiding full-log scans
// for every evaluation in long manual acceptance sessions.
const byEvent=new Map(),byEvaluation=new Map(),byListReset=new Map();
const append=(index,key,row)=>{
  if(!index.has(key)) index.set(key,[]);
  index.get(key).push(row);
};
for(const row of rows) {
  append(byEvent,row.event,row);
  if(row.evaluation!==undefined) append(byEvaluation,`${row.event}/${row.evaluation}`,row);
  if(Array.isArray(row.evaluations)) for(const evaluation of row.evaluations)
    append(byEvaluation,`batch/${row.event}/${evaluation}`,row);
  if(row.event==='close' || row.event==='submit')
    append(byListReset,JSON.stringify([row.event,row.list,row.reset]),row);
}
const evaluationRows=(event,evaluation)=>byEvaluation.get(`${event}/${evaluation}`) ?? [];
const evaluationFind=(event,evaluation,predicate=()=>true)=>evaluationRows(event,evaluation).find(row=>row.evaluation===evaluation && predicate(row));
const batchFind=(event,evaluation,predicate)=>(byEvaluation.get(`batch/${event}/${evaluation}`) ?? []).find(row=>row.evaluations.includes(evaluation) && predicate(row));
const listFind=(event,list,reset,predicate)=>(byListReset.get(JSON.stringify([event,list,reset])) ?? []).find(row=>row.list===list && row.reset===reset && predicate(row));
const firstBy=(items,key)=>{
  const index=new Map();
  for(const item of items) if(!index.has(key(item))) index.set(key(item),item);
  return index;
};
const findAfter=(items,sequence,predicate)=>{
  if(sequence===undefined) return undefined;
  let low=0,high=items.length;
  while(low<high) { const middle=(low+high)>>>1; if(items[middle].sequence<=sequence) low=middle+1; else high=middle; }
  for(let i=low;i<items.length;++i) if(predicate(items[i])) return items[i];
};
const checkScenePresent=(hostRows,frames,label)=>{
  const route=hostRows.find(row=>row.event==='host_present_route');
  const presents=hostRows.filter(row=>row.event==='host_scene_present');
  const split=route?.split_boundaries===true;
  const sceneFrames=split?frames.filter(row=>row.input_stage===2):frames;
  if(split) {
    const checkpoints=hostRows.filter(row=>row.event==='host_scene_checkpoint');
    const presentFrames=frames.filter(row=>row.input_stage===1);
    if(checkpoints.length!==presentFrames.length)errors.push(`${label} Present checkpoint count mismatch`);
    for(const frame of presentFrames) {
      const checkpoint=checkpoints.find(row=>row.sequence===frame.sequence);
      const resumed=hostRows.find(row=>row.event==='host_scene_resume' && row.present_sequence===frame.sequence);
      const completed=presents.find(row=>row.present_sequence===frame.sequence);
      if(!checkpoint || checkpoint.boundary!=='present' || checkpoint.effects_started!==false || !completed ||
        (!completed.closing && (!resumed || resumed.fresh_input!==true || resumed.sequence!==frame.sequence+1 || resumed.input_stage!==2 || completed.sequence!==resumed.sequence)))
        errors.push(`${label} Present ${frame.sequence} lacks its single native FX continuation`);
    }
  }
  if(route?.returned_scene===false && presents.length) errors.push(`${label} reported inconsistent scene routing`);
  // Older hosts have neither record. A new scene route must capture every
  // returned result once, before host_evaluate reports GPU completion.
  if(route?.returned_scene || presents.length) {
    if(route && !route.public_pre_gui) errors.push(`${label} scene route lacks its public pre-GUI capability`);
    if(presents.filter(row=>!row.closing).length!==sceneFrames.length) errors.push(`${label} scene Present / return count mismatch`);
    const bySequence=new Map(),positions=new Map(hostRows.map((row,index)=>[row,index]));
    for(const present of presents) append(bySequence,present.sequence,present);
    for(const frame of sceneFrames) {
      const matched=bySequence.get(frame.sequence) ?? [];
      const present=matched[0];
      const returned=split?hostRows.find(row=>row.event==='host_scene_return' && row.sequence===frame.sequence):present;
      if(matched.length!==1 || present.pre_gui_captures!==1 || !present.native_ui_separate || !present.format || !returned
         || (split && (returned.before_gui!==true || !['reshade_finish_effects','reshade_overlay_without_host_effects'].includes(returned.boundary)))
         || positions.get(returned)>positions.get(frame)) errors.push(`${label} frame ${frame.sequence} lacks a single native scene return before GUI`);
    }
  }
};
const checkEffectsProcessing=(hostRows,frames,label,sourceCaller=false,suppressed=new Set())=>{
  if(!hostRows.some(row=>row.event==='host_backend' && row.api_interface==='reshade-effects')) errors.push(`${label} lacks its effects processing declaration`);
  if(!hostRows.some(row=>row.event==='host_present_route' && row.returned_scene && row.public_pre_gui)) errors.push(`${label} lacks a public scene effects route`);
  if(!sourceCaller && hostRows.some(row=>row.event==='host_stage' && /^ngx_(initialize|feature_create|evaluate|parameters_create)$/.test(row.stage))) errors.push(`${label} also performed a direct NGX operation`);
  // Present add-ons can run without any FX techniques. Only an actual effects
  // callback exercises the semantic; older logs still require the old evidence.
  const effectsOccurred=hostRows.some(row=>row.event==='host_scene_present' && row.effects_callbacks!==0);
  const declaredDepth=hostRows.find(row=>row.event==='host_input_contract' && row.depth_available!==undefined)?.depth_available;
  if(effectsOccurred && declaredDepth!==false && !hostRows.some(row=>row.event==='host_semantic_binding' && row.semantic==='DEPTH' && row.resource && row.view && row.width && row.height)) errors.push(`${label} lacks its public depth binding`);
  if(frames.some(row=>row.ngx!==(sourceCaller && row.input_stage===0 && !suppressed.has(row.sequence)))) errors.push(`${label} reported an unverified NGX result in effects mode`);
};
const checkDriverShutdownAdapter=(hostRows,callerAbi,label)=>{
  if(!callerAbi) return;
  if(!hostRows.some(row=>row.event==='host_driver_shutdown_contract' && row.caller_abi===callerAbi && row.driver_abi==='ngx-core-ext-v1')) errors.push(`${label} lacks the declared driver shutdown adapter`);
  const calls=hostRows.filter(row=>row.event==='host_driver_shutdown_adapter');
  if(!calls.length || calls.some(row=>row.result!==1)) errors.push(`${label} did not complete the adapted driver shutdown`);
};
if(rows.some(row=>row.event==='source_contract' && row.input_interface==='NGX+ReShade')) {
  const {analyzeJoint}=await import('./analyze-joint.mjs');
  const result=analyzeJoint(input,rows,errors,{checkScenePresent,checkEffectsProcessing,checkDriverShutdownAdapter});
  fs.writeFileSync(output,JSON.stringify(result,null,2)+'\n',{encoding:'utf8'});
  process.stdout.write(JSON.stringify({passed:result.passed,frames:result.frames,errors})+'\n');
  process.exit(result.passed?0:1);
}
if(rows.some(row=>row.event==='late_frame' || (row.event==='source_contract' && row.input_interface==='ReShade'))) {
  const {analyzeReShade}=await import('./analyze-reshade.mjs');
  const result=analyzeReShade(input,rows,errors,{checkScenePresent,checkEffectsProcessing,checkDriverShutdownAdapter});
  fs.writeFileSync(output,JSON.stringify(result,null,2)+'\n',{encoding:'utf8'});
  process.stdout.write(JSON.stringify({passed:result.passed,frames:result.frames,errors})+'\n');
  process.exit(result.passed?0:1);
}
const begins = rows.filter(row => row.event === 'evaluate_begin');
const complete = rows.find(row => row.event === 'capture_complete');
const start = rows.find(row => row.event === 'start');
const sessionExercise=rows.find(row=>row.event==='session_exercise');
const expectedFrames=start?.manual ? begins.length : start?.snapshot_requested ? complete?.evaluations : start?.capture_evaluations;
const creations = rows.filter(row => row.event === 'create_end' && row.result === 1);
const parameterSnapshots=rows.filter(row=>row.event==='parameter_snapshot');
// Normal runs verify host/feature retirement and process exit independently:
// either the exercise unloaded every helper, or WM_CLOSE stopped them first.
// Missing runtime/DLL callback rows stay visible; their cause is not inferred.
let teardownEvidence={runtimeCallback:rows.some(row=>row.event==='source_close' && !row.method),windowClose:rows.some(row=>row.event==='source_close' && row.method==='WM_CLOSE'),dllCallback:rows.some(row=>row.event==='stop'),emptySessionProcessExit:false,cooperativeProcessExit:false};
if(start?.normal_startup) {
  const exit=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(path.dirname(input),'exit.json'))));
  const lastApplied=rows.findLast(row=>row.event==='session_applied');
  const release=rows.findLast(row=>row.event==='release');
  const starts=rows.filter(row=>row.event==='managed_host_started'),stops=rows.filter(row=>row.event==='managed_host_stopped');
  const completedExit=exit.exited===true && exit.exitCode===0 && exit.forced===false &&
    release?.result===1 && release.sequence>rows.findLast(row=>row.event==='evaluate_end')?.sequence && starts.length===stops.length &&
    starts.every(created=>stops.some(closed=>closed.pid===created.pid && closed.generation===created.generation && closed.exit_code===0 && !closed.forced && closed.sequence<release.sequence));
  teardownEvidence.emptySessionProcessExit=completedExit && !!sessionExercise && lastApplied?.lane_count===0;
  const close=rows.findLast(row=>row.event==='source_close' && row.method==='WM_CLOSE');
  teardownEvidence.cooperativeProcessExit=completedExit && !!close && close.evaluations===begins.length && close.sequence<release.sequence && stops.every(row=>row.sequence<close.sequence);
}
const checkParameters=(hostRows,begin,lane)=>{
  if(!parameterSnapshots.length) return; // Historical logs predate public Set observation.
  const evaluation=evaluationFind('parameter_snapshot',begin.evaluation,row=>row.phase==='evaluate');
  const created=creations.findLast(row=>row.handle===begin.handle && row.sequence<begin.sequence);
  const creation=parameterSnapshots.findLast(row=>row.phase==='create' && row.sequence<created?.sequence);
  const replay=hostRows.find(row=>row.event==='host_parameters' && row.sequence===begin.evaluation);
  if(!creation?.from_factory || !evaluation?.from_factory || !replay || replay.creation_id!==creation.id || replay.evaluation_id!==evaluation.id || replay.resets!==evaluation.resets || replay.creation_count!==creation.values.length || replay.evaluation_count!==evaluation.values.length) errors.push(`Evaluation ${begin.evaluation} lane ${lane} parameter capture / typed replay mismatch`);
};
const sourceApi=rows.find(row=>row.event==='hooks_enabled')?.source_api ?? 'D3D12';
if (!rows.some(row => row.event === 'device' && row.api === (sourceApi==='D3D11'?0xb000:0xc000))) errors.push(`No observed ${sourceApi} device`);
if (!start || (start.manual ? !begins.length || (!rows.some(row=>row.event==='source_close' && row.evaluations===begins.length) && !teardownEvidence.emptySessionProcessExit) : !complete || begins.length!==expectedFrames)) errors.push('Capture did not complete its requested lifecycle');
for (const row of rows.filter(row => row.event === 'observer_error' || row.event === 'capture_failed')) errors.push(JSON.stringify(row));
if (!teardownEvidence.dllCallback && !teardownEvidence.emptySessionProcessExit && !teardownEvidence.cooperativeProcessExit) errors.push('Observer has no normal detach or verified cooperative process exit');
if (start?.warmup_ms) {
  const warmupBegin = rows.find(row => row.event === 'warmup_begin');
  const warmupEnd = rows.find(row => row.event === 'warmup_end');
  if (!warmupBegin || !warmupEnd || warmupEnd.elapsed_ms < start.warmup_ms || warmupEnd.tick_ms - warmupBegin.tick_ms < start.warmup_ms || warmupEnd.sequence >= begins[0]?.sequence) errors.push('Requested warmup did not precede capture');
}
const usesHostOutput=end=>end?.host_output ?? end?.native_evaluation===false;
const observations = begins.map(begin => {
  const end = evaluationFind('evaluate_end',begin.evaluation);
  if (!end || end.result !== 1) errors.push(`Evaluation ${begin.evaluation} did not return NGX success`);
  if (!creations.some(row => row.handle === begin.handle && row.sequence < begin.sequence)) errors.push(`Evaluation ${begin.evaluation} has no successful feature creation evidence`);
  const close = listFind('close',begin.list,begin.reset,row=>row.sequence>begin.sequence);
  const submit = close && listFind('submit',begin.list,begin.reset,row=>row.sequence>close.sequence);
  if(sourceApi==='D3D11') {
    if(!begin.context || begin.context_type!==0) errors.push(`Evaluation ${begin.evaluation} has no immediate D3D11 context evidence`);
  } else if (!begin.list || !close || !submit) errors.push(`Evaluation ${begin.evaluation} has no joined close/submit evidence`);
  let split, expanded, retired;
  let prefix, inputSnapshot, hostReturn;
  const dynamicHost=!!sessionExercise && usesHostOutput(end);
  if(sourceApi==='D3D11' && (dynamicHost || (start?.input_snapshot && !sessionExercise))) {
    prefix=evaluationFind('source11_input_ready',begin.evaluation,row=>row.sequence>begin.sequence);
    inputSnapshot=evaluationFind('input_snapshot',begin.evaluation,row=>row.sequence>prefix?.sequence &&
      (row.source_sequence??row.evaluation)===begin.evaluation && (row.input_stage??0)===0 &&
      (row.ready_fence===undefined || row.ready_fence===prefix.fence));
    retired=evaluationFind('source11_output_complete',begin.evaluation,row=>row.sequence>inputSnapshot?.sequence && row.sequence<end?.sequence && row.completed>=row.fence);
    if(!prefix || !inputSnapshot || !retired)errors.push(`Evaluation ${begin.evaluation} has no complete D3D11/D3D12 GPU handoff`);
    if(dynamicHost || start.host_output) {
      hostReturn=evaluationFind('host_return',begin.evaluation,row=>row.sequence>inputSnapshot?.sequence && row.sequence<retired?.sequence && row.consumed_fence===begin.evaluation);
      if(!hostReturn || !usesHostOutput(end))errors.push(`Evaluation ${begin.evaluation} has no host return before D3D11 writeback completion`);
    }
  } else if (sourceApi!=='D3D11' && (dynamicHost || (start?.split_enabled && !sessionExercise))) {
    const routed = evaluationFind('route_state',begin.evaluation);
    split = evaluationFind('split',begin.evaluation,row=>row.list===begin.list && row.sequence>begin.sequence && row.sequence<end?.sequence);
    expanded = split && batchFind('expanded_submit',begin.evaluation,row=>row.queue===submit?.queue && row.sequence>submit?.sequence && row.submitted_lists===row.original_lists+row.segments);
    retired = expanded && batchFind('retired',begin.evaluation,row=>row.queue===expanded.queue && row.fence_value===expanded.fence_value && row.sequence>expanded.sequence);
    if (!routed?.table_still_routed || !split || !expanded || !retired) errors.push(`Evaluation ${begin.evaluation} has no complete split/expanded submit/GPU retirement chain`);
    if(dynamicHost || start.separate_submit) {
      prefix=evaluationFind('prefix_submit',begin.evaluation,row=>row.queue===submit?.queue && row.sequence>submit?.sequence && row.sequence<expanded?.sequence);
      if(!prefix || prefix.fence_value>=expanded?.fence_value) errors.push(`Evaluation ${begin.evaluation} has no independently signaled prefix`);
    }
    if(dynamicHost || start.input_snapshot) {
      inputSnapshot=evaluationFind('input_snapshot',begin.evaluation,row=>row.ready_fence===begin.evaluation && row.sequence>prefix?.sequence && row.sequence<expanded?.sequence);
      if(!inputSnapshot) errors.push(`Evaluation ${begin.evaluation} has no GPU input snapshot publication`);
    }
    if(dynamicHost || start.host_output) {
      hostReturn=evaluationFind('host_return',begin.evaluation,row=>row.consumed_fence===begin.evaluation && row.sequence>inputSnapshot?.sequence && row.sequence<expanded?.sequence);
      if(!hostReturn || !usesHostOutput(end)) errors.push(`Evaluation ${begin.evaluation} did not replace source evaluation and consume host output before continuation`);
    }
  }
  if(end?.host_output!==undefined) {
    const native=evaluationRows('native_evaluate',begin.evaluation);
    if(native.length!==1 || native[0].result!==1 || end.native_evaluation!==true)errors.push(`Evaluation ${begin.evaluation} has no exactly-once successful native NGX call`);
    const pair=evaluationFind('frame_pair',begin.evaluation);
    if(usesHostOutput(end)) {
      if(sourceApi==='D3D11') {
        const nativeReady=evaluationFind('source11_native_ready',begin.evaluation);
        if(!(inputSnapshot?.sequence<native[0]?.sequence && native[0]?.sequence<nativeReady?.sequence && nativeReady?.sequence<hostReturn?.sequence && prefix?.fence<nativeReady?.fence && nativeReady?.fence<retired?.fence))errors.push(`Evaluation ${begin.evaluation} lacks input/native/output ordering`);
      } else {
        const nativePrefix=evaluationFind('prefix_submit',begin.evaluation,row=>row.capture_inputs===false);
        if(!(inputSnapshot?.sequence<nativePrefix?.sequence && nativePrefix?.sequence<hostReturn?.sequence))errors.push(`Evaluation ${begin.evaluation} lacks native GPU submission before host writeback`);
      }
      if(pair?.pair!==0) {
        const original=evaluationFind('native_output_snapshot',begin.evaluation);
        if(!original || original.resource!==pair?.a || original.width!==begin.parameters?.Output?.width || original.height!==begin.parameters?.Output?.height || !(inputSnapshot?.sequence<original.sequence && original.sequence<pair.sequence && pair.sequence<hostReturn?.sequence))errors.push(`Evaluation ${begin.evaluation} did not compose the saved native Output`);
        if(sourceApi==='D3D12' && original?.original_target!==Number(begin.parameters?.Output?.pointer))errors.push(`Evaluation ${begin.evaluation} native snapshot is not the game's Output`);
      }
    }
  }
  for (const name of ['Color', 'Depth', 'MotionVectors', 'Output']) {
    const resource = begin.parameters?.[name];
    if (!resource || resource.result !== 1 || !resource.id || !resource.width || !resource.height) errors.push(`Evaluation ${begin.evaluation} missing ${name}`);
  }
  for (const name of ['Width', 'Height', 'OutWidth', 'OutHeight', 'DLSS.Feature.Create.Flags', 'Reset', 'Jitter.Offset.X', 'Jitter.Offset.Y', 'MV.Scale.X', 'MV.Scale.Y']) {
    if (begin.parameters?.[name]?.result !== 1) errors.push(`Evaluation ${begin.evaluation} missing public parameter ${name}`);
  }
  return { evaluation: begin.evaluation, list: begin.list, reset: begin.reset, beginSequence: begin.sequence,
    endSequence: end?.sequence, closeSequence: close?.sequence, submitSequence: submit?.sequence,
    queue: submit?.queue, splitSequence: split?.sequence, expandedSequence: expanded?.sequence,
    retiredSequence: retired?.sequence, fenceValue: expanded?.fence_value, prefixSequence:prefix?.sequence,
    inputSnapshotSequence:inputSnapshot?.sequence, hostReturnSequence:hostReturn?.sequence, parameters: begin.parameters };
});
const observationsByEvaluation=firstBy(observations,row=>row.evaluation);
const snapshot = rows.find(row => row.event === 'snapshot');
if (start?.snapshot_requested && (!snapshot || !snapshot.width || !snapshot.height || snapshot.quality !== 90 || snapshot.color_space !== 1 || (!start.normal_startup && snapshot.evaluation < start.capture_evaluations) || !fs.existsSync(snapshot.path))) errors.push('Requested SDR JPG snapshot is missing or incomplete');
if (start?.snapshot_requested && start.snapshot_after_ms !== undefined && snapshot?.tick_ms-start.capture_start_tick<start.snapshot_after_ms) errors.push('Snapshot preceded its requested capture time');
if (start?.warmup_ms===0 && start.host_output) {
  const bridge=rows.find(row=>row.event==='bridge_created');
  const firstInput=rows.find(row=>row.event==='input_snapshot');
  if(begins[0]?.evaluation!==1 || !bridge || firstInput?.evaluation!==1 || bridge.sequence>=firstInput.sequence || rows.some(row=>row.event==='warmup_begin')) errors.push('Immediate host entry did not start at the first evaluation');
}
const presents=rows.filter(row=>row.event==='finish_present');
const cadence=frames=>{
  if(frames.length<2) return null;
  const seconds=(frames.at(-1).qpc-frames[0].qpc)/start.qpc_frequency;
  return {frames:frames.length,intervals:frames.length-1,seconds,fps:(frames.length-1)/seconds,firstEvaluation:frames[0].evaluation,lastEvaluation:frames.at(-1).evaluation};
};
let presentation=null;
if(start?.qpc_frequency) {
  const nr=presents.filter(row=>row.evaluation>0 && row.evaluation<=expectedFrames && row.returned_evaluation===row.evaluation);
  const swapchain=nr[0]?.swapchain;
  if(new Set(nr.map(row=>row.swapchain)).size>1) errors.push('Host-output cadence spans multiple swapchains');
  const native=presents.filter(row=>row.evaluation===0 && row.source_calls>0 && (!swapchain || row.swapchain===swapchain));
  const lastNative=native.at(-1);
  if(start.host_output) for(const begin of begins) {
    const returned=evaluationFind('host_return',begin.evaluation);
    const presented=findAfter(nr,returned?.sequence,row=>row.evaluation>=begin.evaluation);
    if(!presented) errors.push(`Evaluation ${begin.evaluation} has no post-return final Present callback`);
  }
  if(start.host_output && snapshot && ((!start.normal_startup && snapshot.evaluation!==expectedFrames) || !nr.some(row=>row.evaluation===snapshot.evaluation && row.sequence>snapshot.sequence))) errors.push('Snapshot has no matching final Present after NR output');
  presentation={source:'ReShade API20 finish_present; no HRESULT or physical scanout measurement',
    swapchain,nativeLastTwoSeconds:cadence(native.filter(row=>row.qpc>=lastNative.qpc-2*start.qpc_frequency)),
    hostOutputWithoutFinalScreenshot:cadence(nr.filter(row=>!snapshot || row.evaluation!==snapshot.evaluation)),
    hostOutputAll:cadence(nr),firstHostFrameGapMs:lastNative && nr.length?(nr[0].qpc-lastNative.qpc)*1000/start.qpc_frequency:null,
    nrEvaluationsPresented:[...new Set(nr.map(row=>row.evaluation))]};
}
const gpuComplete = !!start?.split_enabled && observations.length === expectedFrames && observations.every(row => row.retiredSequence);
let hostMode='None',hostFrames=[],providerStdout=[],nrEvidence=null,hostLanes=[];
let normalWindowVisible=false;
if(start?.normal_startup) {
  const directory=path.dirname(input);
  const session=JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,'session.json'))));
  normalWindowVisible=session.windowVisible===true;
  if(!session.normalStartup || session.bootstrapEnvironmentVariables!==false) errors.push('Normal startup fixture still depends on diagnostic bootstrap');
  const selected=rows.find(row=>row.event==='session_selected');
  const started=rows.filter(row=>row.event==='managed_host_started'),stopped=rows.filter(row=>row.event==='managed_host_stopped');
  if(!sessionExercise && (selected?.lane_count!==session.lanes.length || started.length!==session.lanes.length || stopped.length!==session.lanes.length)) errors.push('Saved session does not match managed host lifecycle');
  for(const lane of session.lanes) {
    const created=started.find(row=>row.lane===lane.lane),closed=stopped.find(row=>row.lane===lane.lane);
    if(created?.pid!==lane.pid || created?.id!==lane.id || closed?.exit_code!==0 || closed?.forced) errors.push(`Managed lane ${lane.lane} identity or normal exit mismatch`);
    if(lane.apiInterface && created?.api_interface!==lane.apiInterface) errors.push(`Managed lane ${lane.lane} selected an undeclared API interface`);
    if(created && created.sequence>=rows.find(row=>row.event==='input_snapshot')?.sequence) errors.push(`Managed lane ${lane.lane} started after input publication`);
  }
}
if(start?.host_output) {
  const directory=path.dirname(input);
  const readJson=file=>JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,file))));
  const session=readJson('session.json'); hostMode=session.hostMode;
  const expectedOperation=expectedOperationOverride??session.expectedOperation??'NR';
  const lanes=session.lanes ?? [{lane:0,prefix:'host',pid:session.helperPid}];
  for(const lane of lanes) {
  if(!fs.existsSync(path.join(directory,lane.prefix+'-exit.json'))) { errors.push(`Host lane ${lane.lane} did not start or lacks an exit record; inspect the preceding source errors`); continue; }
  const exit=readJson(lane.prefix+'-exit.json');
  const hostText=new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,lane.prefix+'.stdout.jsonl')));
  // The provider also writes timestamped startup messages to this inherited stdout.
  // Keep those as evidence; malformed owned JSON and unclassified text still fail.
  const hostRows=[];
  for(const line of hostText.trimEnd().split('\n')) {
    if(line.startsWith('{')) hostRows.push(JSON.parse(line));
    else if(/^\[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d+\] \[(?:info|debug|warning|error)\] /.test(line)) providerStdout.push(line.replace(/\r$/, ''));
    else errors.push(`Unclassified host stdout: ${line}`);
  }
  const laneFrames=hostRows.filter(row=>row.event==='host_evaluate');
  const effects=lane.apiInterface==='reshade-effects';
  if(effects) checkEffectsProcessing(hostRows,laneFrames,`Host lane ${lane.lane}`);
  checkDriverShutdownAdapter(hostRows,lane.driverShutdownAbi,`Host lane ${lane.lane}`);
  checkScenePresent(hostRows,laneFrames,`Host lane ${lane.lane}`);
  const environment=hostRows.find(row=>row.hostEnvironment===true);
  const samePath=(a,b)=>typeof a==='string' && typeof b==='string' && path.resolve(a).toLowerCase()===path.resolve(b).toLowerCase();
  if(environment) {
    if(!samePath(environment.exe,lane.helperExe) || !samePath(environment.workingDirectory,lane.runtimeDirectory || path.dirname(lane.helperExe))) errors.push(`Host lane ${lane.lane} environment identity mismatch`);
    if(lane.provider && !environment.modules.some(module=>samePath(module,lane.provider))) errors.push(`Host lane ${lane.lane} did not load its selected device provider`);
    if(lane.nativeNgxRuntime && !environment.modules.some(module=>samePath(module,lane.nativeNgxRuntime))) errors.push(`Host lane ${lane.lane} did not load its selected NGX runtime`);
    if(lane.nativeNgxRuntime && !samePath(lane.provider,path.join(lane.runtimeDirectory,'dxgi.dll')) && environment.modules.some(module=>samePath(module,path.join(lane.runtimeDirectory,'dxgi.dll')))) errors.push(`Host lane ${lane.lane} also loaded the package-local ReShade proxy`);
  } else if(lane.reshadeBasePath) errors.push(`Host lane ${lane.lane} has no explicit-loading environment evidence`);
  const laneFramesByEvaluation=firstBy(laneFrames,row=>row.sequence);
  hostFrames.push(...laneFrames.map(row=>({...row,lane:lane.lane})));
  let laneNr=null;
  if(hostMode==='NGX') {
    const native=effects || (lane.apiInterface?lane.apiInterface==='ngx-driver':!!lane.nativeNgxRuntime); // Historical logs lack the interface field.
    const file=lane.prefix+(native?'-ReShade.log':'-OptiScaler.log');
    const pluginText=new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,file)));
    const expression=native?/DLSS-NR direct: CreateFeatureInstance end:|RenoDX DLSS NR vendor evaluate end:|feature 18 created via the signed snippet|inline feature 18 evaluation succeeded|DLSS-NR direct: CreateFeature\(Reserved18\) succeeded|DLSS-NR direct: EvaluateFeature succeeded|NGX core shutdown returned/:/DLSS-NR: feature created|DLSS-NR model passes:|DLSS-NR composition:/;
    laneNr={source:file,lines:pluginText.split('\n').filter(line=>expression.test(line)).map(line=>line.replace(/\r$/, ''))};
    if(native) {
      const direct=laneNr.lines.some(line=>/CreateFeatureInstance end: result=0x00000001/.test(line))
        && laneNr.lines.some(line=>/vendor evaluate end: result=0x00000001 threw=false/.test(line));
      const inline=laneNr.lines.some(line=>/feature 18 created via the signed snippet/.test(line))
        && laneNr.lines.some(line=>/inline feature 18 evaluation succeeded/.test(line));
      const reserved18=laneNr.lines.some(line=>/CreateFeature\(Reserved18\) succeeded/.test(line))
        && laneNr.lines.some(line=>/EvaluateFeature succeeded:.*result=0x00000001/.test(line));
      laneNr.executionObserved=hostRows.some(row=>row.event==='host_backend' && (effects?row.api_interface==='reshade-effects':row.native_ngx===true)) && (direct || inline || reserved18);
      if(laneNr.lines.some(line=>/result=0x(?!00000001)[0-9a-f]+|threw=true/i.test(line))) errors.push(`Native NGX lane ${lane.lane} recorded a failed NR vendor operation`);
      if(laneNr.lines.some(line=>/NGX core shutdown returned 0x(?!00000001)[0-9a-f]+/i.test(line))) errors.push(`Native NGX lane ${lane.lane} recorded a failed NGX core shutdown`);
    } else laneNr.executionObserved=['DLSS-NR: feature created','DLSS-NR model passes:','DLSS-NR composition:'].every(marker=>laneNr.lines.some(line=>line.includes(marker)));
    laneNr.expectedOperation=expectedOperation;
    if(expectedOperation==='DLSS') {
      laneNr.dlssObserved=rows.some(row=>row.event==='create_begin' && row.feature===1) &&
        hostRows.some(row=>row.event==='host_stage' && row.stage==='ngx_feature_create') && laneFrames.length>0 && laneFrames.every(row=>row.result===1 && row.ngx);
      if(!laneNr.dlssObserved)errors.push(`NGX lane ${lane.lane} has no successful DLSS feature/evaluation evidence`);
    } else if(!laneNr.executionObserved) errors.push(native?`Native NGX lane ${lane.lane} has no successful NR creation/vendor evidence`:`NGX lane ${lane.lane} has no joined NR creation/pass/composition evidence`);
    if(lane.lane===0) nrEvidence=laneNr;
  }
  if(exit.forced || exit.exitCode!==0 || laneFrames.length!==expectedFrames || !hostRows.some(row=>row.event==='host_shutdown' && row.normal && row.frames===expectedFrames)) errors.push(`Host lane ${lane.lane} did not complete its normal lifecycle`);
  for(const begin of begins) {
    if(hostMode==='NGX' && !effects) checkParameters(hostRows,begin,lane.lane);
    const host=laneFramesByEvaluation.get(begin.evaluation);
    const returned=evaluationFind('host_return',begin.evaluation,row=>(row.lane??0)===lane.lane);
    const observation=observationsByEvaluation.get(begin.evaluation);
    if(!host || host.result!==1 || host.gpu_fence!==begin.evaluation || host.scene_loaded!==false || host.ngx!==(hostMode==='NGX' && !effects) || returned?.host_pid!==lane.pid || returned?.sequence>=observation?.expandedSequence || returned?.consumed_fence!==begin.evaluation) errors.push(`Evaluation ${begin.evaluation} lane ${lane.lane} has no matching independent host GPU result`);
  }
  hostLanes.push({lane:lane.lane,pid:lane.pid,frames:laneFrames.length,exit,nrEvidence:laneNr,...(environment?{environment}:{})});
  }
  if(lanes.length===2) for(const begin of begins) {
    const pair=evaluationFind('frame_pair',begin.evaluation);
    if(!pair?.a || !pair?.b || pair.a===pair.b) errors.push(`Evaluation ${begin.evaluation} has no distinct same-frame FramePair`);
  }
  if(session.nativeUi) {
    if(session.normalStartup && !sessionExercise && rows.some(row=>row.event==='diagnostic_menu_key')) errors.push('Normal startup injected a diagnostic menu key');
    if(session.openMenus) for(const lane of lanes) {
      const key=rows.find(row=>row.event==='diagnostic_menu_key' && row.lane===lane.lane);
      if(key?.key!==session.menuKeys?.[lane.lane]) errors.push(`Lane ${lane.lane} did not use its explicit menu fixture key`);
    }
    const ui=rows.filter(row=>row.event==='native_ui');
    const uiDraws=rows.filter(row=>row.event==='native_ui_draw');
    const firstCaches=lanes.map(lane=>rows.find(row=>row.event==='native_ui_lane_ready' && row.lane===lane.lane && row.gpu_copy_completed));
    const cacheReadySequence=firstCaches.every(Boolean)?Math.max(...firstCaches.map(row=>row.sequence)):0;
    const expectedUiMask=lanes.reduce((mask,lane)=>mask|(1<<lane.lane),0);
    for(const present of presents.filter(row=>row.returned_evaluation>0 && row.returned_evaluation<=expectedFrames && row.sequence< (complete?.sequence??Infinity) && (!uiDraws.length || row.sequence>cacheReadySequence))) {
      const drawn=uiDraws.length?uiDraws.some(row=>row.game_frame===present.game_frame && row.evaluation===present.returned_evaluation && row.cache_completed && (row.lanes&expectedUiMask)===expectedUiMask && row.sequence<present.sequence):evaluationRows('native_ui',present.returned_evaluation).some(row=>row.evaluation===present.returned_evaluation && row.sequence<present.sequence);
      if(!drawn)errors.push(`Present of evaluation ${present.returned_evaluation} has no final native UI transport`);
    }
    const productLog=path.join(directory,'ReShade.log');
    const productPanelDrawn=fs.existsSync(productLog) && new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(productLog)).includes('Unified product panel drawn.');
    if(!rows.some(row=>row.event==='display_panel') && !productPanelDrawn) errors.push('Twinmeleon panel did not draw');
    if(session.openMenus && !ui.some(row=>row.a_open && row.b_open)) errors.push('Automatic menu fixture did not observe both native drawing regions');
    if(session.snapshot && !snapshot?.gui_included) errors.push('Native UI screenshot did not include final GUI');
  }
  if(session.exerciseDisplay) {
    for(const [pair,mode,wipe] of [[0,1,0.5],[0,0,0.5],[0,2,0],[0,2,1],[0,2,0.5],[1,2,0.5],[2,2,0.5]])
      if(!rows.some(row=>row.event==='frame_pair' && row.pair===pair && row.mode===mode && row.wipe===wipe)) errors.push(`Missing exercised comparison pair=${pair} mode=${mode} wipe=${wipe}`);
  }
}
let runtimeSessions=null;
if(sessionExercise) {
  const directory=path.dirname(input);
  const readText=file=>new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,file)));
  const session=JSON.parse(readText('session.json'));
  const expectedSlots=readText('session-exercise.ini').split('\n').filter(line=>/^step\d+=/.test(line)).map(line=>line.trimEnd().split('=')[1].split(','));
  const expected=expectedSlots.map(slots=>slots.filter(Boolean));
  const applied=rows.filter(row=>row.event==='session_applied');
  const stages=rows.filter(row=>row.event==='session_exercise_stage');
  const starts=rows.filter(row=>row.event==='managed_host_started'),stops=rows.filter(row=>row.event==='managed_host_stopped');
  const samePath=(a,b)=>typeof a==='string' && typeof b==='string' && path.resolve(a).toLowerCase()===path.resolve(b).toLowerCase();
  if(!session.exerciseSession || !session.windowVisible || session.lanes.length || applied.length!==expected.length || stages.length!==expected.length+1 || !rows.some(row=>row.event==='session_exercise_complete')) errors.push('Runtime selection exercise did not complete from the visible zero-host entry');
  for(let i=0;i<expected.length;++i) {
    const change=applied[i];
    if(change?.generation!==i+1 || JSON.stringify(change?.ids)!==JSON.stringify(expected[i]) || !change?.old_output_cleared || !change?.input_detached) errors.push(`Selection ${i+1} was not applied with the expected IDs and retirement`);
    if((change?.laneA!==undefined || (!expectedSlots[i][0] && expectedSlots[i][1])) && JSON.stringify([change?.laneA,change?.laneB])!==JSON.stringify(expectedSlots[i]))errors.push(`Selection ${i+1} changed logical A/B assignment`);
  }
  for(const begin of begins) {
    const change=applied.findLast(row=>row.sequence<begin.sequence);
    const laneCount=change?.lane_count ?? 0;
    const end=evaluationFind('evaluate_end',begin.evaluation);
    const returns=evaluationRows('host_return',begin.evaluation);
    if((laneCount===0 && (end?.native_evaluation!==true || returns.length || evaluationFind('split',begin.evaluation)))
      || (laneCount>0 && (!usesHostOutput(end) || returns.length!==laneCount))) errors.push(`Evaluation ${begin.evaluation} does not match the active runtime lane count`);
  }
  if(sessionExercise.save_selection) {
    const saves=rows.filter(row=>row.event==='session_saved');
    if(saves.length!==applied.length || saves.some((row,i)=>!row.after_apply || row.sequence<=applied[i].sequence || (applied[i+1] && row.sequence>=applied[i+1].sequence)))errors.push('User selection was not saved after each applied change');
    const savedFields=Object.fromEntries(readText('Twinmeleon.ini').trimEnd().split('\n').filter(line=>line.includes('=')).map(line=>{const split=line.indexOf('=');return [line.slice(0,split),line.slice(split+1).replace(/\r$/,'')];}));
    const savedSlots=[savedFields.laneA,savedFields.laneB];
    if(JSON.stringify(savedSlots)!==JSON.stringify(expectedSlots.at(-1)) || !samePath(savedFields.workspace,rows.find(row=>row.event==='session_selected')?.workspace))errors.push('Persisted A/B selection does not match the last applied choice');
  }
  const generations=[];
  for(const stage of stages) {
    const generation=stage.generation;
    const frameBegins=begins.filter(row=>row.evaluation>=stage.first_evaluation && row.evaluation<=stage.last_evaluation);
    const delegated=frameBegins.filter(row=>usesHostOutput(evaluationFind('evaluate_end',row.evaluation)));
    const laneStarts=starts.filter(row=>row.generation===generation);
    const change=applied.find(row=>row.generation===generation);
    if(stage.lane_count===1 && change?.laneA!==undefined) {
      const logicalSlot=change.laneA?0:1;
      if(delegated.some(begin=>evaluationFind('frame_pair',begin.evaluation)?.pair!==logicalSlot+1))errors.push(`Single lane generation ${generation} compared the wrong logical slot`);
      if(!rows.some(row=>row.event==='native_ui_badge' && row.generation===generation && row.lane===0 && row.slot===logicalSlot))errors.push(`Single lane generation ${generation} used the wrong native panel badge`);
    }
    if(stage.lane_count===0 && (delegated.length || laneStarts.length || rows.some(row=>row.event==='finish_present' && row.evaluation>=stage.first_evaluation && row.evaluation<=stage.last_evaluation && row.returned_evaluation!==0))) errors.push(`Zero-host generation ${generation} retained output or a host`);
    if(stage.lane_count && (!delegated.length || laneStarts.length!==stage.lane_count || !stage.a_open || (stage.lane_count===2 && !stage.b_open))) errors.push(`Generation ${generation} has no complete output / native menus`);
    for(const created of laneStarts) {
      const entry=session.exerciseEnvironments.find(item=>item.id===created.id);
      const closed=stops.find(row=>row.generation===generation && row.lane===created.lane && row.pid===created.pid);
      if(!entry || !closed || closed.exit_code!==0 || closed.forced) errors.push(`Generation ${generation} lane ${created.lane} did not retire normally`);
      const prefix=created.lane?'host-b':'host';
      const hostRows=[];
      for(const line of readText(path.join(`generation-${generation}`,`${prefix}.stdout.jsonl`)).trimEnd().split('\n')) {
        if(line.startsWith('{')) hostRows.push(JSON.parse(line));
        else if(/^\[\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d+\] \[(?:info|debug|warning|error)\] /.test(line)) providerStdout.push(line.replace(/\r$/, ''));
        else errors.push(`Unclassified generation ${generation} host stdout: ${line}`);
      }
      const hostFrames=hostRows.filter(row=>row.event==='host_evaluate');
      const effects=entry?.apiInterface==='reshade-effects';
      if(effects) checkEffectsProcessing(hostRows,hostFrames,`Generation ${generation} lane ${created.lane}`);
      checkDriverShutdownAdapter(hostRows,entry?.driverShutdownAbi,`Generation ${generation} lane ${created.lane}`);
      checkScenePresent(hostRows,hostFrames,`Generation ${generation} lane ${created.lane}`);
      if(entry?.apiInterface && (created.api_interface!==entry.apiInterface || !hostRows.some(row=>row.event==='host_backend' && row.api_interface===entry.apiInterface))) errors.push(`Generation ${generation} lane ${created.lane} API interface differs from its description`);
      // Runtime-created diagnostics precede providers that load their model
      // lazily. Keep the original identity check at the completed evaluation.
      const environment=hostRows.find(row=>row.hostEnvironment===true && (effects?row.phase==='before_runtime_destroy':row.phase!=='runtime_created'));
      const shutdown=hostRows.find(row=>row.event==='host_shutdown');
      if(!samePath(environment?.exe,entry?.helperExe) || !samePath(environment?.workingDirectory,entry?.workingDirectory) || !environment?.modules.some(module=>samePath(module,entry?.deviceProxy)) || !environment?.modules.some(module=>samePath(module,path.join(entry.packageDirectory,'nvngx_dlssnr.dll')))) errors.push(`Generation ${generation} lane ${created.lane} selected provider / NR model identity mismatch`);
      if(!shutdown?.normal || shutdown.generation!==generation || shutdown.frames!==hostFrames.length) errors.push(`Generation ${generation} lane ${created.lane} shutdown count mismatch`);
      for(const begin of delegated) {
        if(!effects) checkParameters(hostRows,begin,created.lane);
        const host=hostFrames.find(row=>row.sequence===begin.evaluation);
        const returned=evaluationFind('host_return',begin.evaluation,row=>row.lane===created.lane);
        if(host?.result!==1 || host.gpu_fence!==begin.evaluation || host.ngx!==!effects || host.scene_loaded!==false || returned?.host_pid!==created.pid) errors.push(`Generation ${generation} frame ${begin.evaluation} lane ${created.lane} lacks real GPU return`);
        const presented=findAfter(presents,returned?.sequence,row=>row.returned_evaluation>=begin.evaluation);
        if(!presented) errors.push(`Generation ${generation} frame ${begin.evaluation} lacks final Present`);
      }
    }
    for(const begin of delegated) {
      if(stage.lane_count===2 && !evaluationFind('frame_pair',begin.evaluation,row=>row.a && row.b && row.a!==row.b)) errors.push(`Generation ${generation} frame ${begin.evaluation} lacks a distinct FramePair`);
      if(!evaluationFind('native_ui',begin.evaluation) && presents.some(row=>row.returned_evaluation===begin.evaluation)) errors.push(`Generation ${generation} presented frame ${begin.evaluation} lacks native UI`);
    }
    generations.push({generation,lanes:stage.lane_count,native:frameBegins.length-delegated.length,delegated:delegated.length,aOpen:stage.a_open,bOpen:stage.b_open,pids:laneStarts.map(row=>row.pid)});
  }
  if(starts.length!==stops.length) errors.push('Runtime host starts/stops are not paired');
  runtimeSessions={generations,applied:applied.map(row=>({generation:row.generation,ids:row.ids})),started:starts.length,stopped:stops.length,softwareFixture:true};
}
const delegatedEvaluations=observations.filter(row=>usesHostOutput(evaluationFind('evaluate_end',row.evaluation)));
const hostOutputImplemented=delegatedEvaluations.length>0 && delegatedEvaluations.every(row=>row.hostReturnSequence);
const finalDividers=byEvent.get('final_divider_settings') ?? [];
for(const divider of finalDividers) {
  const pair=evaluationFind('frame_pair',divider.evaluation);
  const returned=evaluationFind('evaluate_end',divider.evaluation);
  if(!pair || pair.mode!==2 || pair.wipe!==divider.wipe || divider.wipe<=0 || divider.wipe>=1 || returned?.sequence>=divider.sequence || !findAfter(presents,divider.sequence,row=>row.returned_evaluation===divider.evaluation))
    errors.push(`Final divider ${divider.evaluation} differs from the completed composition / Present`);
}
const dividerExercise=finalDividers.length && JSON.parse(new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(path.dirname(input),'session.json')))).exerciseDisplay;
if(dividerExercise) {
  for(const wipe of [0.25,0.75]) if(!finalDividers.some(row=>row.wipe===wipe)) errors.push(`Final divider did not follow exercised split ${wipe}`);
  if(finalDividers.some(row=>row.evaluation===11)) errors.push('Disabled divider was drawn');
}
const result = { schemaVersion: 1, recordedAt:new Intl.DateTimeFormat('sv-SE',{timeZone:'Asia/Taipei',year:'numeric',month:'2-digit',day:'2-digit',hour:'2-digit',minute:'2-digit',hour12:false}).format(new Date()),timezone:'Asia/Taipei',source: input,sourceApi,teardownEvidence, passed: errors.length === 0, errors,
  finalDividerFrames:finalDividers.length,
  runtimeSessions,
  observations, create: rows.filter(row => row.event === 'create_begin' || row.event === 'create_end'),
  eventCounts: Object.fromEntries([...byEvent].map(([event,items])=>[event,items.length])),
  windowVisible: start?.normal_startup ? normalWindowVisible : complete?.window_visible === 1,
  boundaries: sourceApi==='D3D11' ? hostOutputImplemented ? 'D3D11 GPU copy/Signal/Flush -> same-adapter D3D12 Wait and shared host session -> D3D11 Wait/copy -> writeback completion fence -> native continuation' : 'D3D11 immediate-context public NGX call; no host-output proof' : hostOutputImplemented ? 'Original queue prefix -> shared GPU input ready -> native NGX -> independent host GPU completion -> original output copy and consumed fence -> game continuation and retirement' : gpuComplete ? 'Native NGX prefix/continuation -> private retirement fence completed; no host output' : 'CPU NGX call -> command-list close -> queue submit; no completed GPU split proof',
  nativeGpuSegmentsCompleted: sourceApi==='D3D12' && gpuComplete && begins.every(row=>evaluationFind('evaluate_end',row.evaluation)?.native_evaluation===true), segmentedGpuWorkCompleted:sourceApi==='D3D12' && gpuComplete,interopGpuWorkCompleted:sourceApi==='D3D11' && gpuComplete, snapshot, hostMode, hostFrames, providerStdout, nrEvidence,hostLanes,
  delegatedGpuWorkCompleted:delegatedEvaluations.length>0 && delegatedEvaluations.every(row=>row.retiredSequence),
  originalEvaluationPreserved: begins.every(row=>evaluationFind('evaluate_end',row.evaluation)?.native_evaluation===true), pixelEquivalenceVerified: false, presentation,
  hostOutputImplemented };
fs.writeFileSync(output, JSON.stringify(result, null, 2) + '\n', { encoding: 'utf8' });
process.stdout.write(JSON.stringify({ passed: result.passed, evaluations: begins.length, windowVisible: result.windowVisible, eventCounts: result.eventCounts, errors }) + '\n');
if (!result.passed) process.exitCode = 1;
