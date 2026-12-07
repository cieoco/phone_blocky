'use strict';
const d=require('./_dsl.cjs');
const event=(name,body)=>d.block(name,{}, {}, {DO:body});
module.exports={
  meta:{id:'65-ps4-stages',name:'三板兩階段：PS4 控制舵機',series:'F',level:'進階',
    desc:'自主開始時 S1 到 90 度。交接後按住 PS4 ○ 到 120 度，放開回 90 度。在主控比賽設定勾選本板位址並儲存。',
    hw:'三板編碼器主控、Blockly 配件板與 S1 舵機'},
  phases:[event('match_auto',[d.servo(1,90)]),event('match_manual',[
    d.ifElse(d.block('match_ps4_button',{KEY:'7'}),[d.servo(1,120)],[d.servo(1,90)]),d.delay(30)])]
};
