'use strict';
const d = require('./_dsl.cjs');

// Two driven wheels: M3 left, M4 right (both have encoders). A signed value in the
// FORWARD power slot drives backwards when negative. Kept under the 8 KB XML limit:
// within ±30 mm the power falls below the motor dead zone, so the car stops there.
const tag = field => d.block('amb82_apriltag', {FIELD: field});
const v = name => d.getVar(name);

module.exports = {
  meta: {id:'68-amb82-tag-approach', name:'兩輪車找 AprilTag，停在正前 30 cm',
    desc:'原地找 tag36h11，對準後前進到 Z≈300 mm 停車。繪圖頁會畫出 z 與前進、轉向動力，先架高空轉確認方向。',
    hw:'AMB82 Mini（UART 直連或主控轉送）；兩輪差速車：左輪 M3、右輪 M4（有編碼器）加輔助輪；相機裝在車頭正中央朝前',
    level:'進階', series:'E'},
  setup: [d.block('amb82_set_mode', {MODE:'apriltag'})],
  loop: [
    d.ifElse(d.eq(tag('tagPoseValid'), 1), [
      d.setVar('上次看到', d.millis()),
      d.note('300=停車Z(mm)，推不動把4改小',
        d.setVar('前進', d.constrain(d.div(d.sub(tag('tagZmm'), 300), 4), -30, 30))),
      d.setVar('轉向', d.constrain(d.div(tag('tagXmm'), 8), -20, 20))
    ], [
      d.note('0.3秒沒看到就原地找',
        d.ifThen(d.gt(d.sub(d.millis(), v('上次看到')), 300), [d.setVar('前進', 0), d.setVar('轉向', 22)]))
    ]),
    d.note('往後走就兩輪都改反轉', d.pwm(3, 'FORWARD', d.add(v('前進'), v('轉向')))),
    d.pwm(4, 'FORWARD', d.sub(v('前進'), v('轉向'))),
    d.plot('z', 'mm', tag('tagZmm')), d.plot('前進', '%', v('前進')), d.plot('轉向', '%', v('轉向')),
    d.delay(50)
  ]
};
