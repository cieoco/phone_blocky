'use strict';
const d = require('./_dsl.cjs');
const read = field => d.block('amb82_vision', {FIELD: field});
module.exports = {
  meta: {id:'60-amb82-vision', name:'觀察 AMB82 色標', series:'F', level:'進階',
    desc:'在繪圖頁查看是否找到目標、水平角與估計距離。',
    hw:'AMB82 Mini 色彩追蹤、三板主控、Blockly I2C 版（0x36）'},
  setup: [],
  loop: [d.plot('found','',read('found')), d.plot('bearing','0.1deg',read('bearing10')),
    d.plot('range','mm',read('distanceMm')), d.delay(100)]
};
