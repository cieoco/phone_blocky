'use strict';
const d = require('./_dsl.cjs');
const tag = field => d.block('apriltag_read', {FIELD: String(field)});
module.exports = {
  meta: {id:'60-apriltag-watch', name:'AprilTag 靜止觀測', series:'F', level:'進階',
    desc:'顯示本站辨識序號低位與有效深度（失效時為 0）。此程式沒有任何配件輸出。',
    hw:'三板 PS4 主控、AMB82、I²C 配件板'},
  setup: [],
  loop: [d.setVar('序號低位',tag(7)), d.setVar('深度mm',tag(5))]
};
