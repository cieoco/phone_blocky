'use strict';
const d = require('./_dsl.cjs');

// An ordinary ±100 slider cannot accidentally enable both position controllers.
const enableCode = 5900;
const released = 181; // outside the permitted target range
const setup = [d.stop(0)];
for (let slot = 0; slot <= 6; slot++) {
  setup.push(d.funcDeclare(slot, 'ANALOG', true));
  setup.push(d.funcSet(slot, slot === 4 || slot === 5 ? 90 : 0));
}

const updateAngles = [];
const releaseAngles = [];
for (const motor of [3, 4]) {
  const previous = 'M' + motor + '上次目標';
  const target = 'M' + motor + '目標';
  setup.push(d.zero(motor), d.setVar(previous, released));
  updateAngles.push(
    d.setVar(target, d.constrain(d.funcGet(motor - 1), -180, 180)),
    d.ifThen(d.neq(d.getVar(target), d.getVar(previous)), [
      d.moveTo(motor, d.getVar(target)),
      d.setVar(previous, d.getVar(target))
    ])
  );
  releaseAngles.push(d.ifThen(d.neq(d.getVar(previous), released), [
    d.stop(motor), d.setVar(previous, released)
  ]));
}
setup.push(d.servo(1, 90), d.servo(2, 90));

module.exports = {
  meta: {id: '59-i2c-six-angles', name: '六路整合：M3、M4 編碼器角度',
    desc: '執行時將 M3、M4 現在的位置設為 0°。主控選「範例 59 角度版面」，設定目標後打開定位開關。關閉開關會放開兩軸。',
    hw: 'esp32dev_i2c；M3、M4 需接編碼器，S1、S2 起始 90°', level: '進階', series: 'F'},
  setup,
  loop: [
    d.note('功能 6 由主控的定位開關控制。開啟時功能 2、3 是目標角度，包含 0°。',
      d.ifElse(d.eq(d.funcGet(6), enableCode), updateAngles, releaseAngles)),
    ...[1, 2].map(motor => d.pwm(motor, 'FORWARD', d.constrain(d.funcGet(motor - 1), -100, 100))),
    ...[1, 2].map(ch => d.servo(ch, d.constrain(d.funcGet(ch + 3), 0, 180))),
    d.delay(50)
  ]
};
