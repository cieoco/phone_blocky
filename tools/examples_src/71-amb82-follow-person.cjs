'use strict';
const d = require('./_dsl.cjs');
const f = require('./_follow.cjs');
const panel = [
  {id:111, type:6, name:'看到人', kind:'lamp', side:'left'},
  {id:112, type:87, name:'標定大小', kind:'lamp', side:'left'},
  {id:113, type:8, name:'標定', kind:'hold', side:'left'},
  {id:114, type:8, name:'跟隨', kind:'toggle', side:'right'}
];
const on = i => d.eq(d.funcGet(i), 1);
const size = () => d.callProc('量大小');
module.exports = {
  compact: true,
  meta: {id:'71-amb82-follow-person', name:'跟著人走：先標定距離再跟', series:'E', level:'進階',
    desc:'人站在想要的距離，按「標定」記住人框大小，再開啟「跟隨」。框變小就前進，差不多就停，看不到人也停。先把輪子架高試。',
    hw:'AMB82 Mini 新版辨識程式（會送框的寬高）；兩輪車：左輪 M3、右輪 M4，都反向'},
  panel,
  setup: [...f.entries(panel), d.block('amb82_set_mode', {MODE:'objects'}), ...f.settings(400), d.setVar('目標', 0)],
  loop: [
    d.funcSet(0, f.person('objFound')),
    d.setVar('X', f.person('objX')),
    d.setVar('偏', d.sub(f.v('X'), 50)),
    f.ifElse(on(2), [
      d.stop(0), d.setVar('前進', 0),
      d.note('頭有入鏡就比高度。離太近、頭被切掉時高度不會變，改比寬度', d.setVar('用寬度',0)),
      d.ifThen(d.lt(d.sub(f.person('objY'), d.div(f.person('objH'), 2)), 4), [d.setVar('用寬度',1)]),
      size(), d.setVar('目標', f.v('大小')), d.funcSet(1, f.v('目標')), d.delay(50)
    ], [
      size(),
      f.ifElse(d.and(d.and(on(3), d.gt(f.v('目標'), 0)), d.and(d.gte(f.v('X'), 0), d.gt(f.v('大小'), 0))), [
        d.note('小於標定的八成才前進，回到九成就停',
          d.ifThen(d.lt(d.mul(f.v('大小'), 10), d.mul(f.v('目標'), 8)), [d.setVar('前進', 1)])),
        d.ifThen(d.gte(d.mul(f.v('大小'), 10), d.mul(f.v('目標'), 9)), [d.setVar('前進', 0)]),
        d.callProc('走向目標')
      ], [d.setVar('前進', 0), ...f.halt(30)])
    ])
  ],
  extra: f.beside([f.driveProc, f.approachProc(), d.defProc('量大小', [
    f.ifElse(d.eq(f.v('用寬度'), 1), [d.setVar('大小', f.person('objW'))], [d.setVar('大小', f.person('objH'))])
  ])])
};
