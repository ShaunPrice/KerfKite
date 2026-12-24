const test=require('node:test');
const assert=require('node:assert/strict');
const vm=require('node:vm');
const fs=require('node:fs');
const path=require('node:path');

function setup(){
 const elements=new Map(),calls=[];
 const $=id=>{if(!elements.has(id))elements.set(id,{value:'',disabled:false,replaceChildren(){},append(){}});return elements.get(id);};
 const values={pen_lift:'servo',mode:'router',protocol:'grbl',operation:'outside',dwell_units:'milliseconds',width:'100',height:'100',feed:'600',power:'1000',depth:'10',stock_thickness:'10',tool_diameter:'2'};
 for(const[k,v]of Object.entries(values))$(k).value=v;
 for(const[k,v]of Object.entries({manualToolNumber:'1',manualToolName:'Cutter',manualToolShape:'flat'}))$(k).value=v;
 const obj={name:'Tabbed cutout',paths:[[[10,10],[30,10],[30,30],[10,30],[10,10]]],operationSettings:{tabs:{width:4,height:2,count:4},stock_thickness:10,tool_id:1,tool_name:'Original cutter',tool_shape:'flat',tool_diameter:2}};
 const context=vm.createContext({$,objects:[obj],fields:Object.keys(values),selectedObject:()=>obj,
  project:()=>({...Object.fromEntries(Object.keys(values).map(k=>[k,['mode','protocol','operation','dwell_units'].includes(k)?$(k).value:Number($(k).value)])),paths:obj.paths}),
  machiningProject:()=>context.project(),
  task:fn=>fn,invalidate(){},follow(id,run){run();},draw(){},cutterWarning:()=>'',message(){},download(){},prompt(){return null;},
  window:{studioReady:{then(){}},addEventListener(){}},localStorage:{getItem(){return null;},setItem(){}},
  document:{createElement(){return {innerHTML:'',append(){}};},querySelector(){return {append(){}};}},addEventListener(){},
  Option:function(label,value){this.label=label;this.value=value;},
  api:async(route,payload)=>{calls.push({route,payload});return {manual_only:true,stages:[],tool_changes:0};}
 });
 // The editor's own ways to read its fields.
 vm.runInContext(fs.readFileSync(path.join(__dirname,'../../studio/static/app.js'),'utf8').match(/^function editorSettings[^]*?(?=^function project)/m)[0],context);
 for(const file of ['layers.js','tool-changes.js','holding-tabs.js'])vm.runInContext(fs.readFileSync(path.join(__dirname,'../../studio/static',file),'utf8'),context,{filename:file});
 return {$,obj,context,calls,project:()=>JSON.parse(vm.runInContext('JSON.stringify(project())',context))};
}

test('tabs survive feed reassignment, manual tool assignment and stage request',async()=>{
 const f=setup(),tabs=structuredClone(f.obj.operationSettings.tabs);
 f.$('feed').value='250';f.$('assignOperation').onclick();
 assert.deepEqual(f.obj.operationSettings.tabs,tabs);assert.equal(f.obj.operationSettings.feed,250);
 assert.equal(f.obj.operationSettings.tool_id,1);assert.equal(f.obj.operationSettings.tool_name,'Original cutter');
 f.$('manualToolNumber').value='3';f.$('manualToolName').value='Finishing tool';f.$('assignManualTool').onclick();
 assert.deepEqual(f.obj.operationSettings.tabs,tabs);assert.equal(f.obj.operationSettings.tool_id,3);
 assert.equal(f.obj.operationSettings.tool_shape,'flat');assert.equal(f.project().operations[0].stock_thickness,10);
 await f.$('generateToolPlan').onclick();
 assert.equal(f.calls.length,1);assert.equal(f.calls[0].route,'tool-changes');
 assert.deepEqual(f.calls[0].payload.project.operations[0].tabs,tabs);
 assert.equal(f.calls[0].payload.project.operations[0].feed,250);
});

test('global-settings reset cannot silently erase tabs',()=>{
 const f=setup();
 assert.throws(()=>f.$('clearOperation').onclick(),/Remove holding tabs explicitly/);
 assert.ok(f.obj.operationSettings.tabs);assert.equal(f.obj.operationSettings.stock_thickness,10);
 delete f.obj.operationSettings.tabs;f.$('clearOperation').onclick();
 assert.equal(f.obj.operationSettings,undefined);
});

