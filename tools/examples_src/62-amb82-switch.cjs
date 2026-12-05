'use strict';
const d = require('./_dsl.cjs');
const mode = name => d.block('amb82_set_mode', {MODE:name});
module.exports = {
  meta: {id:'62-amb82-switch', name:'切換 AMB82 辨識模式', series:'F', level:'進階',
    desc:'在設定積木選色標或 AprilTag 後執行，觀察色標距離與標籤 ID。',
    hw:'雙向 UART 的 AMB82 Mini、三板主控、Blockly I2C 版（0x36）'},
  setup: [mode('apriltag')],
  loop: [d.plot('range','mm',d.block('amb82_vision',{FIELD:'distanceMm'})),
    d.plot('fresh','',d.block('amb82_apriltag',{FIELD:'tagFresh'})),
    d.plot('id','',d.block('amb82_apriltag',{FIELD:'tagId'})), d.delay(200)]
};
