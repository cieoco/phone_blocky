'use strict';
const d = require('./_dsl.cjs');
const f = require('./_follow.cjs');
const color = field => d.block('amb82_vision', {FIELD: field});
const panel = [
  {id:101, type:6, name:'看到色標', kind:'lamp', side:'left'},
  {id:102, type:23, name:'距離', kind:'lamp', side:'left'},
  {id:103, type:8, name:'跟隨', kind:'toggle', side:'right'}
];
module.exports = {
  compact: true,
  meta: {id:'70-amb82-follow-color', name:'跟著色標走，保持 50 公分', series:'E', level:'進階',
    desc:'用色標的估計距離跟隨。先讓相機學會顏色，再到自訂遙控面板開啟「跟隨」。色標不見就停，不會後退。先把輪子架高試。',
    hw:'AMB82 Mini 辨識程式（直連或主控轉送）與學過的色標；兩輪車：左輪 M3、右輪 M4，都反向'},
  panel,
  setup: [...f.entries(panel), d.block('amb82_set_mode', {MODE:'color'}), ...f.settings(150)],
  loop: [
    d.funcSet(0, color('found')),
    d.setVar('距離', color('distanceMm')),
    d.funcSet(1, f.v('距離')),
    d.note('角度單位 0.1 度，除以 6 後約為 -50 到 50', d.setVar('偏', d.div(color('bearing10'), 6))),
    d.note('遠於 600 mm 才前進，到 500 mm 停。看不到時距離是 -1',
      d.ifThen(d.gt(f.v('距離'), 600), [d.setVar('前進', 1)])),
    d.ifThen(d.lte(f.v('距離'), 500), [d.setVar('前進', 0)]),
    f.ifElse(d.and(d.eq(d.funcGet(2), 1), d.gt(f.v('距離'), 0)), [d.callProc('走向目標')], f.halt(30))
  ],
  extra: f.beside([f.driveProc, f.approachProc()])
};
