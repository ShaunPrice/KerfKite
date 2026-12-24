const test=require('node:test'),assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const shapes=require('../../studio/static/shapes.js'),editing=require('../../studio/static/shape-editing.js');
const gear=(opts={})=>{const gear={x:50,y:50,teeth:20,module:2,pressureAngle:20,backlash:0,bore:8,rotation:0,...opts};return {name:'Involute gear · 20 teeth',paths:shapes.gear(gear),gear,operationSettings:{feed:400,tabs:{width:4,height:1,count:3}},output:false};};
const polygon=()=>{const polygon={x:20,y:20,width:60,height:30,sides:6,bore:4,rotation:0};return {name:'6-sided polygon',paths:shapes.polygon(polygon),polygon};};
const translate=(paths,x,y)=>paths.map(p=>p.map(([a,b])=>[a+x,b+y]));
const center=paths=>{const p=paths[0].slice(0,-1);return p.reduce((a,p)=>[a[0]+p[0]/(paths[0].length-1),a[1]+p[1]/(paths[0].length-1)],[0,0]);};
function close(a,b){assert.ok(Math.hypot(a[0]-b[0],a[1]-b[1])<1e-7,`${a} != ${b}`);}
test('gear edits replace tooth geometry, preserve moved centre and machining settings',()=>{const o=gear();o.paths=translate(o.paths,80,10);const r=editing.regenerate(o,{teeth:30},680,240);assert.equal(r.gear.teeth,30);assert.notDeepEqual(r.paths.at(-1),o.paths.at(-1));close(center(r.paths),center(o.paths));assert.deepEqual(r.operationSettings,o.operationSettings);assert.equal(r.output,false);const r2=editing.regenerate(r,{teeth:20},680,240);r2.paths.at(-1).forEach((p,i)=>close(p,o.paths.at(-1)[i]));});
test('editing rotated geometry keeps its transform',()=>{const o=gear();o.paths=o.paths.map(p=>p.map(([x,y])=>[200-y,x]));const r=editing.regenerate(o,{teeth:24},680,240);close(center(r.paths),center(o.paths));const back=editing.regenerate(r,{teeth:20},680,240);back.paths.at(-1).forEach((p,i)=>close(p,o.paths.at(-1)[i]));});
test('polygon side and hole edits preserve resized translated shape frame',()=>{const o=polygon();o.paths=o.paths.map(p=>p.map(([x,y])=>[x*2+30,y*3]));const r=editing.regenerate(o,{sides:8},680,240);assert.equal(r.paths.at(-1).length,9);close(center(r.paths),center(o.paths));const hole=editing.regenerate(r,{bore:6},680,240);assert.equal(hole.polygon.bore,6);});
test('legacy saved polygon can be edited without new metadata',()=>{const o=polygon();delete o.polygon;const r=editing.regenerate(o,{sides:9},680,240);assert.equal(r.paths.at(-1).length,10);close(center(r.paths),center(o.paths));});
test('invalid parameters, edited nodes, depth data and out of bed keep original intact',()=>{const o=gear(),before=JSON.stringify(o);for(const update of [{teeth:3},{module:40},{bore:200}])assert.throws(()=>editing.regenerate(o,update,680,240));assert.equal(JSON.stringify(o),before);const changed=gear();changed.paths.at(-1)[3][0]+=1;assert.throws(()=>editing.regenerate(changed,{teeth:24},680,240),/vertices/);assert.throws(()=>editing.regenerate({...o,depths:[]},{teeth:24},680,240),/depth or power/);});
test('actual input handler updates one selected object and clears stale preview',()=>{const els=new Map(),get=id=>{if(!els.has(id))els.set(id,{value:'',events:{},addEventListener(n,f){this.events[n]=f;}});return els.get(id);};get('width').value='680';get('height').value='240';const o=gear();let invalidated=0,drawn=0;const c=vm.createContext({CNCShapes:shapes,document:{},objects:[o],selected:0,$:get,draw(){drawn++;},gearSize(){},invalidate(){invalidated++;},message(){},window:{recordHistory(){}},console});vm.runInContext(fs.readFileSync(require('node:path').join(__dirname,'../../studio/static/shape-editing.js'),'utf8'),c);get('gearTeeth').value='28';get('gearTeeth').events.input();assert.equal(c.objects.length,1);assert.equal(c.objects[0].gear.teeth,28);assert.equal(invalidated,1);assert.equal(drawn,1);const good=JSON.stringify(c.objects);get('gearTeeth').value='';get('gearTeeth').events.input();assert.equal(JSON.stringify(c.objects),good);assert.equal(invalidated,2);});

