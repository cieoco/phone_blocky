'use strict';
const d = require('./_dsl.cjs');
const read = field => d.block('amb82_apriltag', {FIELD: field});
module.exports = {
  meta: {id:'61-amb82-apriltag', name:'觀察 AMB82 AprilTag', series:'F', level:'進階',
    desc:'在繪圖頁讀取第一個標籤的 ID、姿態有效旗標及 XYZ。ID -1 表示沒有標籤。',
    hw:'AMB82 Mini AprilTag、三板主控、Blockly I2C 版（0x36）'},
  setup: [],
  loop: [d.plot('id','',read('tagId')), d.plot('pose','',read('tagPoseValid')),
    d.plot('x','mm',read('tagXmm')), d.plot('y','mm',read('tagYmm')),
    d.plot('z','mm',read('tagZmm')), d.delay(200)]
};
