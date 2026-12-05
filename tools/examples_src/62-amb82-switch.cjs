'use strict';
const d = require('./_dsl.cjs');
const mode = name => d.block('amb82_set_mode', {MODE:name});
module.exports = {
  meta: {id:'62-amb82-switch', name:'切換 AMB82 辨識模式', series:'F', level:'進階',
    desc:'先切到色標追蹤，五秒後切到 AprilTag，繪出資料新鮮度與 ID。',
    hw:'雙向 UART 的 AMB82 Mini、三板主控、Blockly I2C 版（0x36）'},
  setup: [mode('color'), d.delay(5000), mode('apriltag')],
  loop: [d.plot('fresh','',d.block('amb82_apriltag',{FIELD:'tagFresh'})),
    d.plot('id','',d.block('amb82_apriltag',{FIELD:'tagId'})), d.delay(200)]
};
