import fs from 'node:fs';
import path from 'node:path';
const directory=path.resolve(process.argv[2]);
const decode=file=>new TextDecoder('utf-8',{fatal:true}).decode(fs.readFileSync(path.join(directory,file)));
const identity=JSON.parse(decode('identity.json'));
const rows=decode('pairs.jsonl').trimEnd().split('\n').map(line=>JSON.parse(line));
const outputs=rows.filter(row=>row.role==='output');
const inputs=rows.filter(row=>row.role?.startsWith('input_'));
const errors=[];
const pixelErrors=[];
const diagnosticRows=pattern=>fs.readdirSync(directory).filter(name=>pattern.test(name)).flatMap(name=>decode(name).trimEnd().split('\n').filter(Boolean).map(line=>({...JSON.parse(line),side:name.startsWith('host-')?'host':'native',file:name})));
const modelRows=diagnosticRows(/^(host|native)-model-\d+\.jsonl$/);
const parameterRows=diagnosticRows(/^(host|native)-parameters-\d+\.jsonl$/);
const perFrameModels=[];
const capture=fs.existsSync(path.join(directory,'capture.json'))?JSON.parse(decode('capture.json')):null;
const captureWindows=capture?.windows??[{offset:0,first_source:capture?.source_sequence,limit:identity.captures}];
const frameHistory=[];
let nrEvidence=null;
if(identity.nr){
  const running=side=>modelRows.some(model=>model.side===side && model.operation!=='create' && model.model_tag_result===1 && model.model_tag_value===1);
  nrEvidence={native:running('native'),host:running('host'),evidence:'observed NR model calls'};
  if(!nrEvidence.native || !nrEvidence.host)errors.push('NR configuration was enabled but both sides did not execute NR');
}
if(identity.nativeConfig!==identity.hostConfig)errors.push('Native and host configurations differ');
if(!identity.sourceSr || identity.sourceSr!==identity.hostSr)errors.push('Actual source/host SR file identity is not aligned');
if(identity.nativeNr && identity.nativeNr!==identity.hostNr)errors.push('Source/host NR file identity is not aligned');
if(!capture || capture.parameters_modified!==false || capture.source_sequence!==outputs[0]?.source_sequence)errors.push('First sampled source call lacks read-only natural capture evidence');
if(outputs.length!==identity.captures)errors.push(`Expected ${identity.captures} output pairs; observed ${outputs.length}`);
if(new Set(outputs.map(row=>`${row.generation}/${row.lane}/${row.stage}`)).size!==1)errors.push('Sample window crosses a transport generation, lane or stage');
for(const row of outputs){
  const window=captureWindows[row.window??0];
  const preceding=outputs.filter(value=>(value.window??0)===(row.window??0) && value.source_sequence<row.source_sequence).length;
  if(!window || row.source_sequence!==window.first_source+preceding)errors.push('Sampled source calls are not consecutive within their window');
  const values=['native','host'].map(side=>parameterRows.filter(value=>value.side===side && value.source_sequence===row.source_sequence));
  if(values.some(items=>items.length!==1))errors.push(`Source ${row.source_sequence} lacks one actual scalar snapshot per side`);
  else {
    const [native,host]=values.map(items=>items[0]);
    const historyAligned=!!native.history && JSON.stringify(native.history)===JSON.stringify(host.history);
    const modelHistoryAligned=!!native.model_history && JSON.stringify(native.model_history)===JSON.stringify(host.model_history);
    frameHistory.push({source_sequence:row.source_sequence,native:native.history??null,host:host.history??null,aligned:historyAligned,nativeModel:native.model_history??null,hostModel:host.model_history??null,modelAligned:modelHistoryAligned});
    if(identity.startupMode==='Synchronous' && (!historyAligned || native.history.first!==1 || native.history.gaps!==0))errors.push(`Source ${row.source_sequence} synchronous startup lacks matching complete history`);
    if(identity.startupMode==='Synchronous' && identity.nr && !modelHistoryAligned)errors.push(`Source ${row.source_sequence} synchronous startup has different observed NR model history`);
    if(native.reset_result!==1 || host.reset!==native.reset || host.reset_result!==native.reset_result || JSON.stringify(native.values)!==JSON.stringify(host.values))errors.push(`Source ${row.source_sequence} actual scalar inputs or natural reset differ`);
    if(native.values.some(value=>value.result!==1 || value.actual_hex!==value.expected_hex))errors.push(`Source ${row.source_sequence} actual scalar getter differs from its captured input`);
  }
  if(identity.nr && modelRows.some(model=>model.model_tag_result!==undefined)){
    const calls=['native','host'].map(side=>modelRows.filter(model=>model.side===side && model.operation!=='create' && model.source_sequence===row.source_sequence && model.model_tag_result===1 && model.model_tag_value===1));
    const counts=calls.map(items=>items.length);
    const resets=calls.map(items=>items.map(model=>({value:model.model_reset,result:model.model_reset_result})));
    perFrameModels.push({source_sequence:row.source_sequence,nativeNrCalls:counts[0],hostNrCalls:counts[1],nativeResets:resets[0],hostResets:resets[1]});
    if(!counts[0] || counts[0]!==counts[1])errors.push(`Source ${row.source_sequence} has unmatched actual NR model calls ${counts.join('/')}`);
    if(calls.flat().some(model=>model.model_reset_result!==undefined) && (JSON.stringify(resets[0])!==JSON.stringify(resets[1]) || resets.flat().some(reset=>reset.result!==1)))errors.push(`Source ${row.source_sequence} actual NR model reset is not aligned`);
  }
  const matching=inputs.filter(input=>input.generation===row.generation && input.source_sequence===row.source_sequence && input.lane===row.lane);
  for(const role of identity.inputRoles??['input_color','input_motion'])if(!matching.some(input=>input.role===role))errors.push(`Source ${row.source_sequence} lacks ${role} equality evidence`);
  if(matching.some(input=>input.unequal_bytes))errors.push(`Source ${row.source_sequence} input snapshot differs`);
  if(row.native_passthrough!==false)errors.push(`Source ${row.source_sequence} returned no plugin output`);
  if(row.unequal_bytes)pixelErrors.push(`Source ${row.source_sequence} output differs at ${row.unequal_pixels} pixels`);
  if(row.nonfinite_components)errors.push(`Source ${row.source_sequence} includes nonfinite components`);
}
const sampledSources=new Set(outputs.map(row=>row.source_sequence));
if(new Set(parameterRows.filter(row=>row.side==='host' && sampledSources.has(row.source_sequence)).map(row=>row.file)).size!==1)errors.push('Sampled scalar inputs cross host processes');
for(const row of rows.filter(row=>row.error))errors.push(row.error);
const windows=captureWindows.map((window,index)=>{
  const samples=outputs.filter(row=>(row.window??0)===index);
  if(samples.length!==window.limit)errors.push(`Window ${index} expected ${window.limit} pairs; observed ${samples.length}`);
  const range=field=>{const values=samples.map(row=>row[field]).filter(value=>typeof value==='number');return values.length?{min:Math.min(...values),max:Math.max(...values)}:null;};
  return {index,offset:window.offset,first_source:window.first_source,last_source:samples.at(-1)?.source_sequence??null,samples:samples.length,
    outputBytesEqual:samples.length>0&&samples.every(row=>row.unequal_bytes===0),unequalPixels:range('unequal_pixels'),meanRgb:range('mean_rgb'),rmsRgb:range('rms_rgb'),maxRgb:range('max_rgb'),relativeRmsRgb:range('relative_rms_rgb')};
});
const result={recordedAt:new Intl.DateTimeFormat('sv-SE',{timeZone:'Asia/Taipei',year:'numeric',month:'2-digit',day:'2-digit',hour:'2-digit',minute:'2-digit',hour12:false}).format(new Date()),timezone:'Asia/Taipei',
  passed:errors.length===0&&pixelErrors.length===0,evidenceValid:errors.length===0,scope:'early NGX output before normalization/composition; natural source calls without injected reset',identity,capture,nrEvidence,windows,frameHistory,
  outputPairs:outputs.length,inputPairs:inputs.length,scalarPairs:outputs.length,modelCalls:modelRows.length,perFrameModels,inputBytesEqual:inputs.length>0&&inputs.every(row=>row.unequal_bytes===0),
  outputBytesEqual:outputs.length>0&&outputs.every(row=>row.unequal_bytes===0),evidenceErrors:errors,pixelErrors,errors:[...errors,...pixelErrors],
  outputs:outputs.map(({window,source_sequence,format,width,height,unequal_bytes,unequal_pixels,nonfinite_components,max_absolute,mean_absolute,mean_rgb,rms_rgb,max_rgb,relative_rms_rgb})=>({window,source_sequence,format,width,height,unequal_bytes,unequal_pixels,nonfinite_components,max_absolute,mean_absolute,mean_rgb,rms_rgb,max_rgb,relative_rms_rgb}))};
fs.writeFileSync(path.join(directory,'pixel-result.json'),JSON.stringify(result,null,2)+'\n',{encoding:'utf8'});
console.log(JSON.stringify(result,null,2));
process.exitCode=result.passed?0:1;
