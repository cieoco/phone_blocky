'use strict';
const d = require('./_dsl.cjs');
const object = field => d.block('amb82_objects', {CLASS: '-1', FIELD: field});
module.exports = {
  meta: {id:'63-amb82-objects', name:'觀察 AMB82 物件辨識', series:'F', level:'進階',
    desc:'切換到物件辨識，顯示資料新鮮、最高信心物件的 COCO 類別與中心位置。',
    hw:'雙向 UART 的 AMB82 Mini、三板主控、Blockly I2C 版（0x36）'},
  setup: [d.block('amb82_set_mode', {MODE:'objects'})],
  loop: [d.plot('fresh','',object('objFresh')), d.plot('class','',object('objClass')),
    d.plot('score','%',object('objScore')), d.plot('x','%',object('objX')),
    d.plot('y','%',object('objY')), d.delay(200)]
};
