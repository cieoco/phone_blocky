'use strict';
const d = require('./_dsl.cjs');
const panel = [
  {id:91, type:6, name:'看到色標', kind:'lamp', side:'left'},
  {id:92, type:8, name:'手動夾取', kind:'hold', side:'right'},
  {id:93, type:8, name:'自動夾取', kind:'toggle', side:'right'}
];
const visible = field => d.block('amb82_vision', {FIELD:field});
const automatic = () => d.eq(d.funcGet(2), 1);
const close = d.or(d.and(automatic(), d.and(d.eq(visible('colorFresh'), 1), d.eq(d.funcGet(0), 1))),
                   d.and(d.not(automatic()), d.eq(d.funcGet(1), 1)));
const drive = d.ifElse(close, [d.servo(1, 100)], [d.servo(1, 90)]);
drive.mutation = {else:'1'}; // Restore the ELSE input when Blockly imports the XML.
module.exports = {
  meta:{id:'67-amb82-color-gripper', name:'看到色標，手動試夾與自動夾取', series:'F', level:'進階',
    desc:'在本板自訂遙控面板觀察「看到色標」燈，按住「手動夾取」試夾，再開啟「自動夾取」。自動模式下移開色標或失去資料會張開。',
    hw:'AMB82 色標模式、Blockly 配件板、S1 夾爪舵機（相機直連或主控轉送）'},
  panel,
  setup:[
    ...panel.map((p,idx) => d.block('blockly_directory_entry', {
      IDX:String(idx),ID:String(p.id),ROLE:idx === 0 ? '1':'2',NAME:p.name,KIND:'DIGITAL',UNIT:'0'
    })),
    d.funcSet(1,0), d.funcSet(2,0),
    d.note('先空載確認 S1 的張開角度（90°）和夾取角度（100°），再依實際機構調整。每次執行從手動、張開開始。',d.servo(1,90))
  ],
  loop:[
    d.funcSet(0,visible('found')),
    d.note('手動模式按住才夾。切到自動後，僅在收到新色標資料且找到目標時夾取，其餘情況張開。',drive),
    d.delay(50)
  ]
};
