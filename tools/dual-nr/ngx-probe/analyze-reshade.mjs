import fs from 'node:fs';
import path from 'node:path';

// The existing probe's late-source branch. Shared host/scene/ownership checks
// remain in analyze.mjs; no NGX call is required of the game in this contract.
export function analyzeReShade(input,rows,errors,checks) {
  const directory=path.dirname(input);
  const text=file=>new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,file)));
  const json=file=>JSON.parse(text(file));
  const session=json('session.json'),exit=json('exit.json');
  const exercise=rows.find(row=>row.event==='session_exercise');
  const frames=rows.filter(row=>row.event==='late_frame');
  if(!frames.length)errors.push('No real game ReShade source frame');
  if(!session.normalStartup || session.bootstrapEnvironmentVariables!==false || session.windowVisible!==true)errors.push('Late source lacks a normal visible startup');
  if(exit.exitCode!==0 || exit.forced || !rows.some(row=>row.event==='source_close'))errors.push('Game did not close normally');
  for(const row of rows)if(row.event==='observer_error' || row.event==='host_session_failed')errors.push(JSON.stringify(row));
  const sourceContracts=rows.filter(row=>row.event==='source_contract');
  if(sourceContracts.some(row=>row.input_interface==='ReShade' && row.source_ngx_required!==false))errors.push('Late source still requires game NGX');
  const returns=rows.filter(row=>row.event==='host_return');
  const hostLanes=[];
  for(const created of rows.filter(row=>row.event==='managed_host_started')) {
    const closed=rows.find(row=>row.event==='managed_host_stopped' && row.generation===created.generation && row.lane===created.lane);
    if(closed?.exit_code!==0 || closed?.forced)errors.push(`Host ${created.pid} did not close normally`);
    const lane=session.lanes.find(row=>row.id===created.id && row.lane===created.lane) ?? session.exerciseEnvironments?.find(row=>row.id===created.id);
    if(!lane || lane.apiInterface!=='reshade-effects')errors.push(`Host ${created.pid} has no declared effects environment`);
    const subdirectory=created.generation?`generation-${created.generation}/`:'';
    const prefix=created.lane?'host-b':'host';
    const file=subdirectory+prefix+'.stdout.jsonl';
    const hostRows=[];
    for(const line of text(file).trimEnd().split('\n')) {
      if(line.startsWith('{'))hostRows.push(JSON.parse(line));
      else if(!/^\[\d{4}-\d{2}-\d{2} /.test(line))errors.push(`Unclassified host stdout: ${line}`);
    }
    const hostFrames=hostRows.filter(row=>row.event==='host_evaluate');
    checks.checkScenePresent(hostRows,hostFrames,`Host ${created.pid}`);
    checks.checkEffectsProcessing(hostRows,hostFrames,`Host ${created.pid}`);
    checks.checkDriverShutdownAdapter(hostRows,lane?.driverShutdownAbi,`Host ${created.pid}`);
    if(hostRows.some(row=>row.event==='host_error') || !hostRows.some(row=>row.event==='host_shutdown' && row.normal))errors.push(`Host ${created.pid} has an error or missing shutdown`);
    if(hostFrames.length!==returns.filter(row=>row.host_pid===created.pid).length)errors.push(`Host ${created.pid} return count mismatch`);
    for(const frame of hostFrames) {
      if(frame.result!==1 || frame.gpu_fence!==frame.sequence || frame.ngx!==false)errors.push(`Host ${created.pid} GPU completion/ownership mismatch`);
      if(!returns.some(row=>row.host_pid===created.pid && row.evaluation===frame.sequence && row.consumed_fence===frame.sequence))errors.push(`Host ${created.pid} lacks a consumed GPU return ${frame.sequence}`);
    }
    // The runner saves the final native log from the selected writable base.
    // Older startup generations retain their own stdout, not a fabricated copy
    // of the final native log. NR evidence belongs only to the latest process.
    const finalProcess=!exercise && created.pid===lane?.pid;
    const pluginText=finalProcess?text(prefix+'-ReShade.log'):'';
    const direct=/CreateFeatureInstance end: result=0x00000001/.test(pluginText) && /vendor evaluate end: result=0x00000001 threw=false/.test(pluginText);
    const inline=/feature 18 created via the signed snippet/.test(pluginText) && /inline feature 18 evaluation succeeded/.test(pluginText);
    const reserved=/CreateFeature\(Reserved18\) succeeded/.test(pluginText) && /EvaluateFeature succeeded:.*result=0x00000001/.test(pluginText);
    if(finalProcess && !direct && !inline && !reserved)errors.push(`Host ${created.pid} lacks actual plugin NR evidence`);
    hostLanes.push({id:created.id,pid:created.pid,generation:created.generation,frames:hostFrames.length,depthAvailable:hostRows.find(row=>row.event==='host_input_contract' && row.depth_available!==undefined)?.depth_available,nrObserved:finalProcess?direct||inline||reserved:null});
  }
  for(const frame of frames) {
    const snapshot=rows.find(row=>row.event==='input_snapshot' && row.evaluation===frame.evaluation);
    const pair=rows.find(row=>row.event==='frame_pair' && row.evaluation===frame.evaluation);
    if(!frame.game_color || frame.boundary!=='reshade_begin_effects' || !snapshot || !pair?.a || !pair?.b || pair.sequence>=frame.sequence)errors.push(`Late frame ${frame.evaluation} lacks matching input/pair/completion`);
    if(!rows.some(row=>row.event==='finish_present' && row.returned_evaluation===frame.evaluation && row.sequence>frame.sequence))errors.push(`Late frame ${frame.evaluation} has no subsequent final Present`);
  }
  let runtimeSessions=null;
  if(exercise) {
    const expected=text('session-exercise.ini').split('\n').filter(line=>/^step\d+=/.test(line)).map(line=>line.trimEnd().split('=')[1].split(','));
    const applied=rows.filter(row=>row.event==='session_applied'),stages=rows.filter(row=>row.event==='session_exercise_stage');
    if(!session.exerciseSession || session.lanes.length || applied.length!==expected.length || stages.length!==expected.length+1 || !rows.some(row=>row.event==='session_exercise_complete'))errors.push('Late runtime selection exercise did not complete');
    for(let i=0;i<expected.length;++i) {
      const change=applied[i];
      if(JSON.stringify([change?.laneA,change?.laneB])!==JSON.stringify(expected[i]) || !change?.old_output_cleared || !change?.input_detached)errors.push(`Late selection ${i+1} has wrong slots or retirement`);
    }
    for(const stage of stages) {
      const change=applied.findLast(row=>row.sequence<stage.sequence);
      const active=frames.filter(row=>row.sequence>(change?.sequence??0) && row.sequence<stage.sequence);
      if(stage.lane_count && (!active.length || !stage.a_open || (stage.lane_count===2 && !stage.b_open)))errors.push(`Late stage ${stage.generation} lacks output or native menus`);
      if(!stage.lane_count && active.length)errors.push(`Zero-host stage ${stage.generation} retained late output`);
    }
    if(exercise.save_selection) {
      const saves=rows.filter(row=>row.event==='session_saved');
      const saved=Object.fromEntries(text('Twinmeleon.ini').trimEnd().split('\n').filter(line=>line.includes('=')).map(line=>{const i=line.indexOf('=');return [line.slice(0,i),line.slice(i+1).replace(/\r$/,'')];}));
      if(saves.length!==applied.length || saves.some((row,i)=>!row.after_apply || row.sequence<=applied[i].sequence) || JSON.stringify([saved.laneA,saved.laneB])!==JSON.stringify(expected.at(-1)))errors.push('Late selection persistence differs from the applied choices');
    }
    runtimeSessions={applied:applied.map(row=>({generation:row.generation,laneA:row.laneA,laneB:row.laneB})),stages,softwareFixture:true};
  }
  return {schemaVersion:1,source:input,inputInterface:'ReShade',passed:errors.length===0,errors,sourceApi:frames[0]?.source_api,frames:frames.length,sourceNgxCalls:rows.filter(row=>row.event==='evaluate_begin').length,hostLanes,runtimeSessions,windowVisible:session.windowVisible,pixelEquivalenceVerified:false,eventCounts:Object.fromEntries([...new Set(rows.map(row=>row.event))].map(event=>[event,rows.filter(row=>row.event===event).length]))};
}
