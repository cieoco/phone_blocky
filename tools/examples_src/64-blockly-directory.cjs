'use strict';
const d = require('./_dsl.cjs');
const entry = (idx, id, role, name, unit) => d.block('blockly_directory_entry', {
  IDX:String(idx), ID:String(id), ROLE:String(role), NAME:name, KIND:'ANALOG', UNIT:String(unit)
});
module.exports = {
  meta: {id:'64-blockly-directory', name:'Blockly 通用通訊錄', series:'F', level:'進階',
    desc:'由主控設定顯示值、查詢目前值。數值每次改變時發出一次更新事件；可在主控自主腳本使用這三個功能。',
    hw:'主控與 Blockly I²C 板；無需外接馬達或感測器'},
  setup: [entry(0,11,1,'目前顯示值',0), entry(1,21,2,'設定顯示值',0), entry(2,31,3,'顯示值已更新',6)],
  loop: [
    d.ifThen(d.neq(d.funcGet(1), d.funcGet(0)), [
      d.funcSet(0, d.funcGet(1)), d.plot('value','',d.funcGet(0)),
      d.block('blockly_emit_event',{IDX:'2'})
    ]),
    d.delay(30)
  ]
};
