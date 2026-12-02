const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const elements=new Map(),intervals=[],requests=[],audioObservations=[];
let audioResets=0;
function element(id='') {
  const e={id,children:[],dataset:{},value:'',textContent:'',disabled:false,className:'',
    append(...xs){this.children.push(...xs);},replaceChildren(...xs){this.children=xs;this.textContent='';},setAttribute(){}};
  if(id)elements.set(id,e);return e;
}
for(const id of ['controlMode','timerTeams','timerTeamsRow','controlNotice','wirelessRegistration','wirelessPlayers','wirelessRules','arenaTitle','stopAll','key','notice','network','phase','timer','next','mode','first','manual','auto','gap','scan','pairState','discovered','prepare','cancel','start','pause','resume','reset','stop','players','teams','online','claim','audio','volume','mute','audioState'])element(id);
const doc={getElementById:id=>elements.get(id),createElement:tag=>Object.assign(element(),{tag}),createTextNode:text=>({textContent:text}),
  querySelectorAll(selector){const root=elements.get(selector.startsWith('#discovered')?'discovered':'teams');
    return root.children.flatMap(row=>row.children||[]).filter(x=>x.tag==='input'&&(!selector.includes(':checked')||x.checked));}};
const operator='12345678123456781234567812345678';
let state={state:'IDLE',ready:true,registration_available:true,owner:operator,version:1,match_id:'one',players:[],teams:[],results:[],remaining_ms:30000,
  channel:6,mode:'MANUAL',discovered:[{mac:'AA:BB:CC:DD:EE:FF',name:'<script>unsafe</script>',available:true,fresh:true}]};
const ctx={document:doc,URLSearchParams,location:{search:'?arena=B'},confirm:()=>true,RefereeSession:require('../referee_data/referee_session.js'),crypto:{getRandomValues:a=>a.fill(0x12345678)},sessionStorage:{getItem:()=>'fake-key',setItem(){}},
  MatchAudio:class{constructor(){this.ready=false;}observe(s,enabled){audioObservations.push(enabled);}reset(){++audioResets;}stop(){}async enable(){this.ready=true;}},performance:{now:()=>100},AbortSignal:{timeout:()=>({})},Date:{now:()=>100},
  setInterval:fn=>intervals.push(fn),setTimeout:(fn,ms)=>{if(ms===120)fn();},console,
  fetch:async(url,options)=>{
    if(options?.method==='POST'){const body=JSON.parse(options.body);requests.push(body);let result='ok';if(body.action==='audio_local'){if(state.audio_route==='CENTRAL')result='central_audio_online';else state.audio_route='LOCAL';}state.results.push({id:body.request_id,result});}
    return {ok:true,json:async()=>({...state,arenas:[{...state,id:'B'},{id:'A',state:'RUN_AUTO',owner:'other'}]})};
  }};
ctx.RefereeSession={...ctx.RefereeSession,requireKey:()=>'fake-key'};
vm.runInNewContext(fs.readFileSync('referee_data/competition.js','utf8'),ctx);
async function settle(){for(let i=0;i<12;++i)await Promise.resolve();}
(async()=>{
  await settle();assert.equal(elements.get('scan').disabled,false);
  const row=elements.get('discovered').children[0];assert.equal(row.children[1].value,'<script>unsafe</script>');
  row.children[1].value='A 隊';row.children[2].onclick();await settle();
  const pair=requests.find(x=>x.action==='pair');assert.equal(pair.arena,'B');assert.equal(pair.name,'A 隊');assert.equal(pair.mac,'AA:BB:CC:DD:EE:FF');
  await elements.get('scan').onclick();await settle();assert(requests.some(x=>x.action==='scan'));
  state.pairing=true;await elements.get('claim').onclick();intervals[0]();assert.equal(elements.get('prepare').disabled,true);assert.equal(elements.get('scan').disabled,true);
  assert.equal(elements.get('discovered').children[0].children[2].disabled,true);
  state.pairing=false;state.owner='another';await elements.get('claim').onclick();intervals[0]();assert.equal(elements.get('scan').disabled,true);
  state.owner=operator;state.discovered[0].available=false;state.discovered[0].controller_mac='11:22:33:44:55:66';await elements.get('claim').onclick();intervals[0]();
  assert.equal(elements.get('discovered').children[0].children[2].disabled,true);
  assert.match(elements.get('discovered').children[0].children[0].textContent,/由其他裁判登記/);
  state.pair_result='pairing_unconfirmed';await elements.get('claim').onclick();intervals[0]();assert.match(elements.get('pairState').textContent,/未確認/);
  console.log('Referee discovery UI: scan/pair requests, literal names, ownership, consent and unconfirmed result PASS');
  state.audio_route='CENTRAL';state.state='READY';await elements.get('claim').onclick();
  assert.equal(audioObservations.at(-1),false);assert.equal(elements.get('audio').disabled,true);
  elements.get('start').onclick();await settle();assert(requests.some(x=>x.action==='start'),'central audio allows start without local buffers');
  state.audio_route='WAITING';await elements.get('claim').onclick();
  const starts=requests.filter(x=>x.action==='start').length;elements.get('start').onclick();await settle();
  assert.equal(requests.filter(x=>x.action==='start').length,starts,'offline central requires explicit local enable or mute');
  await elements.get('audio').onclick();assert.equal(state.audio_route,'LOCAL');assert.equal(audioObservations.at(-1),true);
  const resets=audioResets;state.audio_route='CENTRAL';await elements.get('claim').onclick();
  assert.equal(state.owner,operator,'audio takeover must preserve referee operator');
  assert.equal(audioObservations.at(-1),false);assert(audioResets>resets,'central takeover must stop active local audio');
  state.state='IDLE';state.registration_available=false;state.teams=[{mac:'one',name:'另一場',arena:'A'},{mac:'two',name:'可使用',arena:''}];
  await elements.get('claim').onclick();
  assert.equal(elements.get('scan').disabled,true,'registration blocked while another arena is busy');
  const choices=doc.querySelectorAll('#teams input');assert.equal(choices[0].disabled,true);assert.equal(choices[1].disabled,false);
  await elements.get('stop').onclick();await elements.get('stopAll').onclick();
  assert(requests.some(x=>x.action==='stop'&&x.arena==='B'));assert(requests.some(x=>x.action==='stop_all'&&x.arena==='B'));
  assert(requests.every(x=>x.arena==='B'),'all match commands retain the page arena');
  console.log('Referee audio UI: automatic central mute, manual fallback and start without local WAVs PASS');
})().catch(error=>{console.error(error);process.exitCode=1;});
