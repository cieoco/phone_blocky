'use strict';
const d = require('./_dsl.cjs');

// Two driven wheels: M3 left, M4 right (both have encoders). A signed value in the
// FORWARD power slot drives backwards when negative.
const tag = field => d.block('amb82_apriltag', {FIELD: field});
const v = name => d.getVar(name);
const wheels = (left, right) => [d.pwm(3, 'FORWARD', left), d.pwm(4, 'FORWARD', right)];

module.exports = {
  meta: {id:'68-amb82-tag-approach', name:'兩輪車找 AprilTag，停在正前 30 cm',
    desc:'原地慢轉找 tag36h11；看到後一邊轉向讓標籤在畫面中央（X≈0）、一邊前進，直到相機距離 Z≈300 mm 停車。只對準相機視線方向，不保證停在標籤的垂直中線上。先用捲尺校正 Z，再調目標距離與動力。',
    hw:'AMB82 Mini（UART 直連或主控轉送）；兩輪差速車：左輪 M3、右輪 M4（有編碼器）加輔助輪；相機裝在車頭正中央朝前',
    level:'進階', series:'E'},
  setup: [
    d.block('amb82_set_mode', {MODE:'apriltag'}),
    d.note('停車時相機到標籤的 Z（mm）；先用捲尺校正 Z', d.setVar('目標距離', 300))
  ],
  loop: [
    d.ifElse(d.eq(tag('tagPoseValid'), 1), [
      d.setVar('距離差', d.sub(tag('tagZmm'), v('目標距離'))),
      d.note('每 10 mm 給 1%，-20～35%', d.setVar('前進', d.constrain(d.div(v('距離差'), 10), -20, 35))),
      d.note('X 正＝標籤偏右就右轉；轉反了把 8 改 -8', d.setVar('轉向', d.constrain(d.div(tag('tagXmm'), 8), -20, 20))),
      d.note('距離差 ±30 mm 內停車，會抖就放寬',
        d.ifElse(d.lte(d.abs(v('距離差')), 30),
          [d.stop(0)],
          wheels(d.add(v('前進'), v('轉向')), d.sub(v('前進'), v('轉向')))))
    ], [d.pwm(3, 'FORWARD', 18), d.pwm(4, 'BACKWARD', 18)]),
    d.delay(50)
  ]
};
