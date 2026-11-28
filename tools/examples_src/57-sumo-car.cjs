'use strict';
const d = require('./_dsl.cjs');

// Emit ordinary motor blocks so students can read and edit each wheel direction.
function wheels(left, right) {
  return [left, right].map((duty, index) =>
    d.pwm(index + 1, duty < 0 ? 'BACKWARD' : 'FORWARD', Math.abs(duty)));
}

const distance = () => d.getVar('距離cm');
module.exports = {
  meta: {id:'57-sumo-car', name:'自主相撲小車',
    desc:'在場內慢轉搜尋，前方 30 cm 內有紙盒就前進，碰到黑線則退回轉向。先測場內與黑線讀值，再調整紅外線門檻。',
    hw:'Blockly 板 M1 左輪、M2 右輪；朝下紅外線類比 GPIO32；朝前超音波 Trig 2、Echo 33',
    level:'進階', series:'E'},
  setup: [d.stop(0)],
  loop: [
    d.note('預設黑線讀值大於 2000。依硬體檢測調整門檻；若黑線比場內低，將大於改成小於。',
      d.ifElse(d.gt(d.irAnalog(32), 2000),
        [d.stop(0), ...wheels(-25, -25), d.delay(200), ...wheels(25, -25), d.delay(180), d.stop(0)],
        [d.setVar('距離cm', d.ultrasonic(2, 33)),
         d.ifElse(d.and(d.gt(distance(), 0), d.lte(distance(), 30)),
           wheels(30, 30), wheels(22, -22))])),
    d.delay(30)
  ]
};
