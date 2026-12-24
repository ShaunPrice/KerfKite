const test=require('node:test'),assert=require('node:assert/strict');
const tools=require('../../studio/static/setup-tools.js');

test('steps per mm are corrected by commanded over measured',()=>{
  assert.deepEqual(tools.calibrate(80,100,100),{steps:80,change:0});
  // Told to move 100 mm, the axis moved 99.2: it needs more steps for each millimetre.
  const r=tools.calibrate(80,100,99.2);
  assert.ok(Math.abs(r.steps-80*100/99.2)<.0006);assert.ok(r.change>0);
  assert.ok(tools.calibrate(400,50,50.4).steps<400);
  // Applying the correction makes the same command come out right: steps × measured is what the move took.
  assert.ok(Math.abs(r.steps*99.2/80-100)<.001);
});
test('a correction too large to be a calibration is refused',()=>{
  assert.throws(()=>tools.calibrate(80,100,50),/would change the steps per mm by 100\.0%/);
  assert.throws(()=>tools.calibrate(80,100,125.1),/Check the measurement/);
  assert.throws(()=>tools.calibrate(0,100,100),/Current steps per mm/);
  assert.throws(()=>tools.calibrate(80,0,100),/Commanded distance/);
  assert.throws(()=>tools.calibrate(80,100,'far'),/Measured distance/);
});
test('a surfacing pass covers the whole area and stays inside it',()=>{
  for(const [w,h,d,over] of [[300,200,25.4,15],[200,300,25.4,15],[100,100,20,20],[90,40,22,7],[25.4,25.4,25.4,5]]){
    const {path,passes,pitch}=tools.surfacing(w,h,d,over),r=d/2;
    assert.ok(pitch<=over+1e-9,`pitch ${pitch} within stepover ${over}`);
    for(const [x,y] of path)assert.ok(x>=r-1e-9&&x<=w-r+1e-9&&y>=r-1e-9&&y<=h-r+1e-9,'the cutter stays inside the area');
    for(let i=0;i<path.length-1;i++)assert.ok(Math.abs(path[i][0]-path[i+1][0])<1e-9||Math.abs(path[i][1]-path[i+1][1])<1e-9,'moves are along an axis');
    // Every point of the area, apart from the rounded corners, is within a radius of the path.
    const near=(px,py)=>path.slice(0,-1).some((a,i)=>{const b=path[i+1],dx=b[0]-a[0],dy=b[1]-a[1],L=dx*dx+dy*dy,t=L?Math.max(0,Math.min(1,((px-a[0])*dx+(py-a[1])*dy)/L)):0;return Math.hypot(px-a[0]-t*dx,py-a[1]-t*dy)<=r+1e-9;});
    for(let x=r;x<=w-r;x+=Math.max(1,w/37))for(let y=0;y<=h;y+=Math.max(1,h/41))assert.ok(near(x,y),`(${x},${y}) is cut in ${w}×${h}`);
    for(let y=r;y<=h-r;y+=Math.max(1,h/37))for(let x=0;x<=w;x+=Math.max(1,w/41))assert.ok(near(x,y),`(${x},${y}) is cut in ${w}×${h}`);
    assert.ok(passes>=1);
  }
  // Passes run along the longer side.
  const wide=tools.surfacing(300,200,25.4,15).path,tall=tools.surfacing(200,300,25.4,15).path;
  assert.equal(wide[0][1],wide[1][1]);assert.equal(tall[0][0],tall[1][0]);
});
test('surfacing requests are checked',()=>{
  assert.throws(()=>tools.surfacing(300,200,25.4,30),/must not be more than the cutter diameter/);
  assert.throws(()=>tools.surfacing(20,200,25.4,10),/smaller than the cutter/);
  assert.throws(()=>tools.surfacing(300,200,0,10),/Cutter diameter/);
  assert.throws(()=>tools.surfacing(300,200,25.4,0),/Stepover/);
});
test('macros hold plain G-code words, as the server accepts them',()=>{
  assert.deepEqual(tools.macroLines('g90 ; absolute\n\n  G0 x12.5 Y-3  \r\nM5'),['G90','G0 X12.5 Y-3','M5']);
  for(const bad of ['$100=5','$H','G1 X#1','G0 X1 (note)','%','!'])assert.throws(()=>tools.macroLines(bad),/plain G-code words only/,bad);
  assert.throws(()=>tools.macroLines('12 G0'),/starts with a G-code word/);
  assert.throws(()=>tools.macroLines('; nothing'),/no G-code in it/);
  assert.throws(()=>tools.macroLines('G0 X'+'1'.repeat(80)),/at most 78 characters/);
  assert.throws(()=>tools.macroLines(Array(101).fill('G4 P0').join('\n')),/1 to 100 lines/);
  assert.throws(()=>tools.macroLines(5),/A macro is text/);
});
test('a macro library is validated and the starters are sound',()=>{
  const start=tools.starterMacros();
  assert.equal(start.format,'kerfkite-macros/1');assert.equal(start.macros.length,4);
  for(const m of start.macros)assert.ok(tools.macroLines(m.text).length>=1);
  assert.deepEqual(tools.macroLibrary(JSON.parse(JSON.stringify(start))),start);
  assert.throws(()=>tools.macroLibrary({format:'x',macros:[]}),/not a KerfKite macro library/);
  assert.throws(()=>tools.macroLibrary({format:tools.MACRO_FORMAT,macros:[{name:'a',text:'M5'},{name:'A',text:'M5'}]}),/same name/);
  assert.throws(()=>tools.macro({name:'',text:'M5'}),/name of 1 to 60/);
  assert.throws(()=>tools.macro({name:'x',text:'$X'}),/plain G-code words only/);
});
test('the steps settings are the ones Grbl uses',()=>{
  assert.deepEqual(tools.STEPS,{X:'100',Y:'101',Z:'102'});
  assert.equal(tools.SETTING_NAMES[100],'X steps per mm');assert.equal(tools.SETTING_NAMES[32],'Laser mode');
});
test('a setting being typed stays when another one is written, and goes when they are read anew',()=>{
  const source=require('fs').readFileSync(require('path').join(__dirname,'../../studio/static/setup-tools.js'),'utf8');
  const shown=source.match(/\nfunction showSettings\([\s\S]*?\n}\n/)[0];
  const element=()=>({dataset:{},value:'',children:[],append(...more){this.children.push(...more);},replaceChildren(){this.children=[];},setAttribute(){},
    querySelectorAll(){return this.children;},querySelector(){return this.children[0].children[0];}});
  const list=element(),store={},latest={settings:{100:80,101:81}};
  const show=Function('$','document','marlin','setup','latest','present','SETTING_NAMES','task','writeSetting','MARLIN_SETTINGS',shown+'return showSettings;')(
    id=>id==='setupSettingsList'?list:store,{createElement:element},()=>false,{},latest,key=>String(latest.settings[key]),{},f=>f,()=>{},{});
  const field=key=>list.children.find(row=>row.dataset.setting===key).querySelector('input');
  show();field('100').value='82.5';field('101').value='90';
  latest.settings[101]=90;show('101');
  assert.equal(field('100').value,'82.5');assert.equal(field('101').value,'90');
  show(true);assert.equal(field('100').value,'80');
});
test('the corner probe is offered the cutter of the job, however it was chosen',async()=>{
  const {Page}=require('./web-page.cjs');
  const page=new Page({files:['setup-tools.js','joinery.js'],server(){}}),probe=()=>Number(page.$('setupProbeTool').value);
  await page.settle();
  assert.equal(probe(),3.175);
  // Half the cutter's diameter goes into the X and Y zero. None of these change the field by an event of its own.
  page.open({settings:{mode:'router',tool_diameter:3.175},objects:[]});page.$('tool_diameter').value='6';page.get('invalidate()');assert.equal(probe(),6);
  page.$('undo').onclick();assert.equal(probe(),3.175);page.$('redo').onclick();assert.equal(probe(),6);
  page.$('tool_diameter').value='2';page.get('invalidate()');assert.equal(probe(),2);
  assert.equal(Number(page.$('dogboneRadius').value),1.05);assert.equal(Number(page.$('inlayTool').value),2);
  // What is typed here stays until the job's cutter changes.
  page.$('setupProbeTool').value='3.2';page.get('invalidate()');assert.equal(probe(),3.2);
});
test('an emptied plate wall, clearance or gap is asked for, not taken as 0',async()=>{
  const asked=[],square=[[20,20],[60,20],[60,60],[20,60],[20,20]];
  const page=new (require('./web-page.cjs').Page)({files:['setup-tools.js','joinery.js'],server:path=>{asked.push(path);if(path==='setup/probe')throw Error('it was sent');return path==='geometry'?{paths:[square]}:undefined;}});await page.settle();
  page.set({width:300,height:200,setupProbeAxes:'xyz',setupProbeWall:'',inlayKind:'straight',inlayTool:3,inlayClearance:'',nestGap:'',nestMargin:2,nestTurns:'none'});page.$('setupProbeConfirmed').checked=true;
  page.context.__leaf={name:'Leaf',paths:[square]};page.get('objects=[__leaf];selected=0;invalidate()');asked.length=0;
  for(const id of ['setupProbeRun','inlayMake','nestApply'])await assert.rejects(page.press(id),/Enter a number for/,id);
  assert.deepEqual(asked,[]);assert.equal(page.json('objects.length'),1);
});
test('the plate is probed once for one tick, however often the button is pressed',async()=>{
  const sent=[],answers=[];
  const page=new (require('./web-page.cjs').Page)({files:['setup-tools.js'],server:path=>{if(path!=='setup/probe')return;sent.push(path);return new Promise(done=>answers.push(done));}});await page.settle();
  page.$('setupProbeConfirmed').checked=true;page.$('setupProbeRun').onclick();
  await assert.rejects(page.press('setupProbeRun'),/Confirm the plate setup first/);await page.settle();
  assert.deepEqual(sent,['setup/probe']);
});
test('no emptied number of a drill, a relief or a picture is taken as 0',async()=>{
  const asked=[],page=new (require('./web-page.cjs').Page)({server:path=>{asked.push(path);}});await page.settle();
  page.context.CNCSolidLinks={reliefStage(){},stlContent:async()=>''};page.context.KerfKitePcb=require('../../studio/static/pcb-board.js');
  for(const file of ['laser-workshop.js','raster.js','relief-roughing.js','pcb-import.js','text-tool.js'].slice(0,4))page.load(file);
  const empty=async(field,button,say)=>{const was=page.$(field).value;page.$(field).value='';asked.length=0;await assert.rejects(page.press(button),say,field);assert.deepEqual(asked,[],field);assert.equal(page.json('objects.length'),0);page.$(field).value=was;};
  page.$('pcb-drill').files=[new File(['M48'],'board.drl')];page.$('pcb-copper').files=page.$('pcb-outline').files=[];
  await empty('drill_peck','pcb-review',/Enter a number for/);
  page.set({reliefResolution:32});page.$('reliefFile').files=[new File(['solid'],'a.stl')];await empty('roughAllowance','makeRoughing',/Enter a number for/);
  page.set({rasterW:20,rasterH:10});page.$('rasterSample').onclick();await empty('feed','addRaster',/Enter a number for/);
});
test('an emptied field of another mode has its first value',async()=>{
  const page=new (require('./web-page.cjs').Page)();await page.settle();
  // As the page has it: a laser's settings do not show the router's.
  const hidden=page.$('safe');hidden.value='';hidden.closest=query=>query==='.tool-panel [hidden]'?{}:null;
  page.set({mode:'laser'});assert.equal(page.json('machiningProject().safe'),5);  // 0 was refused, by a name that is nowhere to be seen
  page.$('safe').closest=()=>null;assert.throws(()=>page.get('machiningProject()'),/Enter a number/);
});
test('a macro or a tool that the browser could not keep is not called saved',async()=>{
  const page=new (require('./web-page.cjs').Page)({files:['setup-tools.js'],server(){}});await page.settle();
  page.context.localStorage.setItem=()=>{throw Error('QuotaExceededError');};
  page.set({setupMacroName:'Park',setupMacroText:'G0 X0 Y0',toolLibraryName:'6 mm flat',toolLibraryShape:'flat',toolLibraryDiameter:6,toolLibraryFlutes:2});
  for(const id of ['setupMacroSave','toolLibrarySave'])await assert.rejects(page.press(id),/could not be saved in this browser/,id);
});
