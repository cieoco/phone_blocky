// 開車頁測試：需要 playwright。node tests/check_phone_drive.cjs [截圖路徑]
const fs = require('fs'), path = require('path'), assert = require('assert'), {chromium} = require('playwright');
const html = fs.readFileSync(path.join(__dirname, '../src/PhoneDrivePage.h'), 'utf8').match(/R"html\(([\s\S]*?)\)html"/)[1];
(async () => {
  const b = await chromium.launch({channel: process.env.PW_CHANNEL || 'chrome'});
  const p = await b.newPage({viewport: {width: 375, height: 760}, hasTouch: true});
  const errors = []; p.on('pageerror', e => errors.push(String(e)));
  await p.route('**/*', r => r.fulfill({contentType: 'text/html; charset=utf-8', body: html}));
  await p.addInitScript(() => {
    window.sent = []; window.mute = false; window.opened = 0;
    window.reply = {error: '', why: '', mine: true, armed: true, notice: 0, left: 0, right: 0, rec: false, link: true,
      vision: false, camera: true, card: 1, drive: 3, fault: 0, run: 0, photos: 0};
    window.WebSocket = class { constructor(u) { this.url = u; this.readyState = 0; this.bufferedAmount = 0; ++opened;
      setTimeout(() => { this.readyState = 1; }, 5); }
      send(t) { if (mute) return; sent.push(t);
        if (t === 'R') Object.assign(reply, {rec: true, card: 2, run: 3, photos: 27, drive: 4});
        if (t === 'S') Object.assign(reply, {rec: false, card: 1});
        setTimeout(() => this.onmessage && this.onmessage({data: JSON.stringify(reply)}), 1); }
      close() { this.readyState = 3; this.onclose && this.onclose(); } };
  });
  const text = (id, want) => p.waitForFunction(([i, w]) => document.getElementById(i).textContent.includes(w), [id, want], {timeout: 6000});
  const last = () => p.evaluate(() => sent.filter(x => x[0] === 'D').pop());
  await p.goto('http://car.test/drive');
  await text('s', '可以開車'); assert.equal(await last(), 'D,0,0,1,2');
  const box = await p.locator('#pad').boundingBox(), cx = box.x + box.width / 2, cy = box.y + box.height / 2;
  await p.mouse.move(cx, cy); await p.mouse.down(); await p.mouse.move(cx, cy - 300); await p.waitForTimeout(120);
  assert.equal(await last(), 'D,60,0,1,2');
  await p.mouse.move(cx - 300, cy); await p.waitForTimeout(120);
  assert.equal(await last(), 'D,0,36,1,2');                     // 往左推 = 左轉為正
  const n = await p.evaluate(() => sent.length); await p.waitForTimeout(1000);
  const rate = await p.evaluate(() => sent.length) - n; assert(rate >= 14 && rate <= 22, 'rate ' + rate);
  await p.mouse.up(); await p.waitForTimeout(120); assert.equal(await last(), 'D,0,0,1,2');
  await p.click('#b'); await text('s', '錄影中，27 張'); await text('b', '停止錄影');
  if (process.argv[2]) await p.screenshot({path: process.argv[2]});
  await p.click('#b'); await text('d', '可以錄影或拔卡'); await text('d', '第 3 段存了 27 張');
  await p.click('summary'); await p.selectOption('#l', '2'); await p.check('#ri'); await p.waitForTimeout(120);
  assert.equal(await last(), 'D,0,0,2,-1');                     // 選到同一顆時自動對調
  await p.reload(); await text('s', '可以開車'); assert.equal(await last(), 'D,0,0,2,-1');
  await p.click('#e'); assert((await p.evaluate(() => sent)).includes('E'));
  const set = o => p.evaluate(x => Object.assign(reply, x), o), disabled = () => p.locator('#b').isDisabled();
  await set({card: 3}); await text('d', '請勿拔卡'); assert(await disabled());
  await set({card: 4, fault: 1}); await text('d', '找不到 SD 卡'); assert(!await disabled());
  await set({card: 1, camera: false, vision: true}); await text('d', '辨識程式'); assert(await disabled());
  await set({vision: false}); await text('d', '相機沒有回應');
  await set({armed: false, notice: 1}); await text('d', '剛才斷線');
  await set({mine: false}); await text('s', '另一支手機');
  await set({why: 'program'}); await text('d', '請先停止積木程式');
  await set({why: '', mine: true, armed: true, camera: true});
  await p.evaluate(() => { mute = true; }); await text('s', '連不到車子'); assert(await disabled());
  await p.waitForFunction(() => opened > 1, null, {timeout: 6000});
  await p.evaluate(() => { mute = false; }); await text('s', '可以開車');
  assert(await p.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
  assert.deepEqual(errors, []); console.log('PASS phone drive page'); await b.close();
})().catch(e => { console.error(e); process.exit(1); });
