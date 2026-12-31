'use strict';
const d = require('./_dsl.cjs');
const f = require('./_follow.cjs');
module.exports = {
  compact: true,
  meta: {id:'69-amb82-look-at-person', name:'看著人：人走到哪，車頭轉到哪', series:'E', level:'進階',
    desc:'物件辨識看到人，就原地轉向把人放在畫面中間，不會前進。看不到人就停。按執行就會動，先把輪子架高試。',
    hw:'AMB82 Mini 辨識程式（直連或主控轉送）；兩輪車：左輪 M3、右輪 M4，都反向'},
  setup: [d.block('amb82_set_mode', {MODE:'objects'}), ...f.settings(400)],
  loop: [
    d.setVar('X', f.person('objX')),
    d.setVar('偏', d.sub(f.v('X'), 50)),
    d.note('看不到人時 X 是 -1。人在 40 到 60 之間算對準', f.ifElse(d.gte(f.v('X'), 0), [f.turn()], f.halt(30)))
  ],
  extra: f.beside([f.driveProc])
};
