// 開車頁測試：需要 playwright。node tests/check_phone_drive.cjs [截圖路徑]
const fs = require('fs'), path = require('path'), assert = require('assert'), {chromium} = require('playwright');
const html = fs.readFileSync(path.join(__dirname, '../src/PhoneDrivePage.h'), 'utf8').match(/R"html\(([\s\S]*?)\)html"/)[1];
(async () => {
  const b = await chromium.launch({channel: process.env.PW_CHANNEL || 'chrome'});
  const p = await b.newPage({viewport: {width: 375, height: 760}, hasTouch: true});
  const errors = []; p.on('pageerror', e => errors.push(String(e)));
  await p.route('**/*', r => r.fulfill({contentType: 'text/html; charset=utf-8', body: html}));
  await p.addInitScript(() => {
    window.sent = []; window.mute = false; window.opened = 0; window.raw = []; window.stuck = 0; window.socks = [];
    window.reply = {error: '', why: '', mine: true, armed: true, notice: 0, left: 0, right: 0, rec: false, link: true,
      vision: false, camera: true, card: 1, drive: 3, fault: 0, run: 0, photos: 0, lm: -3, rm: -4,
      can: true, auto: 0, an: 0, ae: 0, label: 4, conf: 0};
    window.WebSocket = class { constructor(u) { this.url = u; this.readyState = 0; this.bufferedAmount = 0; this.no = ++opened; socks.push(this);
      setTimeout(() => { this.readyState = 1; this.onopen && this.onopen(); }, 5); }
      send(t) { if (mute || this.no === stuck) return; raw.push([this.no, t]); if (t[0] === 'H') return;
        if (!'MT'.includes(t[0])) { t = t.replace(/,\d+$/, ''); if (t[0] !== 'D' && sent[sent.length - 1] === t) return; }
        sent.push(t);
        reply.error = '';
        if (t[0] === 'M') { if (window.saveFails) reply.error = 'save'; else [reply.lm, reply.rm] = t.slice(2).split(',').map(Number); }
        if (t[0] === 'A') reply.auto = +t.slice(2) ? 1 : 0;
        if (t === 'E') reply.auto = 0;
        if (t === 'R') Object.assign(reply, {rec: true, card: 2, run: 3, photos: 27, drive: 4});
        if (t === 'S') Object.assign(reply, {rec: false, card: 1});
        setTimeout(() => this.onmessage && this.onmessage({data: JSON.stringify(reply)}), 1); }
      close() { this.readyState = 3; this.onclose && this.onclose(); } };
  });
  const text = (id, want) => p.waitForFunction(([i, w]) => document.getElementById(i).textContent.includes(w), [id, want], {timeout: 6000});
  const last = () => p.evaluate(() => sent.filter(x => x[0] === 'D').pop());
  await p.goto('http://car.test/drive');
  await text('s', '可以開車'); assert.equal(await last(), 'D,0,0');
  const wheels = () => p.evaluate(() => [l.value, li.checked, r.value, ri.checked].join());
  assert.equal(await wheels(), '3,true,4,true');
  // 兩根手指同時操作：以 pointer 事件模擬。
  const touch = (sel, type, id, dx, dy) => p.evaluate(([sel, type, id, dx, dy]) => {
    const e = document.querySelector(sel), b = e.getBoundingClientRect(); e.setPointerCapture = () => {};
    e.dispatchEvent(new PointerEvent(type, {pointerId: id, clientX: b.left + b.width / 2 + dx, clientY: b.top + b.height / 2 + dy, bubbles: true}));
  }, [sel, type, id, dx, dy]);
  await touch('#w', 'pointerdown', 2, -300, 0); await p.waitForTimeout(120);
  assert.equal(await last(), 'D,0,100');                        // 只打方向：油門為 0
  await touch('#t', 'pointerdown', 1, 0, 0); await touch('#t', 'pointermove', 1, 0, -300); await p.waitForTimeout(120);
  assert.equal(await last(), 'D,60,100');                       // 往左為正
  await touch('#w', 'pointermove', 2, 300, 0); await touch('#t', 'pointermove', 2, 0, 300); await p.waitForTimeout(120);
  assert.equal(await last(), 'D,60,-100');                      // 別根手指不影響油門
  if (process.argv[3]) await p.screenshot({path: process.argv[3]});
  await touch('#t', 'pointermove', 1, 0, 300); await touch('#w', 'pointerup', 2, 0, 0); await p.waitForTimeout(120);
  assert.equal(await last(), 'D,-60,0');
  const n = await p.evaluate(() => sent.length); await p.waitForTimeout(1000);
  const rate = await p.evaluate(() => sent.length) - n; assert(rate >= 14 && rate <= 22, 'rate ' + rate);
  await touch('#t', 'pointercancel', 1, 0, 0); await p.waitForTimeout(120); assert.equal(await last(), 'D,0,0');
  await p.click('#b'); await text('s', '錄影中，27 張'); await text('b', '停止錄影');
  if (process.argv[2]) await p.screenshot({path: process.argv[2]});
  await p.click('#b'); await text('d', '可以錄影或拔卡'); await text('d', '第 3 段存了 27 張');
  await p.click('summary:has-text("輪子設定")'); const sentM = () => p.evaluate(() => sent.filter(x => x[0] === 'M').pop());
  await p.selectOption('#l', '4'); assert.equal(await sentM(), 'M,-4,-3');   // 選到同一顆時自動對調
  await p.waitForTimeout(150); await p.uncheck('#ri'); assert.equal(await sentM(), 'M,-4,3');
  await p.waitForTimeout(150); assert.equal(await wheels(), '4,true,3,false');
  await p.evaluate(() => { saveFails = true; }); await p.uncheck('#li'); await text('we', '沒有存成功');
  await p.waitForTimeout(150); assert.equal(await wheels(), '4,true,3,false');   // 顯示車上實際的設定
  await p.reload(); await text('s', '可以開車'); assert.equal(await wheels(), '3,true,4,true');   // 不看手機裡的舊設定
  await p.click('#e'); assert((await p.evaluate(() => sent)).includes('E'));
  const set = o => p.evaluate(x => Object.assign(reply, x), o), disabled = () => p.locator('#b').isDisabled();
  // 手機時間（當地時間）
  const clock = await p.evaluate(() => [+sent.find(x => x[0] === 'T').slice(2), Date.now() / 1000 - new Date().getTimezoneOffset() * 60]);
  assert(Math.abs(clock[0] - clock[1]) < 60, 'clock');
  // 自動駕駛：等相機、行駛中、停車、錯誤原因
  const autoOff = () => p.locator('#a').isDisabled();
  await p.waitForTimeout(150); assert(!await autoOff());
  await p.evaluate(() => { q.value = 100; q.oninput(); }); assert.equal(await p.textContent('#av'), '100%');
  await p.evaluate(() => { q.value = 25; q.oninput(); }); await p.click('#a'); await text('s', '相機準備中');
  assert((await p.evaluate(() => sent)).includes('A,25')); assert(await autoOff() && await disabled());
  await set({auto: 2, label: 2, conf: 83}); await text('s', '自動駕駛中'); await text('d', '微左，信心 83%');
  assert.equal(await last(), 'D,0,0');                          // 行駛中一直送心跳
  if (process.argv[4]) await p.screenshot({path: process.argv[4]});
  await p.click('#e'); await text('s', '可以開車');
  await set({an: 3, ae: 2}); await text('d', '沒有模型檔'); await set({an: 2, ae: 0}); await text('d', '沒有新的結果');
  await set({an: 0, can: false}); await p.waitForTimeout(700); assert(await autoOff()); await set({can: true});
  await set({card: 3}); await text('d', '請勿拔卡'); assert(await disabled());
  await set({card: 4, fault: 1}); await text('d', '找不到 SD 卡'); assert(!await disabled());
  await set({card: 1, camera: false, vision: true}); await text('d', '辨識程式'); assert(await disabled());
  await set({vision: false}); await text('d', '相機沒有回應');
  await set({armed: false, notice: 1}); await text('d', '剛才斷線');
  await set({mine: false}); await text('s', '另一支手機'); assert(await p.locator('#l').isDisabled());
  await set({why: 'program'}); await text('d', '請先停止積木程式');
  await set({why: '', mine: true, armed: true, camera: true});
  await p.evaluate(() => { mute = true; }); await text('s', '連不到車子'); assert(await disabled());
  await p.waitForFunction(() => opened > 1, null, {timeout: 6000});
  await p.evaluate(() => { mute = false; }); await text('s', '可以開車');
  // 每個方向的張數。相機的順序是左、右、微左、微右、直走
  assert(!await p.isVisible('#v'));                             // 舊相機程式不送
  const names = () => p.evaluate(() => [...document.querySelectorAll('#vb span:nth-child(4n+1)')].map(x => x.textContent).join());
  await set({cov: [5, 0, 12, 3, 40, 29, 30, 199, 200, 900, 1]}); await text('vt', '還不能訓練，請先補：左（差 1 張）。');
  assert.equal(await names(), '左,微左,直走,微右,右'); await text('vb', '29 張不夠'); await text('vb', '199 張可再補');
  await text('vb', '200 張足夠'); await text('vn', '這一段：左 5、微左 12、直走 40、微右 3、右 0。');
  if (process.argv[6]) await p.screenshot({path: process.argv[6], fullPage: true});
  await set({cov: [5, 0, 12, 3, 40, 30, 30, 200, 200, 900, 1]}); await text('vt', '建議再補：左、右。');
  await set({cov: [5, 0, 12, 3, 40, 200, 200, 200, 200, 900, 1]}); await text('vt', '都足夠');
  await set({cov: [5, 0, 12, 3, 40, 900, 900, 900, 900, 900, 0]}); await text('vn', '還沒讀完'); await text('vb', '5 張不夠');
  assert.equal(await p.textContent('#vt'), '');                 // 總數還不知道時，不說能不能訓練
  await set({card: 4}); await p.waitForTimeout(700); assert(!await p.isVisible('#v')); await set({card: 1, cov: null});
  await p.click('#k summary'); await p.check('#k label:nth-of-type(2) input'); await text('kc', '1/4');
  await p.reload(); await text('s', '可以開車'); await text('kc', '1/4');
  await p.click('#k summary'); await p.click('#kr'); await text('kc', '0/4');
  // 停車原因：重新開機、基地台斷線、命令晚到要分得出來
  const first = () => p.evaluate(() => { show(); return h.textContent.split('\n')[0]; });
  await set({up: 100, rr: 1, rssi: -72, direct: false, wd: 0, lost: 0, gap: 50, hl: 0, heap: 120, low: 90, an: 0}); await p.waitForTimeout(150);
  await set({lost: 1, gap: 900}); await text('d', '手機的命令晚到 0.9 秒，訊號 -72 dBm'); await p.waitForTimeout(150);
  await set({wd: 1, lost: 2}); await p.waitForTimeout(150); assert((await first()).includes('基地台斷線'));
  await set({up: 2, rr: 9, wd: 0, lost: 0}); await p.waitForTimeout(150); assert((await first()).includes('重新開機（電壓不足）'));
  await set({hl: 1}); await p.waitForTimeout(150); assert((await first()).includes('其他網頁'));
  await set({an: 2}); await p.waitForTimeout(150); assert((await first()).includes('沒有新的結果')); await set({an: 0});
  const count = await p.evaluate(() => logs.length); await p.waitForTimeout(500);
  assert.equal(await p.evaluate(() => logs.length), count);     // 沒有新事件就不再記
  await p.evaluate(() => drop('測試')); await p.evaluate(() => connect()); await p.waitForTimeout(200);
  assert((await first()).includes('測試')); assert((await p.evaluate(() => g.textContent)).includes('弱'));
  // 兩條連線：同一個編號、駕駛命令輪流送、停車兩條都送、序號遞增
  await p.reload(); await text('s', '可以開車'); await p.waitForTimeout(300);
  await p.evaluate(() => { raw.length = 0; }); await p.click('#e'); await p.waitForTimeout(300);
  const raw = await p.evaluate(() => raw), of = k => raw.filter(x => x[1][0] === k);
  assert.equal(new Set(of('D').map(x => x[0])).size, 2); assert.equal(new Set(of('E').map(x => x[0])).size, 2);
  assert.equal(new Set(of('E').map(x => x[1])).size, 1);
  const seqs = of('D').map(x => +x[1].split(',')[3]); assert(seqs.every((v, i) => !i || v > seqs[i - 1]));
  // 一條卡住：畫面不變、命令不斷，只換掉那一條
  const before = await p.evaluate(() => { stuck = 1; raw.length = 0; return [logs.length, opened]; });
  await p.waitForTimeout(3500); assert.equal(await p.textContent('#s'), '可以開車');
  assert(await p.evaluate(() => raw.length) >= 30);
  assert.deepEqual(await p.evaluate(() => [logs.length, opened, socks[0].readyState, socks[1].readyState]), [before[0], before[1] + 1, 3, 1]);
  // 舊的回應晚到不會蓋掉新的
  await p.evaluate(() => { reply.t = 50000; }); await p.waitForTimeout(200);
  await p.evaluate(() => links[0].w.onmessage({data: JSON.stringify({...reply, t: 49000, why: 'program'})})); assert.equal(await p.evaluate(() => st.why), '');
  // 連線方式
  await p.evaluate(() => { window.posts = []; window.fetch = async (u, o) => { if (o) { posts.push(String(o.body)); return {ok: !window.refuse, status: window.refuse || 200}; }
    return {json: async () => ({direct: false, channel: 0, using: 6, name: '', next: 'CAR-1A2B'})}; }; n.open = true; });
  await text('nn', '頻道 6'); assert(!await p.isVisible('#nc'));
  await p.selectOption('#nd', '1'); await text('nh', 'CAR-1A2B'); await text('nh', '192.168.4.1/drive'); await p.selectOption('#nc', '11');
  await p.evaluate(() => { refuse = 409; }); await p.click('#ns'); await text('ne', '請先停下來'); assert(!await p.isDisabled('#ns'));
  await p.evaluate(() => { refuse = 0; }); await p.click('#ns'); await text('ne', '正在重新開機');
  assert.deepEqual(await p.evaluate(() => posts), ['direct=1&channel=11', 'direct=1&channel=11']);
  if (process.argv[5]) await p.screenshot({path: process.argv[5], fullPage: true});
  for (const [width, height] of [[320, 560], [375, 760], [812, 375]]) {
    await p.setViewportSize({width, height});
    assert(await p.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'width ' + width);
  }
  assert.deepEqual(errors, []); console.log('PASS phone drive page'); await b.close();
})().catch(e => { console.error(e); process.exit(1); });
