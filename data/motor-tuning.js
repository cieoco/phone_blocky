/* Blockly M3/M4 commissioning. SysId is a board-timed, three-second PWM pulse. */
const MotorTuning = (() => {
  'use strict';
  async function checked(url, options = {}) {
    const response = await fetch(url, {cache:'no-store', signal:AbortSignal.timeout(4000), ...options});
    if (!response.ok) throw Error((await response.text()) || ('HTTP ' + response.status));
    return response;
  }

  async function readConfig() {
    const config = await (await checked('/api/motor/pid')).json();
    if (!(config.encoderPPR > 0 && config.gearRatio > 0 && [0,1].includes(config.encoderPos)) ||
        !['kp','ki','kd','minSpeed','maxSpeed','posCtrlMode','posKp','posKi','posKd','posMaxDuty',
          'posToleranceDeg','holdSettleDeg','holdKi','holdMaxDuty','speedFFkS','speedFFkV','speedFFkA']
          .every(key => Number.isFinite(config[key])) || typeof config.speedFFEnabled !== 'boolean')
      throw Error('板上馬達設定不完整，請重新讀取');
    return config;
  }

  function post(url, body) {
    return checked(url, {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify(body)});
  }

  async function writeConfig(url, changes) {
    // Both HTTP handlers substitute defaults for some omitted fields.
    return post(url, {...await readConfig(), ...changes});
  }

  function speeds(points, ticksPerTurn) {
    return points.slice(1).map((p,i) => {
      const last = points[i], dt = p.t-last.t;
      if (!Number.isFinite(p.t) || !Number.isFinite(p.v) || !Number.isFinite(last.v) || !(dt>0))
        throw Error('編碼器時間或計數無效');
      return {t:(p.t+last.t)/2000, rpm:(p.v-last.v)*60000/(dt*ticksPerTurn)};
    });
  }

  function analyze(samples) {
    const tail = samples.filter(p => p.t >= 2.3);
    if (samples.length < 20 || tail.length < 5) throw Error('三秒樣本不完整，請重測');
    const mean = tail.reduce((s,p) => s+p.rpm,0)/tail.length;
    if (Math.abs(mean)<5) throw Error('穩態轉速不足，請確認 PWM 和編碼器');
    if (tail.some(p => Math.abs(p.rpm-mean)>Math.max(4,.15*Math.abs(mean))))
      throw Error('末段轉速仍不穩，請檢查負載後重測');
    const crossing = samples.findIndex(p => p.rpm/mean >= .632);
    // A crossing inside the first sample interval cannot resolve the time constant.
    if (crossing<1) return {rpm:mean,tau:null};
    const a=samples[crossing-1], b=samples[crossing];
    return {rpm:mean,tau:a.t+(b.t-a.t)*(.632*mean-a.rpm)/(b.rpm-a.rpm)};
  }

  function estimate(left,right) {
    const [low,high]=[left,right].sort((a,b) => a.duty-b.duty);
    if (low.duty<=0 || high.duty-low.duty<15 || low.rpm<=0 || high.rpm-low.rpm<5)
      throw Error('估參需兩組同向正轉資料，PWM 相差至少 15%，且高段轉速需有明顯增加');
    const kv=(high.duty-low.duty)/100/(high.rpm-low.rpm);
    const ks=low.duty/100-kv*low.rpm;
    if (ks < -.05 || ks > .95 || kv>1) throw Error('量測不符合速度模型，請確認方向與負載');
    const taus=[low.tau,high.tau].filter(t => t!==null);
    if (!taus.length) throw Error('起步響應快於取樣解析度，無法可靠估算 PI；可用桌面調校工具的高速取樣');
    const tau=taus.reduce((s,t) => s+t,0)/taus.length;
    const lambda=Math.max(.25,tau);
    return {speedFFEnabled:true,speedFFkS:Math.max(0,ks),speedFFkV:kv,speedFFkA:0,
      kp:100*kv*tau/lambda,ki:100*kv/lambda,kd:0};
  }

  function init() {
    const el=id=>document.getElementById(id);
    const motor=el('sysid_motor'), pwm=el('sysid_voltage'), inputs=el('tune-inputs');
    const stop=el('tune-stop'), apply=el('tune-apply'), save=el('tune-save');
    let active=null, latest=null, proposed=null, applied=false, writing=false;
    const status=text=>{el('tune-status').textContent=text;};
    const delay=ms=>new Promise(resolve=>setTimeout(resolve,ms));
    function resetFit() {
      proposed=null; applied=false; apply.hidden=save.hidden=true; el('tune-estimate').textContent='';
    }
    function plot(runs) {
      const svg=el('tune-chart');svg.replaceChildren();
      function add(tag,attrs,label) {
        const n=document.createElementNS('http://www.w3.org/2000/svg',tag);
        for(const [k,v] of Object.entries(attrs)) n.setAttribute(k,v);
        if(label!==undefined)n.textContent=label;
        svg.append(n);
      }
      const ys=runs.flatMap(r=>r.samples.map(p=>p.rpm));
      const top=Math.max(0,...ys),bottom=Math.min(0,...ys);
      const y=v=>125-100*(v-bottom)/Math.max(1,top-bottom);
      add('path',{d:'M42 20V125H349',stroke:'#70868a',fill:'none'});
      add('text',{x:3,y:15,'font-size':11},'RPM');
      add('text',{x:2,y:28,'font-size':11},String(Math.round(top)));
      add('text',{x:2,y:126,'font-size':11},String(Math.round(bottom)));
      add('text',{x:40,y:148,'font-size':11},'0');
      add('text',{x:318,y:148,'font-size':11},'3 秒');
      const colors=['#006374','#a64919'];
      for(const [i,r] of runs.entries()) {
        const points=r.samples.map(p=>[(42+100*p.t).toFixed(1),y(p.rpm).toFixed(1)].join(',')).join(' ');
        add('polyline',{points,fill:'none',stroke:colors[i],'stroke-width':2});
      }
      if(runs.length)el('tune-legend').textContent=runs.map((r,i)=>(i?'橘線':'藍線')+' M'+r.motor+' · PWM '+r.duty+'%').join('　');
    }
    function clear() {
      latest=null;resetFit();plot([]);el('sysid_results').value='';
      el('tune-legend').textContent='量測後顯示所選馬達的實際轉速。';status('先測 45%，待馬達停穩後再測 75%。');
    }
    motor.onchange=clear;
    async function cancel() {
      if(!active || active.cancelled)return;
      active.cancelled=true;
      try {await post('/api/motor/sysid',{start:false,motor:active.motor});status('已送出中止，本次資料已捨棄。');}
      catch(e){status('未確認中止：'+e.message+'。板上三秒測試會自行結束。');}
    }
    stop.onclick=cancel;
    document.addEventListener('visibilitychange',()=>{if(document.hidden && active)cancel();});
    el('sysid_btn').onclick=async()=>{
      if(active||writing||!pwm.reportValidity())return;
      const m=Number(motor.value), duty=pwm.valueAsNumber;
      if(!duty){status('請輸入非零 PWM。');return;}
      if(!confirm('確認 M'+m+' 已靜止、機構可自由轉動？將以 '+duty+'% PWM 運轉三秒。'))return;
      const run={motor:m,duty,cancelled:false,samples:[]};
      active=run;inputs.disabled=true;stop.hidden=false;resetFit();
      let measuring=false;
      try {
        const c=await readConfig();
        const ticks=2*c.encoderPPR*(c.encoderPos===0?c.gearRatio:1);
        run.ticks=ticks;
        if(run.cancelled)return;
        await post('/api/motor/sysid',{start:true,motor:m,voltage:duty});
        measuring=true;
        const started=performance.now();
        const compare=latest && latest.motor===m && latest.ticks===ticks ? latest : null;
        let seen=null;
        status('量測 M'+m+' 中…');
        while(!run.cancelled) {
          await delay(240);if(run.cancelled)return;
          const {results}=await (await checked('/api/motor/sysid/results')).json();
          if(run.cancelled)return;
          if(!Array.isArray(results))throw Error('無法讀取編碼器資料');
          const elapsed=performance.now()-started;
          if(elapsed>6500)throw Error('未在時限內收到完整三秒資料');
          if(!results.length)continue;
          const end=results.at(-1).t;
          // Older firmware exposes a shared buffer. Observe the new run starting
          // and check its prefix on every read before accepting a completed trace.
          if(!seen && (end>1200 || end>elapsed+250))continue;
          if(seen && (results.length<seen.length || seen.some((p,i)=>p.t!==results[i].t||p.v!==results[i].v)))
            {measuring=false;throw Error('量測被其他操作取代，請重測');}
          seen=results;
          run.samples=speeds(results,ticks);
          plot(compare?[compare,run]:[run]);
          el('sysid_results').value='Time(ms), Ticks\n'+results.map(p=>p.t+', '+p.v).join('\n');
          if(elapsed>=3100 && end>=2750)break;
        }
        if(run.cancelled)return;
        measuring=false;
        const fit=analyze(run.samples);
        Object.assign(run,fit);latest=run;
        status('M'+m+' · PWM '+duty+'% · 穩態 '+fit.rpm.toFixed(1)+' RPM');
        if(compare){
          proposed=estimate(compare,latest);
          el('tune-estimate').textContent='建議速度參數　Kp '+proposed.kp.toFixed(3)+'　Ki '+proposed.ki.toFixed(3)+'　Kd 0　前饋 kS '+proposed.speedFFkS.toFixed(3)+'　kV '+proposed.speedFFkV.toFixed(5);
          apply.hidden=false;
        } else {
          pwm.value=duty<=60?75:45;
          el('tune-estimate').textContent='待馬達停穩，使用另一個正向 PWM 再量一次，即可比較曲線並估參。';
        }
      } catch(e){
        if(!run.cancelled){status(e.message);if(measuring)await post('/api/motor/sysid',{start:false,motor:m}).catch(()=>{});}
      } finally {inputs.disabled=false;stop.hidden=true;active=null;}
    };
    async function applyFit(persist) {
      if(!proposed || active || writing || (persist&&!applied))return;
      const changes={...proposed};
      if(persist){
        const password=motorSavePassword('speed_status');
        if(!password){status('請在下方確認管理密碼。');el('adminPassword').focus();return;}
        changes.adminPassword=password;
      }
      if(!confirm(persist?'將這組 M3／M4 共用速度參數永久保存？':'將建議值套用到 M3／M4 共用的速度控制？'))return;
      writing=true;inputs.disabled=true;
      try{
        const c=await readConfig();
        const matches=config=>Object.entries(proposed).every(([k,v])=>typeof v==='boolean'?config[k]===v:Math.abs(config[k]-v)<=.00001*Math.max(1,Math.abs(v)));
        if(persist&&!matches(c))throw Error('板上參數已變動，請重新套用後再保存');
        await post(persist?'/api/motor/pid':'/api/motor/pid/apply',{...c,...changes});
        if(!matches(await readConfig()))throw Error('板上參數讀回不一致');
        applied=true;save.hidden=false;
        for(const key of ['kp','ki','kd'])el('pid_'+key).value=proposed[key].toFixed(5);
        status(persist?'板上已確認保存，速度參數讀回一致。':'已套用 RAM 並讀回一致。請試轉 M3、M4，再決定是否保存。');
      }catch(e){status(e.message);}
      finally{writing=false;inputs.disabled=false;}
    }
    apply.onclick=()=>applyFit(false);save.onclick=()=>applyFit(true);
    if(location.hash==='#motor-tuning'){
      el('enablePID').checked=true;el('enablePID').dispatchEvent(new Event('change'));
      el('motor-tuning').scrollIntoView();
    }
  }
  return {init,writeConfig,speeds,analyze,estimate};
})();
if(typeof document!=='undefined')MotorTuning.init();
if(typeof module!=='undefined')module.exports=MotorTuning;
