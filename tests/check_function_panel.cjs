// Drive the actual phone UI with a board directory and a simulated WebSocket.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { chromium } = require('playwright');
(async () => {
  const browser = await chromium.launch({channel:'chrome'});
  try {
    const page = await browser.newPage({viewport:{width:360,height:780}});
    const state = {board:'class-car', epoch:1, run:true, host:false, functions:[
      {idx:0,id:41,type:8,name:'送料',value:0}, {idx:1,id:42,type:8,name:'夾爪',value:0},
      {idx:2,id:43,type:89,name:'速度',value:0}, {idx:3,id:44,type:6,name:'限位',value:1}
    ]};
    const writes=[], errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    await page.route('http://board/**',route=>{
      const name=new URL(route.request().url()).pathname.slice(1);
      if(name==='api/panel-info')return route.fulfill({json:{supported:true}});
      const file=path.join(__dirname,'../data',name);
      if(name==='blockly.min.js')return route.fulfill({contentType:'text/javascript',body:require('node:zlib').gunzipSync(fs.readFileSync(file+'.gz'))});
      if(!fs.existsSync(file))return route.fulfill({status:404,body:''});
      return route.fulfill({body:fs.readFileSync(file),contentType:name.endsWith('.js')?'text/javascript':'text/html; charset=utf-8'});
    });
    await page.routeWebSocket('**/panel-ws',ws=>ws.onMessage(raw=>{
      const m=JSON.parse(raw);
      if(m.op==='state')return ws.send(JSON.stringify(state));
      writes.push(m);
      assert.equal(m.epoch,state.epoch);
      const f=state.functions.find(f=>f.id===m.id);
      assert.equal(m.type,f.type); assert.equal(m.idx,f.idx);
      if(m.op==='toggle')f.value=1-f.value;
      if(m.op==='slider')f.value=m.value;
      if(m.op==='hold')f.value=1;
      if(m.op==='release')f.value=0;
    }));
    await page.goto('http://board/index.html'); await page.getByRole('link',{name:/自訂遙控面板/}).click();
    await page.getByRole('button',{name:'編輯版面'}).click();
    const forms=page.locator('fieldset.setting');
    for(const [i,kind] of ['hold','toggle','slider','lamp'].entries()){
      const form=forms.nth(i);
      if(i===3)assert.deepEqual(await form.getByLabel('元件').locator('option').evaluateAll(es=>es.map(e=>e.value)),['off','lamp']);
      await form.getByLabel('元件').selectOption(kind);
      await form.getByLabel('位置').selectOption(i%2?'right':'left');
    }
    await forms.nth(2).getByLabel('最小值').fill('-100');
    await page.getByRole('button',{name:'儲存版面'}).click();
    for(const viewport of [{width:320,height:720},{width:780,height:360}]) {
      await page.setViewportSize(viewport);
      const [l,r]=await Promise.all(['#left','#right'].map(s=>page.locator(s).boundingBox()));
      assert.ok(l.x+l.width<=r.x && r.x+r.width<=viewport.width && l.y===r.y);
      assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),true);
    }
    const hold=page.getByRole('button',{name:'送料'}), toggle=page.getByRole('button',{name:'夾爪'});
    await hold.focus(); await page.keyboard.down('Space');
    await page.waitForFunction(()=>document.querySelector('#left button').classList.contains('on'));
    await page.waitForTimeout(350);
    await page.keyboard.up('Space');
    await page.waitForFunction(()=>!document.querySelector('#left button').classList.contains('on'));
    assert.ok(writes.some(m=>m.op==='renew') && writes.some(m=>m.op==='release'));
    const rect = await hold.boundingBox();
    await page.mouse.move(rect.x + rect.width/2, rect.y + rect.height/2); await page.mouse.down();
    await page.waitForFunction(()=>document.querySelector('#left button').classList.contains('on'));
    await hold.evaluate(btn=>btn.dispatchEvent(new PointerEvent('pointercancel',{pointerId:1})));
    await page.waitForFunction(()=>!document.querySelector('#left button').classList.contains('on'));
    await page.mouse.up();
    await toggle.click(); await page.waitForFunction(()=>document.querySelector('#right button').getAttribute('aria-pressed')==='true');
    await toggle.click(); await page.waitForFunction(()=>document.querySelector('#right button').getAttribute('aria-pressed')==='false');
    const slider=page.getByRole('slider',{name:'速度'});
    await slider.fill('-42'); await page.waitForFunction(()=>document.querySelector('#left input').value==='-42');
    await page.waitForTimeout(150);
    assert.ok(writes.some(m=>m.op==='slider' && m.value===-42));
    assert.equal(await page.locator('#right .lamp.on').count(),1);
    await page.reload(); await hold.waitFor(); assert.equal(writes.filter(m=>m.op==='slider').length,1);
    state.host=true;
    await page.waitForFunction(()=>document.getElementById('status').textContent.includes('主控使用中'));
    assert.ok(await hold.isDisabled() && await toggle.isDisabled() && await slider.isDisabled());
    state.host=false;state.run=false;
    await page.waitForFunction(()=>document.getElementById('status').textContent.includes('執行含公開功能'));
    assert.ok(await hold.isDisabled());
    state.epoch++;state.functions=[];
    await page.waitForFunction(()=>document.getElementById('empty').textContent.includes('沒有公開功能'));
    assert.ok(await page.locator('#vision').isHidden());
    state.epoch++; state.run=true;
    state.functions=[
      {idx:0,id:91,type:6,name:'看到色標',value:0},
      {idx:1,id:92,type:8,name:'手動夾取',value:0},
      {idx:2,id:93,type:8,name:'自動夾取',value:0}
    ];
    const vision = page.locator('#vision');
    for (const [mode,found,message] of [
      ['waiting',false,'尚未收到有效資料'],['color',false,'已收到色標資料 · 未看到目標'],
      ['color',true,'已收到色標資料 · 看到目標'],['stale',false,'資料已逾時'],
      ['tag',false,'已收到AprilTag資料'],['objects',true,'已收到物件資料']
    ]) {
      state.vision={mode,found};
      state.functions[0].value=Number(mode==='color' && found);
      await page.waitForFunction(s=>document.getElementById('vision').textContent.includes(s),message);
      assert.ok(await vision.isVisible());
      assert.equal(await page.locator('#left .lamp.on').count(),state.functions[0].value);
    }
    state.vision={source:'uart',mode:'stale',found:false};
    await page.waitForFunction(()=>document.getElementById('vision').textContent.includes('D21 → 本板 GPIO4'));
    await page.getByRole('button',{name:'手動夾取'}).waitFor();
    await page.getByRole('button',{name:'自動夾取'}).click();
    await page.waitForFunction(()=>document.querySelector('#right button[aria-pressed="true"]'));
    assert.ok(writes.some(m=>m.op==='toggle' && m.id===93));
    assert.deepEqual(errors,[]);
    await page.goto('http://board/blockly.html');
    const loaded = await page.evaluate(async () => {
      const xml=await (await fetch('examples/67-amb82-color-gripper.xml')).text();
      loadXmlIntoWorkspace(xml);
      return buildProgJson(parseWorkspaceToIR(workspace),workspace);
    });
    assert.equal(loaded.functions.length,3);
    assert.deepEqual(loaded.loop[1].else,[{cmd:'servo',ch:1,deg:90}]);
    assert.ok(JSON.stringify(loaded.loop[1].condition).includes('"field":"colorFresh"'));
    const cfg = {active:'host',stored:'host'};
    await page.route('**/api/vision-source',route=>{
      if (route.request().method()==='GET') return route.fulfill({json:cfg});
      const form=new URLSearchParams(route.request().postData());
      assert.equal(form.get('adminPassword'),'test'); cfg.stored=form.get('source');
      return route.fulfill({body:'已儲存，下次開機套用'});
    });
    await page.goto('http://board/set.html');
    const settings=page.locator('#visionSourceForm');
    await settings.getByRole('combobox').selectOption('uart');
    await settings.getByLabel('管理密碼').fill('test');
    await settings.getByRole('button',{name:'儲存來源'}).click();
    await page.getByText('已儲存，下次開機套用').waitFor();
    assert.match(await page.locator('#visionActive').innerText(),/主控 I²C/);
    cfg.active=cfg.stored; await page.reload();
    await page.getByText('目前生效：相機 UART 直連').waitFor();
    console.log('PASS: direct UART settings and source-specific diagnostics');
    console.log('PASS: AMB82 status, gripper preset and real Blockly XML import');
    console.log('PASS: four public-function controls, directory permissions, saved layout, portrait/landscape, ownership and program changes');
  } finally { await browser.close(); }
})().catch(e=>{console.error(e);process.exitCode=1;});
