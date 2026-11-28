'use strict';
const d = require('./_dsl.cjs');

const drive = (forward, turn) => d.block('match_drive', {f:forward, l:0, w:turn});
const distance = () => d.getVar('距離cm');
const edge = d.note('用硬體檢測量出場內與黑線的門檻；黑線讀值較低時，把大於改為小於。',
  d.ifElse(d.gt(d.irAnalog(32), 2000),
    [drive(0,0), drive(-250,0), d.delay(200), drive(0,-250), d.delay(180), drive(0,0)],
    [d.setVar('距離cm', d.ultrasonic(2,33)),
     d.ifElse(d.and(d.gt(distance(),0), d.lte(distance(),30)), [drive(300,0)], [drive(0,-220)])]));

const manual = d.block('match_manual', {}, {}, {DO:[
  d.funcDeclare(0,'ANALOG',true),
  d.pinMode(15,'INPUT_PULLUP'),
  d.ifElse(d.and(d.gt(d.funcGet(0),0), d.neq(d.digitalRead(15),0)),
    [d.pwm(1,'FORWARD',d.constrain(d.funcGet(0),0,30))], [d.callProc('停止夾爪')]),
  d.delay(20)
]});
const stopClaw = d.defProc('停止夾爪',[d.stop(1)]);
module.exports = {
  meta: {id:'58-sumo-match', name:'自主開場，手機接手',
    desc:'二板相撲車：自主搜尋對手、遇黑線退回；主板計時交接後，手機開車並操作 M1 夾爪，碰到限位就停。先校正黑線門檻，再存到 ESP32。',
    hw:'左右輪接主板；Blockly 紅外線 32、超音波 Trig 2／Echo 33、M1 夾爪、常開限位 15 接 GND',
    level:'進階', series:'F'},
  phases: [
    d.block('match_auto', {}, {}, {DO:[d.whileDo(d.bool(true), [edge,d.delay(30)])]}),
    {...manual, pos:' x="900" y="20"'}
  ],
  extra: [{...stopClaw, pos:' x="900" y="460"'}]
};
