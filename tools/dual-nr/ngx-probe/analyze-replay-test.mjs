import assert from 'node:assert/strict';
import {checkInputOwnership,checkResourceBanks} from './analyze-joint.mjs';

const policy=value=>({event:'host_replay_policy',policy:value,applied_before_plugin_load:true});
const skip={event:'host_source_request_suppressed',sequence:3,input_stage:0,reason:'user_disabled_replay',native_game_continues:true};
let checks=0;
function check(rows,pass) {
  const errors=[],suppressed=checkInputOwnership(rows,errors,'replay-policy');
  assert.equal(errors.length===0,pass,JSON.stringify(errors));++checks;return suppressed;
}
assert.equal(check([policy('never'),skip],true).has(3),true);
check([skip],false);check([policy('auto'),skip],false);check([policy('always'),skip],false);
check([policy('never'),{...skip,input_stage:1}],false);
check([policy('never'),{...skip,native_game_continues:false}],false);
check([policy('auto'),{...skip,reason:'observed_scene_owned_request'}],false);
const declined={event:'host_optional_ngx_create_failed',sequence:3,input_stage:0,feature_id:41,result:0xbad0000b,device_status:0,partial_feature:false,policy:'auto',scene_continues:true,native_game_continues:true};
const declinedSkip={...skip,sequence:4,feature_id:41,reason:'auto_creation_rejected'};
assert.equal(check([policy('auto'),declined,declinedSkip],true).has(3),true);
check([policy('auto'),declinedSkip],false);
check([policy('always'),declined,declinedSkip],false);
check([policy('auto'),{...declined,result:1}],false);
check([policy('auto'),{...declined,device_status:0x887a0005}],false);
check([policy('auto'),{...declined,partial_feature:true}],false);
check([policy('auto'),declined,{...declinedSkip,feature_id:42}],false);

// These observations must continue to prove plugin ownership even when the
// user's replay override changes the resulting supply decision.
const create={event:'host_ngx_request_origin',operation:'CreateFeature.list',module:10,parameters:20,feature:1,origin:'outside_game_replay',host_sequence_at_call:1,list:30};
const evaluation={...create,operation:'EvaluateFeature.list',handle:40,host_sequence_at_call:2,host_phase_at_call:'scene_present',color:50,output:60,color_result:1,output_result:1};
const output={event:'host_output_evidence',sequence:2,gpu_completed:true,writes:1};
const owner={event:'host_input_ownership',sequence:2,owner:'plugin_scene_request',feature:1,scene_writes:1,module:10,parameters:20,handle:40,list:30,creation_sequence:1,evaluation_sequence:2,color:50,output:60};
for(const value of ['auto','always','never']) {
  const evidence=[policy(value),create,evaluation,output,{...owner,early_supply:value==='always'}];
  check(evidence,true);
  check([...evidence,{event:'host_input_ownership_retired',object:40,early_supply:value!=='never'}],true);
  check([...evidence,{...skip,reason:value==='never'?'user_disabled_replay':'observed_scene_owned_request'}],value!=='always');
}
check([policy('always'),create,{...evaluation,origin:'game_replay'},output,{...owner,early_supply:true}],false);
const created={generation:2,lane:1,epoch:3,pid:9};
const bank={input_stage:1,resource_generation:2,width:1280,height:720,format:10};
const source={generation:2,input_stage:1,output_width:1280,output_height:720,output_format:10,resource_banks:[{lane:1,epoch:3,resource_generation:2}]};
function checkBank(snapshots,expected) {
  const errors=[];checkResourceBanks(snapshots,created,[bank],errors);
  assert.equal(errors.length===0,expected,JSON.stringify(errors));++checks;
}
checkBank([source],true);
checkBank([{...source,output_width:1920}],false);
checkBank([{...source,output_format:24}],false);
checkBank([{...source,resource_banks:undefined}],false);
checkBank([{...source,output_width:undefined}],false);
checkBank([{...source,resource_banks:[{lane:0,epoch:3,resource_generation:2}]}],false);
checkBank([{...source,resource_banks:[{lane:1,epoch:2,resource_generation:2}]}],false);
checkBank([{...source,resource_banks:[{lane:1,epoch:3,resource_generation:1}]},source],true);
console.log(JSON.stringify({replayAndResourceEvidenceChecks:checks,passed:true}));
