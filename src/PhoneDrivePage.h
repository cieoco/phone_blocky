#pragma once
#include <pgmspace.h>

// 由 tests/check_phone_drive.cjs 直接讀出測試。
static const char kPhoneDrivePage[] PROGMEM = R"html(<!doctype html>
<html lang="zh-Hant"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no"><title>開車</title>
<style>
*{box-sizing:border-box}body{font:18px system-ui,sans-serif;margin:0 auto;padding:16px;max-width:480px;background:#fff;color:#111;
-webkit-user-select:none;user-select:none}
h1{font-size:20px;margin:0 0 12px}#s{font-size:26px;font-weight:700;margin:0}#d{margin:4px 0 16px;min-height:3em}
#c{display:flex;gap:20px;align-items:flex-end;margin:0 0 16px;touch-action:none}#c div{position:relative}
#c figure{margin:0;text-align:center}#c figcaption{font-weight:700;margin-top:4px}#c figure+figure{flex:1}
#t,#w{border:2px solid #111;border-radius:16px;touch-action:none}#t{width:96px;height:240px}#w{height:96px}
#t i,#w i{position:absolute;left:50%;top:50%;width:72px;height:72px;margin:-36px 0 0 -36px;border-radius:50%;background:#111;pointer-events:none}
.off #t,.off #w{border-color:#aaa}.off i{background:#aaa!important}
.row{display:flex;gap:12px}.row{margin-bottom:12px}button{font:inherit;font-weight:700;flex:1;padding:16px 8px;border:0;border-radius:8px;background:#111;color:#fff}
#e{background:#c00}button:disabled{background:#ccc;color:#555}
label{display:flex;justify-content:space-between;align-items:center;gap:12px;min-height:44px}
select{font:inherit;padding:6px}input[type=range]{flex:1;max-width:220px}input[type=checkbox]{width:24px;height:24px}
details{margin-top:16px;border-top:1px solid #ccc;padding-top:12px}summary{font-weight:700;min-height:32px}
</style>
<h1>開車</h1>
<p id="s" role="status">連線中</p><p id="d"></p>
<div id="c" class="off"><figure><div id="t" role="application" aria-label="油門：往上前進，往下後退"><i></i></div><figcaption>油門</figcaption></figure>
<figure><div id="w" role="application" aria-label="方向：往左或往右"><i></i></div><figcaption>方向</figcaption></figure></div>
<div class="row"><button id="b" disabled>開始錄影</button><button id="a" disabled>自動駕駛</button></div>
<div class="row"><button id="e">停車</button></div>
<label>最高動力 <span id="pv"></span><input id="p" type="range" min="20" max="100" step="5"></label>
<label>自動駕駛速度 <span id="av"></span><input id="q" type="range" min="20" max="100" step="5"></label>
<details><summary>輪子設定</summary>
<label>左輪馬達<select id="l"><option>1<option>2<option>3<option>4</select></label>
<label>左輪反向<input id="li" type="checkbox"></label>
<label>右輪馬達<select id="r"><option>1<option>2<option>3<option>4</select></label>
<label>右輪反向<input id="ri" type="checkbox"></label>
<p id="we" role="alert"></p><p>設定存在車上，每支手機都一樣。油門往上推時車子要直直前進。會打轉就把其中一輪反向，會倒退就兩輪都反向；方向往左卻右轉，就把左右輪對調。</p></details>
<details><summary>連線紀錄</summary><p id="g"></p><p id="h" style="white-space:pre-line"></p></details>
<script>
const $=i=>document.getElementById(i),
CARD=['相機啟動中','可以錄影或拔卡','錄影中','處理中，請勿拔卡','相機錯誤'],
DRIVE=['相機還沒收到車子的訊號','放開油門後就能開車','請不要橫移','推油門往前開才會存照片','正在存照片'],
FAULT=['','找不到 SD 卡，請確認是 FAT32 格式。','SD 卡已滿或被拔出。','SD 卡寫入失敗，請換一張卡再試。','請重新啟動相機。'],
WHY={host:'主控正在控制這塊板。',program:'請先停止積木程式。',serial:'請先關閉序列埠控制。',tuning:'請等馬達調校完成。'},
LABEL=['左轉','右轉','微左','微右','直走'],
AUTOFAULT=['','找不到 SD 卡。','SD 卡裡沒有模型檔 NN_MDL/imgclassification.nb。','模型檔的格式不對，請重新轉換。','模型無法啟動，請重新開啟相機電源。'],
AUTONOTE=['','相機沒有開始辨識，車子沒有動。','相機沒有新的結果，車子已停下。','','你碰到搖桿，已經換回手動。','自動駕駛已停止。'];
RESET={3:'程式要求重新開機',4:'程式錯誤',5:'程式卡住',6:'程式卡住',7:'程式卡住',9:'電壓不足'};
let ws,st=null,at=0,x=0,y=0,cfg={p:60,q:30},wheels='',timed=0;
try{const o=JSON.parse(localStorage.getItem('phoneDrive')||'{}');cfg.p=Math.min(100,Math.max(20,+o.p||60));cfg.q=Math.min(100,Math.max(20,+o.q||30))}catch(e){}
function save(){try{localStorage.setItem('phoneDrive',JSON.stringify(cfg))}catch(e){}}
function form(){$('p').value=cfg.p;$('pv').textContent=cfg.p+'%';$('q').value=cfg.q;$('av').textContent=cfg.q+'%'}
// 輪子設定存在車上，每支手機看到的都一樣
function form2(){$('l').value=Math.abs(st.lm);$('r').value=Math.abs(st.rm);$('li').checked=st.lm<0;$('ri').checked=st.rm<0}
function live(){return st&&performance.now()-at<1500}
// 每次停車的原因。重新開機、車子的 Wi-Fi 斷線、訊號太慢要分開，才知道該修哪裡
let seen=null,left='',pressed=-1e9,logAt=-1e9,logs=[];
try{logs=JSON.parse(localStorage.getItem('phoneDriveLog')||'[]').slice(0,10)}catch(e){logs=[]}
function note(t){logAt=performance.now();logs.unshift(new Date().toTimeString().slice(0,8)+' '+t);logs.length=Math.min(logs.length,10);
try{localStorage.setItem('phoneDriveLog',JSON.stringify(logs))}catch(e){}}
function why(){if(st.up===undefined)return;const n=performance.now(),o=seen,sig=st.rssi?'，訊號 '+st.rssi+' dBm':'';
seen={up:st.up,wd:st.wd,lost:st.lost,hl:st.hl,an:st.an,at:n};
if(o){if(st.up<o.up+(n-o.at)/1000-3)note('控制板重新開機（'+(RESET[st.rr]||'電源中斷或重新上電')+'）');
else if(st.wd!==o.wd)note('車子和 Wi-Fi 基地台斷線'+sig);
else if(left)note(left+sig);
else if(st.lost!==o.lost)note('手機的命令晚到'+(st.gap>=500?' '+(st.gap/1000).toFixed(1)+' 秒':'')+sig);
else if(st.hl!==o.hl){if(n-pressed>1500)note('其他網頁或 USB 要求停車')}
else if(st.an!==o.an&&st.an&&st.an<4)note(st.an==3?AUTOFAULT[st.ae]||'相機錯誤':AUTONOTE[st.an])}
left=''}
// 油門和方向各用一根手指，放開就回到中間
const sticks=[{id:'t',up:1},{id:'w',up:0}].map(s=>({...s,e:$(s.id),finger:null}));
function reach(s){return(s.up?s.e.clientHeight:s.e.clientWidth)/2-40}
function put(s,v){if(s.up)y=v;else x=v;s.e.firstChild.style.transform=s.up?'translateY('+-v*reach(s)+'px)':'translateX('+v*reach(s)+'px)'}
function center(){for(const s of sticks){s.finger=null;put(s,0)}}
function send(t){if(ws&&ws.readyState===1&&(t[0]!=='D'||!ws.bufferedAmount))ws.send(t)}
function command(){const dead=v=>Math.abs(v)<.08?0:v,
t=Math.round(dead(y)*cfg.p),s=Math.round(-dead(x)*100);
return'D,'+(t||0)+','+(s||0)}
function show(){
const ok=live(),mine=ok&&st.mine&&!st.why;let s,d='';
if(!ok){s='連不到車子';d='車子會自動停下。請確認手機和車子在同一個 Wi-Fi。'}
else if(st.why){s='現在不能開車';d=WHY[st.why]||''}
else if(!st.mine){s='另一支手機正在開車';d='請先關掉那一頁。'}
else if(st.auto){s=st.auto==2?'自動駕駛中':'相機準備中';d=st.auto==2?LABEL[st.label]+'，信心 '+st.conf+'%。按停車或碰搖桿就會停下。':'正在讀取模型，車子還不會動。'}
else if(!st.armed){s='請放開油門';d=st.notice==1?'剛才斷線，車子已停下，錄影也停止了。':st.notice==2?'車子已停下。放開油門後就能再開。':''}
else if(st.rec&&st.camera&&st.card==2){s='錄影中，'+st.photos+' 張';d=DRIVE[st.drive]+'。'}
else if(st.rec&&!st.camera){s='相機沒有回應';d='請檢查相機電源和接線。'}
else if(st.an){s='可以開車';d=st.an==3?AUTOFAULT[st.ae]||'相機錯誤。':AUTONOTE[st.an]}
else if(performance.now()-logAt<10000){s='可以開車';d='剛才停下的原因：'+logs[0].slice(9).replace(/。$/,'')+'。'}
else{s='可以開車';d=!st.link?'相機直連沒有開啟，不能錄影。':st.camera?(st.card==4?FAULT[st.fault]||CARD[4]:CARD[st.card]+'。')+
(st.run&&st.card!=2?' 第 '+st.run+' 段存了 '+st.photos+' 張。':''):st.vision?'相機現在是辨識程式，不能錄影。':'相機沒有回應，不能錄影。'}
if(ok&&wheels!==st.lm+','+st.rm){wheels=st.lm+','+st.rm;form2()}
for(const i of['l','li','r','ri'])$(i).disabled=!mine||!!st.auto;
$('q').disabled=ok&&!!st.auto;$('a').disabled=!(mine&&st.armed&&!st.auto&&!st.rec&&st.camera&&st.can&&st.card!=0&&st.card!=2&&st.card!=3);
$('g').textContent=ok&&st.rssi?'目前訊號 '+st.rssi+' dBm（'+(st.rssi>=-60?'好':st.rssi>=-70?'普通':'弱')+'），'+(st.direct?'手機直接連車子。':'經過 Wi-Fi 基地台。')+' 已開機 '+Math.floor(st.up/60)+' 分，剩餘記憶體 '+st.heap+' KB（最低 '+st.low+' KB）。':'';
$('h').textContent=logs.join('\n')||'還沒有停車紀錄。';
$('s').textContent=s;$('d').textContent=d;$('c').className=mine?'':'off';
const rec=ok&&st.rec;$('b').textContent=rec?'停止錄影':'開始錄影';
$('b').disabled=!(rec||(mine&&st.armed&&!st.auto&&st.camera&&st.card!=0&&st.card!=3))}
function connect(){if(document.hidden)return;const w=new WebSocket('ws://'+location.host+'/drive-ws');ws=w;timed=0;at=performance.now();
w.onmessage=e=>{try{st=JSON.parse(e.data)}catch(_){return}at=performance.now();why();if(st.error==='save')$('we').textContent='設定沒有存成功，請再試一次。';show()};
w.onclose=()=>{if(ws===w){if(st)left='手機和車子的連線中斷';ws=null;st=null;center();show();setTimeout(()=>{if(!ws)connect()},1000)}}}
function drop(t){if(st)left=t;const w=ws;ws=null;st=null;center();show();if(w){w.onclose=w.onmessage=null;w.close()}}
for(const s of sticks){
const move=e=>{const b=s.e.getBoundingClientRect(),v=s.up?b.top+b.height/2-e.clientY:e.clientX-b.left-b.width/2;put(s,Math.max(-1,Math.min(1,v/reach(s))))};
s.e.addEventListener('pointerdown',e=>{if(s.finger!==null)return;s.finger=e.pointerId;s.e.setPointerCapture(s.finger);move(e)});
s.e.addEventListener('pointermove',e=>{if(e.pointerId===s.finger)move(e)});
for(const n of['pointerup','pointercancel','lostpointercapture'])s.e.addEventListener(n,e=>{if(e.pointerId===s.finger){s.finger=null;put(s,0);send(command())}})}
$('b').onclick=()=>send(live()&&st.rec?'S':'R');
$('a').onclick=()=>{center();send(command());send('A,'+cfg.q)};
$('e').onclick=()=>{pressed=performance.now();center();send('E')};
function setWheels(l,r){$('we').textContent='';center();wheels='';send('M,'+($('li').checked?-l:l)+','+($('ri').checked?-r:r))}
for(const i of['l','r'])$(i).onchange=()=>{let l=+$('l').value,r=+$('r').value;
if(l===r){if(i==='l')r=Math.abs(st.lm);else l=Math.abs(st.rm)}setWheels(l,r)};
for(const i of['li','ri'])$(i).onchange=()=>setWheels(+$('l').value,+$('r').value);
$('p').oninput=()=>{cfg.p=+$('p').value;save();form()};
$('q').oninput=()=>{cfg.q=+$('q').value;save();form()};
// 相機沒有時鐘，由手機告訴它現在幾點，照片的日期才會正確
function clock(){if(!ws||ws.readyState!==1||timed&&performance.now()-timed<30000)return;timed=performance.now();
send('T,'+Math.floor(Date.now()/1000-new Date().getTimezoneOffset()*60))}
document.addEventListener('visibilitychange',()=>{if(document.hidden)drop('手機螢幕關閉或切換到別的程式');else if(!ws)connect()});
addEventListener('contextmenu',e=>e.preventDefault());
setInterval(()=>{if(ws&&performance.now()-at>2500){drop('手機超過 2.5 秒收不到車子的回應');setTimeout(()=>{if(!ws)connect()},500)}else{clock();send(command())}},50);
setInterval(show,500);form();connect();
</script></html>
)html";