test('incompatible new mode or tool retains tabs so CAM can reject it',()=>{
 const f=setup();f.$('mode').value='laser';f.$('assignOperation').onclick();
 assert.ok(f.project().operations[0].tabs);assert.equal(f.project().operations[0].mode,'laser');
 f.$('mode').value='router';f.$('manualToolShape').value='ball';f.$('assignManualTool').onclick();
 assert.equal(f.project().operations[0].tool_shape,'ball');assert.ok(f.project().operations[0].tabs);
});

test('explicitly disabled tabs do not block clearing operation settings',()=>{
 for(const disabled of [null,false,undefined]){const f=setup();f.obj.operationSettings.tabs=disabled;f.$('clearOperation').onclick();assert.equal(f.obj.operationSettings,undefined);}
});

test('dwell units survive operation and tool assignment',()=>{const f=setup();f.$('assignOperation').onclick();assert.equal(f.obj.operationSettings.dwell_units,'milliseconds');f.$('assignManualTool').onclick();assert.equal(f.obj.operationSettings.dwell_units,'milliseconds');});

test('an assignment keeps how the pen is lifted',()=>{
 // Read as a number it was none, and the job was refused.
 for(const button of ['assignOperation','assignManualTool','assignHoldingTabs']){
  const f=setup();
  for(const[k,v]of Object.entries({tabStockThickness:'10',tabWidth:'5',tabHeight:'2',tabPlacement:'count',tabCount:'4'}))f.$(k).value=v;
  f.$(button).onclick();
  assert.equal(f.obj.operationSettings.pen_lift,'servo',button);
 }
});
test('the list and the work area show at once what the operation buttons and a preset changed',async()=>{
 const page=new (require('./web-page.cjs').Page)();await page.settle();page.set({width:300,height:200,operation:'outside'});page.get("add('Plate',[[[10,10],[20,10],[20,20],[10,10]]])");
 const listed=()=>page.$('objects').children.map(row=>row.textContent);
 await page.press('assignOperation');assert.deepEqual(listed(),['1. Plate · outside']);await page.press('toggleOutput');assert.deepEqual(listed(),['1. [OFF] Plate · outside']);
 await page.press('toggleOutput');await page.press('clearOperation');assert.deepEqual(listed(),['1. Plate']);
 page.get("presets.Small={width:'120',height:'90'}");page.set({materialPreset:'Small'});page.$('materialPreset').onchange();assert.equal(page.$('dimensions').textContent,'120 × 90 mm');
});
test('assigning holding tabs keeps a stock thickness that was changed since',async()=>{
 const page=new (require('./web-page.cjs').Page)();await page.settle();page.set({mode:'router',operation:'outside',width:100,height:100,depth:18});page.get("add('Plate',[[[10,10],[30,10],[30,30],[10,30],[10,10]]])");
 page.set({stock_thickness:18});page.get('invalidate()');assert.equal(page.$('tabStockThickness').value,'18');
 page.set({tabWidth:4,tabHeight:2,tabCount:4,tabPlacement:'count'});await page.press('assignHoldingTabs');
 assert.equal(page.json('machiningProject().stock_thickness'),18);assert.equal(page.json('objects[0].operationSettings.stock_thickness'),18);
});
test('an emptied number is asked for, not taken as 0',async()=>{
 const page=new (require('./web-page.cjs').Page)({server:()=>undefined});await page.settle();page.set({mode:'router',operation:'drill',width:100,height:100,drill_peck:''});page.get("add('Hole',[[[10,10],[10,10]]])");
 for(const id of ['preview','assignOperation','assignManualTool'])await assert.rejects(page.press(id),/Enter a number for/,id);
 assert.throws(()=>page.get("CNCDesignLayers.captureSettings('default')"),/Enter a number for/);assert.equal(page.json('objects[0].operationSettings'),null);
 page.$('drill_peck').closest=query=>query==='.tool-panel [hidden]'?{}:null;assert.equal(page.json('machiningProject().drill_peck'),0);  // not in use in this mode
 delete page.$('drill_peck').closest;page.set({drill_peck:3});await page.press('assignOperation');assert.equal(page.json('objects[0].operationSettings.drill_peck'),3);
});
