'use strict';
// Shared by 69-71 (look at / follow a target): two-board test car, left wheel M3 and right wheel M4,
// both mounted reversed (same defaults as /drive). "偏" is the target offset, about -50 (left) .. 50 (right).
const d = require('./_dsl.cjs');
const v = d.getVar;
const ifElse = (cond, then, els) => ({...d.ifElse(cond, then, els), mutation: {else: '1'}});
const person = field => d.block('amb82_objects', {CLASS: '0', FIELD: field});
const drive = (left, right) => d.callProc('開車', ['左', '右'], [left, right]);
const minus = name => d.sub(0, v(name));
const halt = ms => [d.stop(0), d.delay(ms)];
// Full power is needed to start the wheels, so turn in short pulses, then wait for a result
// taken after the pulse (objects arrive about 3 times a second). One result, one pulse.
const turn = () => ifElse(d.gt(d.abs(v('偏')), 10), [
  d.setVar('轉向', v('動力')),
  d.note('目標在左邊就反過來轉', d.ifThen(d.lt(v('偏'), 0), [d.setVar('轉向', minus('動力'))])),
  drive(v('轉向'), minus('轉向')),
  d.delay(d.constrain(d.mul(d.abs(v('偏')), v('轉彎')), 40, 100)), ...halt(v('等結果'))
], halt(30));
const driveProc = d.defProc('開車', [
  d.note('左輪 M3、右輪 M4，都裝反。車子倒退走，就把兩個都改 Forward；原地轉錯邊，就把 3 和 4 對調', d.pwm(3, 'BACKWARD', v('左'))),
  d.pwm(4, 'BACKWARD', v('右'))
], ['左', '右']);
const approachProc = () => d.defProc('走向目標', [
  ifElse(d.and(d.eq(v('前進'), 1), d.lte(d.abs(v('偏')), 25)), [
    d.note('目標在哪一邊，那一邊的輪子就慢一點（超過 100 以 100 計算）',
      drive(d.add(v('動力'), v('偏')), d.sub(v('動力'), v('偏')))), d.delay(30)
  ], [turn()])
]);
const settings = wait => [
  d.note('推不動就加大，最大 100', d.setVar('動力', 100)),
  d.note('偏 1 格轉幾毫秒，每次最多 100 毫秒。轉過頭改小', d.setVar('轉彎', 3)),
  d.note('轉一下之後，等相機送來新結果的毫秒數', d.setVar('等結果', wait))
];
const entries = panel => panel.map((p, i) => d.block('blockly_directory_entry', {
  IDX: String(i), ID: String(p.id), ROLE: p.kind === 'lamp' ? '1' : '2', NAME: p.name,
  KIND: p.type & 1 ? 'ANALOG' : 'DIGITAL', UNIT: String(p.type >> 4)}));
// Beside the long loop, so the stacks do not cover each other.
const beside = procs => procs.map((p, i) => ({...p, pos: ` x="1100" y="${[20, 180, 1020][i]}"`}));
module.exports = {beside, v, ifElse, person, halt, turn, driveProc, approachProc, settings, entries};
