// Real settings page with a board-timed encoder fixture. Never connects to hardware.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {chromium} = require('playwright');
const {analyze,estimate,speeds} = require('../data/motor-tuning');
const data = path.resolve(__dirname,'../data');

const config = {encoderPPR:360,gearRatio:48,encoderPos:1,kp:2,ki:0,kd:.1,minSpeed:60,maxSpeed:213,
  posCtrlMode:0,posKp:1.5,posKi:0,posKd:.05,posMaxDuty:60,posToleranceDeg:3,holdSettleDeg:2,
  holdKi:1,holdMaxDuty:45,speedFFEnabled:false,speedFFkS:0,speedFFkV:0,speedFFkA:0};

function points(duty) {
  const rpm=(duty-10)*2,tau=.35;
  return Array.from({length:30},(_,i)=>{
    const t=i/10;
    return {t:100*i,v:Math.round(720*rpm/60*(t-tau*(1-Math.exp(-t/tau))))};
  });
}
const result=duty=>({duty,...analyze(speeds(points(duty),720))});
const fit=estimate(result(45),result(75));
assert.ok(Math.abs(fit.kp-.5)<.02 && Math.abs(fit.ki-1.43)<.12);
assert.ok(Math.abs(fit.speedFFkS-.1)<.01 && Math.abs(fit.speedFFkV-.005)<.0002);
assert.throws(()=>estimate(result(45),result(45)));
assert.throws(()=>estimate({...result(45),tau:null},{...result(75),tau:null}));
assert.throws(()=>analyze(speeds(points(10),720)));
assert.throws(()=>speeds([{t:0,v:0},{t:0,v:3}],720));

(async()=>{
  const browser=await chromium.launch({channel:'chrome'});
  try{
    const page=await browser.newPage({viewport:{width:390,height:840}});
    let board={...config}, run, denyStart=false, denySave=false, interrupted=false, stale=false;
    const writes=[], starts=[], errors=[];
    page.on('pageerror',e=>errors.push(e.message));
    page.on('dialog',d=>d.accept());
    await page.route('http://board.test/**',async route=>{
      const req=route.request(),url=new URL(req.url()),key=url.pathname;
      const json=obj=>route.fulfill({json:obj});
      if(key==='/api/motor/pid'&&req.method()==='GET')return json(board);
      if(key==='/api/motor/sysid'){
        const b=req.postDataJSON();
        if(denyStart)return route.fulfill({status:409,body:'請先收回配件'});
        if(b.start){starts.push(b);run={start:Date.now(),duty:b.voltage};}else interrupted=true;
        return json({ok:true});
      }
      if(key==='/api/motor/sysid/results'){
        const n=stale?30:Math.min(30,1+Math.floor((Date.now()-run.start)/100));
        return json({results:points(run.duty).slice(0,n)});
      }
      if(key==='/api/motor/pid/apply'||key==='/api/motor/pid'){
        if(denySave)return route.fulfill({status:500,body:'NVS 寫入失敗'});
        const b=req.postDataJSON();writes.push([key,b]);board={...b};delete board.adminPassword;
        return json({ok:true});
      }
      if(key.startsWith('/api/'))return json({});
      const filename=path.join(data,key==='/'?'index.html':key.slice(1));
      if(key==='/motor-tuning.html'){
        // Substitute a test-only password in the existing manual save guard.
        const html=fs.readFileSync(filename,'utf8').replace(/(function motorSavePassword\(statusId\) \{[\s\S]*?if \(pwd !== )'[^']+'/, "$1'fixture'");
        return route.fulfill({contentType:'text/html; charset=utf-8',body:html});
      }
      return fs.existsSync(filename)?route.fulfill({path:filename}):route.fulfill({status:404});
    });
    await page.goto('http://board.test/');
    await page.getByRole('link',{name:/連線與板子設定/}).click();
    assert.equal(new URL(page.url()).pathname,'/set.html');
    assert.equal(await page.locator('#sysid_btn, #pid_kp').count(),0);
    await page.locator('#enableWifi').uncheck();
    assert.equal(await page.locator('#settingsForm').getAttribute('action'),'/setnameonly');
    await page.locator('#enableName').uncheck();
    assert.ok(await page.locator('#submitBtn').isDisabled());
    await page.locator('#enableWifi').check();
    assert.ok(await page.locator('#submitBtn').isEnabled());
    await page.goto('http://board.test/set.html#motor-tuning');
    await page.waitForURL('**/motor-tuning.html');
    await page.getByRole('button',{name:/回首頁/}).click();
    await page.getByRole('link',{name:/馬達調校/}).click();
    assert.equal(new URL(page.url()).pathname,'/motor-tuning.html');
    assert.equal(await page.locator('#settingsForm, #moduleAddressPanel').count(),0);
    assert.equal(await page.locator('#pid_kp').isVisible(),false);
    await page.locator('#advanced-tuning summary').click();
    assert.ok(await page.locator('#pid_kp').isVisible());
    await page.locator('#advanced-tuning summary').click();
    assert.ok(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
    const id=name=>page.locator('#'+name);
    await id('sysid_btn').click();
    await page.waitForFunction(()=>document.querySelector('#tune-chart polyline') && document.querySelector('#tune-inputs').disabled);
    await page.waitForFunction(()=>!document.querySelector('#tune-inputs').disabled);
    assert.equal(await id('sysid_voltage').inputValue(),'75');
    assert.match(await id('sysid_results').inputValue(),/Time\(ms\), Ticks/);
    await id('sysid_btn').click();
    await id('tune-apply').waitFor({state:'visible'});
    assert.equal(await page.locator('#tune-chart polyline').count(),2);
    assert.equal(starts.length,2);assert.equal(writes.length,0);
    await id('tune-apply').click();
    await id('tune-save').waitFor({state:'visible'});
    assert.equal(writes[0][1].maxSpeed,213);assert.equal(writes[0][1].posKp,1.5);
    await id('adminPassword').fill('invalid'); await id('tune-save').click();
    await page.getByText('請在下方確認管理密碼。',{exact:true}).waitFor(); assert.equal(writes.length,1);
    await id('adminPassword').fill('fixture');
    denySave=true;await id('tune-save').click();
    await page.getByText('NVS 寫入失敗',{exact:true}).waitFor();
    denySave=false;await id('tune-save').click();
    await page.getByText(/板上已確認保存/).waitFor();
    await id('sysid_motor').selectOption('4');
    assert.equal(await id('tune-apply').isVisible(),false);
    denyStart=true;await id('sysid_btn').click();await page.getByText('請先收回配件',{exact:true}).waitFor();
    denyStart=false;await id('sysid_btn').click();await id('tune-stop').click();
    await page.waitForFunction(()=>!document.getElementById('tune-inputs').disabled);
    assert.ok(interrupted);assert.equal(await id('tune-apply').isVisible(),false);
    stale=true;await id('sysid_btn').click();await page.getByText(/未在時限內收到完整三秒資料/).waitFor();
    assert.equal(await id('tune-apply').isVisible(),false);
    assert.deepEqual(errors,[]);
    console.log('PASS model fit, live curves, separate tests, preservation, save failure, switching motor, cancel, stale samples and ownership rejection');
  }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
