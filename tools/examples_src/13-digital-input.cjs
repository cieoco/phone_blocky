'use strict';
const d = require('./_dsl.cjs');
module.exports = {
  meta: {id: '13-digital-input', name: '數位輸入控制舵機',
    desc: '舵機從 90° 開始。GPIO 15 開關按下（接 GND）時轉到 0°，放開回到 90°。',
    hw: 'S1（GPIO 5）+ 開關（GPIO 15 ↔ GND）', level: '基礎', series: 'C'},
  setup: [
    d.note('INPUT_PULLUP = 腳位內建上拉：沒按讀到 1，按下（接到 GND）讀到 0，不用外接電阻。',
      d.pinMode(15, 'INPUT_PULLUP'), {w: 290, h: 100}),
    d.servo(1, 90)
  ],
  loop: [
    d.note('按下是 0，所以條件寫「= 0」。GPIO 15 開機時不要按住開關。',
      d.ifElse(d.eq(d.digitalRead(15), 0), [d.servo(1, 0)], [d.servo(1, 90)]),
      {w: 270, h: 90}),
    d.delay(50)
  ]
};
