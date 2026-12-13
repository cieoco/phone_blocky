(() => {
  'use strict';
  const $ = id => document.getElementById(id);
  const kinds = {off:'不顯示', hold:'按住鍵', toggle:'自鎖鍵', slider:'滑桿', lamp:'指示燈'};
  const units = ['', 'mm', 'cm', '°', 'ms', '%', '次'];
  let socket, opened = 0, state, signature = '', layout = {}, editing = false, last = 0, board = '';
  const widgets = new Map(), held = new Map();
  const key = f => (f.id ? 'id'+f.id : 'slot'+f.idx) + '/' + f.type;
  const name = f => f.name || '功能槽 ' + f.idx;
  const options = f => {
    const role = (f.type >> 2) & 3;
    const out = ['off'];
    if (role === 0 || role === 2) out.push(...(f.type & 1 ? ['slider'] : ['hold','toggle']));
    if (f.type & 2) out.push('lamp');
    return out;
  };
  let presets = [], preset = [];
  const config = f => {
    const saved = layout[key(f)] || preset.find(item => item.id === f.id) || {};
    const min = Number.isInteger(saved.min) ? saved.min : 0;
    const max = Number.isInteger(saved.max) ? saved.max : (f.type >> 4) === 3 ? 180 : 100;
    return {kind:options(f).includes(saved.kind) ? saved.kind : 'off', side:saved.side === 'right' ? 'right' : 'left',
      label:saved.label || name(f), min, max};
  };
  const make = (tag, text) => { const el = document.createElement(tag); if (text != null) el.textContent = text; return el; };
  const online = () => socket?.readyState === WebSocket.OPEN && Date.now()-last < 1400;
  const enabled = () => online() && state?.run && !state.host && !editing && !document.hidden;
  function send(op, f, extra = {}) {
    if (socket?.readyState !== WebSocket.OPEN) return;
    const msg = f ? {op,epoch:state.epoch,idx:f.idx,id:f.id,type:f.type,...extra} : {op};
    socket.send(JSON.stringify(msg));
  }
  function finish(f) {
    if (!held.delete(key(f))) return;
    send('release', f);
    send('state');
  }
  function releaseAll() { for (const f of [...held.values()]) finish(f); }
  function closed(reason) {
    held.clear(); last = 0;
    $('status').textContent = reason === 'host' || state?.host ? '主控使用中。請在主控面板交還 Blockly 板。' :
      '與 Blockly 板的連線已中斷。若主控已接手，請在主控面板交還。';
    $('status').classList.add('lock');
    paint();
  }
  function connect() {
    const ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://')+location.host+'/panel-ws');
    socket = ws;
    ws.onopen = () => { opened = Date.now(); send('state'); };
    ws.onclose = e => { if (ws !== socket) return; closed(e.reason); setTimeout(connect, 900); };
    ws.onmessage = e => {
      let next; try { next = JSON.parse(e.data); } catch { return; }
      if (next.error) {
        $('notice').textContent = next.error === 'busy' ? '另一支手機正按住這個功能。' : '操作未套用，請確認目前的控制權與功能。';
        if (next.error === 'released') held.clear();
        return;
      }
      if (!Array.isArray(next.functions)) return;
      const sig = JSON.stringify([next.board,next.epoch,next.functions.map(f => [f.idx,f.id,f.type,f.name])]);
      if (next.host || !next.run || sig !== signature) held.clear();
      if (board !== next.board) {
        board = next.board;
        try { layout = JSON.parse(localStorage.getItem('blockly-panel/v1/'+board)) || {}; } catch { layout = {}; }
      }
      last = Date.now(); state = next;
      if (sig !== signature) { signature = sig; editing = false; $('editor').hidden = true; render(); }
      $('status').textContent = state.host ? '主控使用中。請在主控面板交還 Blockly 板。' :
        state.run ? '本板控制 · 積木執行中' : '請在積木編輯器執行含公開功能的程式，再回來操作。';
      $('status').classList.toggle('lock', state.host || !state.run);
      paint();
    };
  }
  function paintVision() {
    const line = $('vision'), vision = state?.vision;
    line.hidden = !vision;
    if (!vision) return;
    const names = {color:'色標', tag:'AprilTag', objects:'物件'};
    if (!online()) line.textContent = 'AMB82：面板已離線，無法確認本板的接收狀態。';
    else if (vision.mode === 'waiting' || vision.mode === 'stale') {
      const reason = vision.mode === 'waiting' ? '本板尚未收到有效資料' : '資料已逾時（350 ms）';
      line.textContent = 'AMB82：' + reason + (vision.source === 'uart'
        ? '。請查相機 D21 → GPIO32、GPIO26 → D22、共地與相機模式。'
        : '。請在主控確認相機讀值，並勾選本板的「接收 AMB82 結果」。');
    } else if (names[vision.mode]) {
      line.textContent = (vision.source === 'uart' ? 'AMB82 UART：已收到' : 'AMB82：已收到') + names[vision.mode] + '資料 · ' + (vision.found ? '看到目標' : '未看到目標');
    } else line.textContent = 'AMB82：未知狀態';
  }
  function paint() {
    paintVision();
    $('edit').disabled = !online() || !state?.functions.length || editing;
    for (const f of state?.functions || []) {
      const w = widgets.get(key(f)); if (!w) continue;
      const on = Boolean(f.value);
      if (w.input) w.input.disabled = !enabled();
      if (w.kind === 'lamp') {
        w.light.classList.toggle('on', online() && on);
        w.value.textContent = !online() ? '—' : f.type & 1 ? f.value + (units[f.type >> 4] || '') : on ? '亮' : '滅';
      } else if (w.kind === 'slider') {
        if (document.activeElement !== w.input || !w.dragging) w.input.value = f.value;
        w.value.textContent = f.value + (units[f.type >> 4] || '');
      } else {
        w.input.classList.toggle('on', on);
        if (w.kind === 'toggle') w.input.setAttribute('aria-pressed', String(on));
        w.value.textContent = w.kind === 'hold' ? (on ? '按住中' : '按住生效') : (on ? '已開啟' : '已關閉');
      }
    }
  }
  function render() {
    // A teaching preset matches the complete published directory. Saved
    // choices (including hidden controls) always take precedence.
    preset = presets.find(rows => rows.length === state.functions.length && rows.every(item =>
      state.functions.some(f => f.id === item.id && f.type === item.type && f.name === item.name))) || [];
    widgets.clear(); $('left').replaceChildren(); $('right').replaceChildren();
    for (const f of state.functions) {
      const c = config(f); if (c.kind === 'off') continue;
      const tile = make('div'); tile.className = 'tile';
      const value = make('small'), w = {kind:c.kind,value}; widgets.set(key(f),w);
      if (c.kind === 'lamp') {
        w.light = make('span'); w.light.className = 'lamp';
        const line = make('div'); line.append(w.light,value); tile.append(make('strong',c.label),line);
      } else if (c.kind === 'slider') {
        const input = w.input = make('input'); input.type='range'; input.min=c.min; input.max=c.max;
        input.setAttribute('aria-label',c.label);
        input.oninput=()=>{ w.dragging=true; value.textContent=input.value; };
        input.onchange=()=>{ w.dragging=false; if(enabled()) { send('slider',f,{value:Number(input.value)}); send('state'); } };
        input.onblur=input.onpointercancel=()=>{ w.dragging=false; };
        tile.append(make('strong',c.label), input, value);
      } else {
        const btn = w.input = make('button',c.label); tile.append(btn,value);
        if (c.kind === 'toggle') btn.onclick=()=>{ if(enabled()) { send('toggle',f); send('state'); } };
        else {
          function press() { if (!enabled() || held.has(key(f))) return; held.set(key(f),f); send('hold',f); send('state'); }
          let pointer = null;
          btn.onpointerdown=e=>{
            if(e.button !== 0 || pointer !== null) return;
            pointer = e.pointerId;
            btn.setPointerCapture(pointer);
            press();
          };
          btn.onpointerup=btn.onpointercancel=btn.onlostpointercapture=e=>{
            if(pointer !== e.pointerId) return;
            pointer=null;
            finish(f);
          };
          btn.onblur=()=>{ pointer=null; finish(f); };
          btn.onkeydown=e=>{ if ([' ','Enter'].includes(e.key)) { e.preventDefault(); if(!e.repeat) press(); } };
          btn.onkeyup=e=>{ if ([' ','Enter'].includes(e.key)) { e.preventDefault(); finish(f); } };
          btn.oncontextmenu=e=>e.preventDefault();
        }
      }
      $(c.side).append(tile);
    }
    $('empty').hidden=widgets.size>0;
    $('empty').textContent=state.functions.length ? '按「編輯版面」，選擇要放在左側或右側的功能。' : '目前沒有公開功能。請在積木中宣告對外功能並按「執行」。';
  }
  function select(list, current) {
    const el=make('select'); for(const [v,text] of list) el.add(new Option(text,v)); el.value=current; return el;
  }
  function field(row,title,el) {const label=make('label',title); label.append(el); row.append(label);}
  const forms=new Map();
  $('edit').onclick=()=>{
    releaseAll(); editing=true; paint(); forms.clear(); $('settings').replaceChildren();
    for(const f of state.functions){
      const c=config(f), box=make('fieldset'); box.className='setting'; box.append(make('legend',name(f)));
      const row=make('div'); row.className='row';
      const kind=select(options(f).map(k=>[k,kinds[k]]),c.kind), side=select([['left','左側'],['right','右側']],c.side);
      const label=make('input'); label.maxLength=24; label.value=c.label;
      field(row,'元件',kind); field(row,'位置',side); field(row,'按鍵名稱',label);
      const range=make('div'); range.className='row';
      const min=make('input'),max=make('input');
      for(const el of [min,max]){el.type='number';el.min=-32768;el.max=32767;el.step=1;}
      min.value=c.min; max.value=c.max; field(range,'最小值',min);field(range,'最大值',max);
      kind.onchange=()=>{range.style.display=kind.value==='slider'?'':'none';};kind.onchange();
      box.append(row,range); $('settings').append(box); forms.set(key(f),{kind,side,label,min,max});
    }
    $('editor').hidden=false; $('settings').querySelector('select')?.focus();
  };
  function endEdit(){editing=false;$('editor').hidden=true;render();paint();}
  $('cancel').onclick=endEdit;
  $('save').onclick=()=>{
    const next={...layout};
    for(const [k,w] of forms){
      const min=w.min.valueAsNumber,max=w.max.valueAsNumber;
      if(w.kind.value==='slider' && (!Number.isInteger(min)||!Number.isInteger(max)||min>=max||min < -32768||max > 32767)){
        $('notice').textContent='滑桿範圍須為 −32768 到 32767 的整數，最小值需小於最大值。';w.min.focus();return;
      }
      next[k]={kind:w.kind.value,side:w.side.value,label:w.label.value.trim(),min,max};
    }
    try { localStorage.setItem('blockly-panel/v1/'+board,JSON.stringify(next)); } catch { $('notice').textContent='無法儲存，請確認瀏覽器允許本機儲存。';return; }
    layout=next; $('notice').textContent='版面已儲存到這支手機。';endEdit();
  };
  window.addEventListener('blur',releaseAll); window.addEventListener('pagehide',releaseAll);
  document.addEventListener('visibilitychange',()=>{if(document.hidden)releaseAll();else send('state');});
  setInterval(()=>{
    if (socket?.readyState === WebSocket.OPEN && Date.now() - (last || opened) > 1400) { closed(); socket.close(); }
    if(document.hidden)return;
    if(enabled())for(const f of held.values())send('renew',f);
    send('state');
  },300);
  fetch('examples/index.json', {cache:'no-store'}).then(r => r.json()).then(data => {
    presets = data.examples.map(example => example.panel).filter(Array.isArray);
    if (state && !editing && !held.size) { render(); paint(); }
  }).catch(() => {}); // Manual layout editing also works without the example catalog.
  connect();
})();
