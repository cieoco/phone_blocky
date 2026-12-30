'use strict';
const d = require('./_dsl.cjs');
const state = '夾取狀態'; // 0 idle, 1 closing, 2 done, 3 timed out or inhibited
const started = '夾取開始ms';
module.exports = {
  meta: {id:'61-apriltag-grip', name:'到站後限位夾取', series:'F', level:'進階',
    desc:'主控先停穩並複驗，再用功能 0 請求夾取。功能 1 回報限位完成。持續請求只動一次，超過 1.5 秒停機。',
    hw:'I²C 配件板、M1 夾爪、GPIO33 常開限位開關接 GND。確認正轉為閉合。'},
  setup:[d.stop(1), d.pinMode(33,'INPUT_PULLUP'), d.funcDeclare(0,'DIGITAL',false),
         d.funcDeclare(1,'DIGITAL',true), d.funcSet(1,0), d.setVar(state,3)],
  loop:[d.ifElse(d.eq(d.funcGet(0),0),
    [d.stop(1), d.funcSet(1,0), d.setVar(state,0)],
    [d.ifThen(d.eq(d.getVar(state),0),[d.setVar(started,d.millis()),d.setVar(state,1)]),
     d.ifThen(d.eq(d.getVar(state),1),[
       d.ifElse(d.eq(d.digitalRead(33),0),[d.stop(1),d.funcSet(1,1),d.setVar(state,2)],
         [d.ifElse(d.gte(d.sub(d.millis(),d.getVar(started)),1500),
             [d.stop(1),d.setVar(state,3)], [d.pwm(1,'FORWARD',25)])])
     ])])]
};
