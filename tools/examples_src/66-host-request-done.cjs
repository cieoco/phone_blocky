'use strict';
const d = require('./_dsl.cjs');
const entry = (idx, id, role, name) => d.block('blockly_directory_entry', {
  IDX:String(idx), ID:String(id), ROLE:String(role), NAME:name, KIND:'DIGITAL', UNIT:'0'
});
const pressed = () => d.eq(d.digitalRead(33), 0);
const elapsed = () => d.sub(d.millis(), d.getVar('開始時間'));
module.exports = {
  meta: {id:'66-host-request-done', name:'主控請求夾取，夾好回報完成', series:'F', level:'進階',
    desc:'主控任務用「請求＋完成握手」呼叫本板：收到請求後 M1 以三成出力夾緊，壓到限位就停並回報完成；3 秒沒壓到就自己停，不回報。主控撤銷請求後完成歸 0，準備下一次。',
    hw:'Blockly I²C 板（0x36）、M1 夾爪、GPIO33 常開限位開關接 GND；需接主控'},
  setup: [
    d.note('主控編輯器會看到這兩個名字：「夾取請求」由主控寫入，「夾取完成」由本板回報。', entry(0,41,2,'夾取請求'), {w:280}),
    entry(1,42,1,'夾取完成'),
    d.pinMode(33,'INPUT_PULLUP'),
    d.stop(1)
  ],
  loop: [
    d.ifElse(d.eq(d.funcGet(0), 0), [
      d.note('沒有請求：停住、完成歸 0、記下時間。主控會先等完成歸 0 才送請求。', d.stop(1), {w:280}),
      d.funcSet(1, d.num(0)),
      d.setVar('開始時間', d.millis())
    ], [
      d.ifThen(d.eq(d.funcGet(1), 0), [
        d.ifElse(pressed(), [
          d.stop(1),
          d.note('壓到限位：回報完成，主控任務才往下走。', d.funcSet(1, d.num(1)), {w:240})
        ], [
          d.ifElse(d.gt(elapsed(), 3000), [
            d.note('本地保護：3 秒沒壓到就自己停，不回報完成。', d.stop(1), {w:240})
          ], [
            d.pwm(1,'FORWARD',30)
          ])
        ])
      ])
    ]),
    d.delay(20)
  ]
};