// The page's own editing, over stand-ins, with a server the test answers for.
const {Page}=require('./web-page.cjs');
const square=(x,size=10)=>[[x,x],[x+size,x],[x+size,x+size],[x,x+size],[x,x]];
async function editor(objects,answer){
 const page=new Page({server:(path,body)=>answer?.(path,body)});await page.settle();
 page.set({width:300,height:200});page.context.__objects=structuredClone(objects);page.get('objects=__objects;selected=0;invalidate();');
 return Object.assign(page,{names:()=>page.json('objects.map(o=>o.name)')});
}
test('a relief made from artwork replaces that artwork and no other, or nothing',async()=>{
 const relief={paths:[[[20,20],[50,20]]],path_depths:[[-1,-2]],surface:{x:20,y:20,width:30,height:30},warnings:[]};
 let answered;const page=await editor([{name:'A',paths:[square(20,30)]},{name:'B',paths:[square(100)]}],path=>path==='artwork-relief'?new Promise(done=>{answered=()=>done(relief);}):undefined);
 page.set({reliefResolution:32});
 let made=page.press('raisedText');await page.settle();
 page.get('selected=1;draw()');answered();await made;  // another object was chosen while the server worked
 assert.deepEqual(page.names(),['B','raised relief · A']);assert.deepEqual(page.json('objects[1].depths'),relief.path_depths);
 page.$('undo').onclick();assert.deepEqual(page.names(),['A','B']);  // one step, and never a relief without its depths
 // A changed drawing, or a relief that does not fit, takes nothing away.
 page.get('selected=0');made=page.press('raisedText');await page.settle();page.get("add('C',[[[1,1],[5,5]]])");answered();
 await assert.rejects(made,/changed meanwhile/);assert.deepEqual(page.names(),['A','B','C']);
 relief.paths=[[[20,20],[350,20]]];page.get('selected=0');made=page.press('raisedText');await page.settle();answered();
 await assert.rejects(made,/exceeds the work area/);assert.deepEqual(page.names(),['A','B','C']);
});
test('welded contours stay on the layer they share',async()=>{
 const page=await editor([{name:'A',paths:[square(0)]},{name:'B',paths:[square(5)]}],path=>path==='geometry'?{paths:[square(0,15)]}:undefined);
 const cut=page.get("CNCDesignLayers.create('Cut')");page.get("CNCDesignLayers.update('"+cut+"',{settings:{depth:9}});for(const o of objects)o.designLayerId='"+cut+"'");
 await page.press('unionObjects');
 assert.deepEqual(page.json('objects.map(o=>[o.name,o.designLayerId])'),[['union result',cut]]);assert.equal(page.json('machiningProject().operations[0].depth'),9);
 page.get("objects=[{name:'A',designLayerId:'"+cut+"',paths:objects[0].paths},{name:'B',paths:objects[0].paths}];invalidate()");
 await page.press('subtractObjects');assert.equal(page.json('objects[0].designLayerId'),'default');
 const pending=page.press('unionObjects');page.get("add('C',[[[1,1],[5,5]]])");await assert.rejects(pending,/changed meanwhile/);assert.deepEqual(page.names(),['difference result','C']);
});
test('undo gives a gear or a polygon back with its parameters',async()=>{
 const page=await editor([]);page.load('shapes.js');page.load('layout-tools.js');page.set({gearModule:2,gearTeeth:20,gearPressure:20,gearBacklash:0,gearBore:8,polygonSides:5,polygonBore:0,shapeRotation:0,shapeX:20,shapeY:20,shapeW:40,shapeH:40});
 for(const kind of ['gear','polygon']){
  await page.press(kind);page.set({shapeX:60});await page.press('move');page.$('undo').onclick();
  assert.ok(page.json(`objects.at(-1).${kind}`),kind);page.set({shapeX:20});  // without them a gear could be stretched out of shape
 }
});
test('a relief from a file and the cells of a material test go on the layer that is drawn on',async()=>{
 const relief={paths:[[[20,20],[50,20]]],path_depths:[[-1,-2]],surface:{x:20,y:20,width:30,height:30},warnings:[]};
 const page=await editor([],path=>path==='relief'?relief:undefined);page.context.CNCSolidLinks={reliefStage(){},stlContent:async()=>'',reliefLink:async()=>null};
 page.load('laser-workshop.js');page.load('raster.js');
 page.set({reliefResolution:32});page.$('reliefFile').files=[new File(['solid'],'a.stl')];const layer=page.get("CNCDesignLayers.create('Carving')");
 await page.press('makeRelief');await page.press('materialGridAdd');
 assert.ok(page.json('objects.length')>2);assert.deepEqual(page.json('[...new Set(objects.map(o=>o.designLayerId))]'),[layer]);
});
test('a relief is moved with its surface, and never stretched or turned under its depths',async()=>{
 const page=await editor([{name:'Relief',paths:[[[20,20],[50,20]],[[20,50],[50,50]]],depths:[[-1,-9],[-9,-1]],surface:{x:20,y:20,width:30,height:30}},{name:'Bar',paths:[[[0,0],[200,0],[200,5],[0,5],[0,0]]]}]);
 for(const name of ['layout-tools.js','rotation-handles.js'])page.load(name);
 page.set({shapeX:60,shapeY:70,shapeW:90,shapeH:90});await page.press('move');
 assert.deepEqual(page.json('[objects[0].surface.x,objects[0].surface.y,...bounds(objects[0].paths)]'),[60,70,60,70,90,100]);
 const before=page.json('objects');page.context.prompt=()=>'90';
 await assert.rejects(page.press('scale'),/depths for its size/);await assert.rejects(page.press('rotateObject'),/cannot be rotated/);
 page.$('message').className='';for(const run of page.$('canvas').listeners.pointerdown)run({button:0,target:{dataset:{handle:'se'}},stopImmediatePropagation(){},preventDefault(){}});
 assert.equal(page.$('message').className,'error');
 const answers=['2','1','5'];page.context.prompt=()=>answers.shift();await page.press('arrayObject');assert.equal(page.json('objects.at(-1).surface.x'),95);page.$('undo').onclick();page.context.prompt=()=>'90';
 page.get('selected=1');await assert.rejects(page.press('rotateObject'),/exceeds the work area/);assert.deepEqual(page.json('objects'),before);
});
test('a node whose drag is broken off goes back and lets go of the pointer',async()=>{
 const page=await editor([{name:'A',paths:[square(20)]}]),canvas=page.$('canvas');page.get('canvasPoint=e=>e.at;');page.context.repaintActiveObject=()=>{};
 // The later script listens on the way down, so ahead of the first, and stops what it has taken.
 const send=(type,event)=>{let stopped=false;for(const run of [...canvas.listeners[type]??[]].reverse())if(!stopped)run({pointerId:1,button:0,target:{dataset:{}},stopImmediatePropagation(){stopped=true;},preventDefault(){},...event});};
 const before=page.json('objects');
 const breaks={touch:()=>send('pointercancel'),escape:()=>page.context.dispatchEvent({type:'keydown',key:'Escape'}),focus:()=>page.context.dispatchEvent({type:'blur'})};
 for(const [how,stop] of Object.entries(breaks)){
  send('pointerdown',{target:{dataset:{node:'0,2'}}});send('pointermove',{at:[90,90]});assert.deepEqual(page.json('objects[0].paths[0][2]'),[90,90]);
  stop();send('pointermove',{at:[120,120]});assert.deepEqual(page.json('objects'),before,how);
 }
 send('pointerdown',{target:{dataset:{node:'0,2'}}});send('pointermove',{at:[90,90]});send('pointermove',{at:[5,5],pointerId:2});send('pointerup');
 assert.deepEqual(page.json('objects[0].paths[0][2]'),[90,90]);page.$('undo').onclick();assert.deepEqual(page.json('objects'),before);
});
test('the stock of a job that has changed is not shown as that of the new one',async()=>{
 const made={segments:[],bounds:[10,10,50,50],warnings:[]},stock={heights:[[0]],warnings:['Sampled']};let answered;
 const page=await editor([{name:'A',paths:[square(20)]}],path=>path==='simulate'?new Promise(done=>{answered=()=>done(stock);}):undefined);
 page.set({mode:'router'});page.context.__made=made;page.get('preview=__made;previewProject=JSON.stringify(project());render3D=()=>{};');
 let shown=page.press('simulateStock');await page.settle();answered();await shown;assert.deepEqual(page.json('window.stockPreview'),stock);
 shown=page.press('simulateStock');await page.settle();page.get("add('C',[[[1,1],[5,5]]]);preview=structuredClone(__made);previewProject=JSON.stringify(project())");answered();
 await assert.rejects(shown,/changed/);assert.equal(page.json('window.stockPreview'),null);
});
test('the 3D preview is cleared with the toolpath it shows',async()=>{
 const page=await editor([{name:'A',paths:[square(20)]}],path=>path==='generate'?{lines:['G21'],segments:[[1,1,5,5,-1,null,-1]],bounds:[1,1,5,5],warnings:[],mode:'router'}:undefined);
 page.set({mode:'router'});page.get('shown=null;render3D=()=>{shown=preview;}');
 await page.press('preview');assert.equal(page.json('shown.lines.length'),1);
 page.get('invalidate()');assert.equal(page.json('shown'),null);
});
test('the settings of an object are edited without going back to the machine it was set up for',async()=>{
 const page=await editor([{name:'A',paths:[square(20)],operationSettings:{mode:'router',feed:240,depth:3,width:750,height:400,protocol:'marlin',dwell_units:'seconds'}}]);
 page.load('object-properties.js');page.context.CNCToolTabs={open(){}};page.set({width:300,height:200,protocol:'grbl',dwell_units:'',feed:600});page.get('selected=0;draw()');
 await page.press('propertyCAM');assert.deepEqual(page.json("['width','height','protocol','dwell_units','feed','depth'].map(k=>$(k).value)"),['300','200','grbl','',240,3]);
 await page.press('assignOperation');assert.deepEqual(page.json('[0].map(i=>{const o=objects[i].operationSettings;return [o.width,o.height,o.protocol,o.feed];})[0]'),[300,200,'grbl',240]);
});
test('what the server works out for one project is not added to the one opened meanwhile',async()=>{
 const relief={paths:[[[20,20],[50,20]]],path_depths:[[-1,-2]],surface:{x:20,y:20,width:30,height:30},warnings:[],levels:1,step:1,lowest:-1,wall_extra:0};
 let answer;const page=await editor([],path=>['geometry','relief','relief-roughing'].includes(path)?new Promise(done=>{answer=()=>done(path==='geometry'?{paths:[square(20)]}:relief);}):undefined);
 page.context.CNCSolidLinks={reliefStage(){},stlContent:async()=>'',reliefLink:async()=>null};page.context.prompt=()=>'1';
 page.load('transfer.js');page.load('projects.js');page.load('relief-roughing.js');page.load('joinery.js');await page.settle();
 page.set({reliefResolution:32,roughTool:6,roughStepover:2,roughAllowance:.5,roughStep:2,inlayKind:'straight',inlayTool:3,inlayClearance:.1});page.$('reliefFile').files=[new File(['solid'],'a.stl')];
 for(const button of ['offsetObject','makeRelief','makeRoughing','inlayMake']){
  page.context.__leaf={name:'Leaf',paths:[square(20)]};page.get('objects=[__leaf];selected=0;invalidate()');
  answer=null;const made=page.press(button);made.catch(()=>{});await page.settle();assert.ok(answer,button);
  page.get('CNCProjects.newProject()');for(let i=0;i<6&&answer;i++){const now=answer;answer=null;now();await page.settle();}
  await assert.rejects(made,/meanwhile/,button);assert.deepEqual(page.names(),[],button);
 }
});
test('lettering is resized; what has depths for its size is not, by any way',async()=>{
 const page=await editor([{name:'Text',paths:[square(20,40)],depths:[[-1,-1,-1,-1,-1]],textOptions:{}},{name:'Tilted',paths:[square(20,40)],depths:[[-1,-2,-2,-1,-1]],textOptions:{}},{name:'Roughing',paths:[square(20,40)],depths:[[-1,-1,-1,-1,-1]]}]);
 page.load('object-properties.js');
 const width=i=>page.json(`(b=>b[2]-b[0])(bounds(objects[${i}].paths))`);page.set({shapeX:20,shapeY:20,shapeW:80,shapeH:40});
 for(const [i,free] of [[0,true],[1,false],[2,false]]){
  page.get(`selected=${i};draw()`);assert.equal(page.$('propertyWidth').disabled,!free);
  if(free)await page.press('scale');else await assert.rejects(page.press('scale'),/depths for its size/);
  assert.equal(width(i),free?80:40);
  page.$('propertyWidth').value='60';await page.$('propertyWidth').onchange();assert.equal(width(i),free?60:40);
 }
});
