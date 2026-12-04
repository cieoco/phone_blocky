// Requires Playwright and installed Chrome. All requests stay in local fixtures.
// Accessory owner bar (data/accessory_owner.js): hidden without a host, offers
// "交給主控" when a host is present, locks joystick sliders while the host owns,
// explains refusals, and stays out of the way on firmware without the API.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {chromium} = require('playwright');
const root = path.resolve(__dirname, '..');

(async () => {
  const browser = await chromium.launch({channel:'chrome', headless:true});
  try {
    const page = await browser.newPage({viewport:{width:390, height:800}});
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    let state = {supported:true, owner:'local', host_present:false, match:false};
    let reply = {status:200, json:{ok:true}};
    const posts = [];
    await page.addInitScript(() => {
      window.WebSocket = class extends EventTarget {
        static OPEN=1; static CONNECTING=0; static CLOSED=3;
        readyState=0; send() {} close() { this.readyState=3; }
      };
    });
    await page.route('**/*', async route => {
      const request = route.request();
      const url = new URL(request.url());
      if (url.pathname === '/api/accessory-owner') {
        if (request.method() === 'POST') {
          posts.push(JSON.parse(request.postData()));
          return route.fulfill(reply);
        }
        return state ? route.fulfill({json:state}) : route.fulfill({status:404, body:''});
      }
      if (url.pathname.startsWith('/api/')) return route.fulfill({status:404, body:''});
      const file = path.resolve(root, 'data', decodeURIComponent(url.pathname).replace(/^\//, '') || 'index.html');
      if (!file.startsWith(path.join(root, 'data')) || !fs.existsSync(file)) return route.fulfill({status:404, body:''});
      const type = {'.html':'text/html; charset=utf-8', '.js':'text/javascript', '.css':'text/css'}[path.extname(file)] || 'application/octet-stream';
      return route.fulfill({body:fs.readFileSync(file), contentType:type});
    });
    const bar = '#accessoryOwnerBar';
    const shown = () => page.evaluate(sel => getComputedStyle(document.querySelector(sel)).display !== 'none', bar);
    const wait = () => page.waitForTimeout(1700);

    await page.goto('http://blocky.test/joy.html');
    await page.waitForSelector(bar, {state:'attached'});
    assert.equal(await shown(), false, 'no host: bar hidden');

    state = {...state, host_present:true}; await wait();
    assert.equal(await shown(), true);
    assert.equal(await page.innerText(`${bar} button`), '交給主控');
    await page.click(`${bar} button`);
    assert.deepEqual(posts.at(-1), {owner:'host'});

    state = {...state, owner:'host'}; await wait();
    assert.equal(await page.innerText(`${bar} button`), '收回');
    assert.match(await page.innerText(bar), /配件已交給主控/);
    const lockedSliders = await page.evaluate(() => [...document.querySelectorAll('input[type=range]')].every(el => el.disabled));
    assert.equal(lockedSliders, true, 'joystick page sliders locked while host owns');

    state = {...state, match:true}; await wait();
    assert.equal(await page.evaluate(sel => document.querySelector(`${sel} button`).disabled, bar), true);
    assert.equal(await page.innerText(`${bar} button`), '任務進行中');

    state = {...state, match:false}; reply = {status:409, json:{ok:false, error:'host_absent'}}; await wait();
    await page.click(`${bar} button`);
    await page.waitForTimeout(200);
    assert.match(await page.innerText(bar), /主控沒有連線/);
    assert.deepEqual(posts.at(-1), {owner:'local'});

    state = {...state, owner:'local', host_present:false}; await page.waitForTimeout(4500);
    assert.equal(await shown(), false);
    const unlocked = await page.evaluate(() => [...document.querySelectorAll('input[type=range]')].every(el => !el.disabled));
    assert.equal(unlocked, true, 'sliders restored after reclaim');

    state = {...state,owner:'host',host_present:true};
    await page.goto('http://blocky.test/motor-tuning.html');
    await page.waitForFunction(()=>document.getElementById('sysid_btn')?.disabled);
    state = {...state,owner:'local'}; await wait();
    assert.equal(await page.locator('#sysid_btn').isDisabled(),false);
    state = null; await wait();
    assert.equal(await shown(), false, 'old firmware: no bar');
    assert.deepEqual(errors, []);
    console.log('accessory_owner.js: hidden/offer/hand-over/lock/match/refusal/reclaim/old firmware PASS');
  } finally {
    await browser.close();
  }
})().catch(e => { console.error(e); process.exit(1); });
