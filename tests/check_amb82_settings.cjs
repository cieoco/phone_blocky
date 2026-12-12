const assert = require('node:assert/strict');
const fs = require('node:fs');
const {chromium} = require('playwright');

(async () => {
  const browser = await chromium.launch({channel:'chrome'});
  try {
    const page = await browser.newPage({viewport:{width:390,height:844}});
    page.setDefaultTimeout(6000);
    const html = fs.readFileSync('data/set.html','utf8').replace(/\r\n/g,'\n');
    const panel = html.slice(html.lastIndexOf('<style>',html.indexOf('<section id="amb82DirectPanel"')),html.indexOf('  <script>\n    (async function setupModuleAddress'));
    const state = {active:false,stored:false,relay:true,health:'off',rx:32,tx:26,frames:0};
    let conflict = true;
    await page.route('**/*', async route => {
      const req=route.request();
      if (req.url().endsWith('/api/amb82-direct')) {
        if (req.method()==='GET') return route.fulfill({json:state});
        const body = new URLSearchParams(req.postData());
        if (conflict) return route.fulfill({status:409,body:'板上程式占用 GPIO32 或 26'});
        state.stored = body.get('on')==='1';
        return route.fulfill({body:'已儲存'});
      }
      return route.fulfill({contentType:'text/html',body:'<meta charset="utf-8"><style>'+fs.readFileSync('data/board-settings.css','utf8')+'</style><div class="container">'+panel+'</div>'});
    });
    await page.addInitScript(()=>{window.setInterval = fn => {window.poll = fn;};});
    await page.goto('http://board.test/set.html');
    const poll = () => page.evaluate(()=>window.poll());
    const status = () => page.locator('#amb82DirectState').innerText();
    const form=page.locator('#amb82DirectForm');
    await page.locator('#ambRelay').waitFor();
    assert.match(await status(),/主控轉送/);
    await form.locator('select').selectOption('1');
    await poll();
    assert.equal(await form.locator('select').inputValue(),'1');
    assert.ok(await page.locator('#ambDirect').isVisible());
    await form.locator('input').fill('fixture');
    await form.locator('button').click();
    await page.getByText(/板上程式占用/).waitFor();
    assert.equal(state.stored,false);
    conflict=false;
    await form.locator('button').click();
    await page.getByText(/重新上電後改為/).waitFor();
    assert.equal(state.stored,true);
    state.active=true;
    for (const [health,pattern] of Object.entries({uart_error:/UART 初始化失敗/,task_error:/任務啟動失敗/,waiting:/尚未收到/,stale:/逾時/,live:/已收到/})) {
      Object.assign(state,{health,frames:health==='live'?1:0,since_last_ms:24});
      await poll();
      assert.match(await status(),pattern);
    }
    state.relay=state.active=state.stored=false;
    await poll();
    assert.ok(await page.locator('#ambOff').isVisible());
    assert.equal(await page.locator('#ambRelay').isVisible(),false);
    console.log('AMB82 settings: routing, conflict, pending selection and diagnostics PASS');
  } finally { await browser.close(); }
})().catch(err=>{ console.error(err); process.exitCode=1; });
