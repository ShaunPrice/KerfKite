// The desktop editor's reliefs, roughing, rotary work, joinery, wizards, tiles and clearance checks against the web
// editor's. The geometry is compared function by function; the buttons by pressing the web editor's own, in a page of
// stand-ins, with the workstation's real answers, and giving the desktop editor the same drawing and fields.
const {test,before,after}=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),os=require('os'),path=require('path'),vm=require('vm');
const {spawn,execFileSync}=require('child_process');
const {ask,near,same,skip}=require('./desktop-functions.cjs');
const joinery=require('../../studio/static/joinery.js'),wizards=require('../../studio/static/project-wizards.js'),rotary=require('../../studio/static/rotary-cam.js');
const {assemble}=require('../../studio/static/design-layers.js'),layout=require('../../studio/static/layout-tools.js');
const root=path.join(__dirname,'..','..'),build=process.env.KERFKITE_BUILD||path.join(root,'build','native'),source=name=>fs.readFileSync(path.join(root,'studio','static',name),'utf8');
const program=name=>['','.exe'].flatMap(end=>[path.join(build,name+end),path.join(build,'Release',name+end)]).find(fs.existsSync);
const studio=program('kerfkite-studio'),documents=program('kerfkite_document_selftest'),none=skip||(studio&&documents?false:'kerfkite-studio is not built');

// ---- the workstation ----
let server,address,token;
before(async()=>{
  if(none)return;
  server=spawn(studio,['--port','0','--static',path.join(root,'studio','static')],{stdio:['ignore','pipe','inherit']});
  address=await new Promise((resolve,reject)=>{let said='';server.stdout.on('data',d=>{said+=d;const at=/http:\/\/127\.0\.0\.1:\d+/.exec(said);if(at)resolve(at[0]);});server.on('exit',()=>reject(Error('kerfkite-studio ended')));});
  token=(await (await fetch(address+'/api/session')).json()).token;
});
after(()=>server?.kill());
async function post(route,data){
  const answer=await (await fetch(address+'/api/'+route,{method:'POST',headers:{'Content-Type':'application/json','X-Studio-Token':token},body:JSON.stringify(data)})).json();
  if(answer.error)throw Error(answer.error);
  return answer;
}

// ---- a page ----
const app=source('app.js');
const cut=(from,to)=>{const a=app.indexOf(from),b=app.indexOf(to,a);assert.ok(a>=0&&b>a,from);return app.slice(a,b);};
const shared=cut('const fields=','function message')+cut('function editorSettings','function project()')+cut('const followed=[]','function invalidate()')+cut('function shape()','function insertPrimitive')+cut('function bounds(','$(\'move\')')
  +cut('function add(','function shape()');
const base={stock_thickness:10,operation:'line',tool_diameter:3.175,stepover:1,kerf:.1,interval:.2,hatch_angle:0,crosshatch:0,v_angle:60,v_resolution:.5,knife_offset:.25,knife_lead:1,dwell_units:'',
  protocol:'grbl',width:750,height:400,mode:'router',feed:600,power:1000,depth:1,step:.5,safe:5,plunge:100,passes:1,lead_in:0,lead_out:0,start_power:100,end_power:100,ramp_in:0,ramp_out:0,
  lead_shape:'straight',laser_pattern:'continuous',laser_dash:3,laser_gap:1,laser_bridge_count:4,drill_peck:0,drill_point_angle:118,router_entry:'plunge',entry_angle:3,entry_radius:1,pen_lift:'z',
  pen_dwell:.2,pen_up_power:0,pen_nib:0,pen_nib_angle:45,pen_tip:.4};
// Presses a button of a web module and gives what became of the drawing, what was said and what was asked.
async function press(files,button,{objects=[],settings={},selected=objects.length-1,layer='default',fields={},file,pixels,status={}}){
  const elements=new Map(),values={...base,...settings,...fields},asked=[],said=[];
  const element=id=>({id,style:{},dataset:{},hidden:false,disabled:false,textContent:'',options:[],files:file?[file]:[],firstChild:{},checked:values[id]===true,validity:{valid:true},
    value:values[id]===undefined||typeof values[id]==='boolean'?'':String(values[id]),get valueAsNumber(){return this.value===''?NaN:Number(this.value);},
    classList:{toggle(){},add(){},remove(){}},append(){},after(){},prepend(){},replaceChildren(){},addEventListener(){},setAttribute(){},setPointerCapture(){},
    querySelector:()=>element(''),querySelectorAll:()=>[],closest:()=>element(''),
    getContext:()=>new Proxy({},{get:(_,name)=>()=>name==='getImageData'?{data:pixels}:undefined,set:()=>true})});
  const $=id=>{if(!elements.has(id))elements.set(id,element(id));return elements.get(id);};
  const page={$,console,structuredClone,TextEncoder,crypto,btoa,Event:class{},MutationObserver:class{observe(){}},requestAnimationFrame(){},cancelAnimationFrame(){},performance,prompt(){},confirm:()=>true,
    document:{getElementById:$,createElement:()=>element(''),querySelector:()=>element(''),querySelectorAll:()=>[]},addEventListener(){},dispatchEvent(){},createImageBitmap:async()=>({close(){}}),
    CNCLayout:layout,CNCDesignLayers:{activeId:()=>layer,layers:()=>[]},CNCSolidLinks:{reliefStage(){},reliefLink:async()=>null,stlContent:async f=>Buffer.from(f.bytes).toString('base64')},
    CNCProtocols:{get:()=>({live_transport:true})},CNCOrnaments:{},studioSession:{relief_map:1024,rotary_stream:true},projectExtras:{},KerfJoinery:joinery,
    api:async(route,data)=>{asked.push([route,JSON.parse(JSON.stringify(data))]);return post(route,data);},message:(text,error)=>said.push([text,!!error]),download(){},
    modeUI(){},draw(){},renderToolpaths(){},renderSelection(){},canvasPoint(){},repaintActiveObject(){},svgNode(){}};
  page.window=page.globalThis=page;
  page.given={objects:structuredClone(objects),selected,status};
  vm.createContext(page);
  vm.runInContext(`let objects=given.objects,selected=given.selected,preview=null,previewProject=null,previewEpoch=0,projectsOpened=0,latest=given.status,offline=false,webMode=false;
    const own=v=>JSON.parse(JSON.stringify(v)); // the page's lists as this one's, for the checks between modules
    ${shared}
    function invalidate(){previewEpoch++;}
    function selectedObject(){if(selected<0)throw Error('Select an object');return objects[selected];}
    function task(fn){return async()=>{try{await fn();}catch(e){message(e.message,true);}};}
    function machiningProject(){return assembled(editorSettings(),objects);}`,Object.assign(page,{assembled:(s,o)=>assemble(s,o)}));
  for(const name of files)vm.runInContext(source(name),page,{filename:name});
  for(const [id,value] of Object.entries(values)){const e=$(id);if(typeof value==='boolean')e.checked=value;else e.value=String(value);}  // the panels offered their own first
  await $(button).onclick();
  const now=vm.runInContext('({objects,selected,preview,settings:editorSettings()})',page);
  return {...JSON.parse(JSON.stringify(now)),said,asked,$};
}
// Outlines with dog-bones: whether a quarter turn is drawn in twelve pieces or thirteen hangs on the last bit of an
// arc tangent, which two libraries need not agree on. Each outline then has to lie on the other.
function outlines(got,want,at,slack=.03){
  const far=(p,path)=>Math.min(...path.slice(1).map((b,i)=>{const a=path[i],l=(b[0]-a[0])**2+(b[1]-a[1])**2,t=l?Math.max(0,Math.min(1,((p[0]-a[0])*(b[0]-a[0])+(p[1]-a[1])*(b[1]-a[1]))/l)):0;return Math.hypot(p[0]-a[0]-t*(b[0]-a[0]),p[1]-a[1]-t*(b[1]-a[1]));}));
  if(got.length===want.length)try{return near(got,want,1e-9,at);}catch{}
  assert.ok(Math.abs(got.length-want.length)<=want.length/4,at);
  for(const [a,b] of [[got,want],[want,got]])for(const p of a)assert.ok(far(p,b)<slack,at);
}
const boned=o=>/dog-bones$|^Box · /.test(o.name);
const error=run=>run.said.find(([,bad])=>bad)?.[0]??null;
// The desktop editor's answer for the same press; refused by both, or the same drawing, selection and message.
function agree(run,call,args,given,slack=1e-9){
  const [answer]=ask([[call,args]]),refused=error(run);
  if(refused!==null){assert.equal(answer.error,refused,call);return null;}
  assert.ok(!('error' in answer),`${call}: ${answer.error}`);
  const {objects,selected,message,settings={}}=answer.value;
  const plain=list=>list.map(o=>boned(o)?{...o,paths:o.paths.length}:o);
  near(plain(objects),plain(run.objects),slack,call);
  objects.forEach((o,i)=>{if(boned(o))o.paths.forEach((path,j)=>outlines(path,run.objects[i].paths[j],`${call} ${o.name}`));});
  assert.equal(selected,run.selected,`${call}: the selection`);
  assert.equal(message,run.said.at(-1)[0],call);
  near({...base,...given.settings,...settings},run.settings,slack,`${call}: the settings`);
  return answer.value;
}
const drawing=({objects=[],settings={},selected=objects.length-1,layer='default'})=>({objects,settings:{...base,...settings},selected,layer});
// The program of a drawing: the web editor's request, and the desktop editor's for the file it would open.
async function programs(web,desktop,settings,rotaryOptions){
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),'kk-surfaces-')),file=path.join(folder,'a.json');
  try{
    fs.writeFileSync(file,JSON.stringify({format:'pi-cnc-studio/1',settings:{...base,...settings},objects:desktop}));
    const asks=JSON.parse(execFileSync(documents,[file],{encoding:'utf8',maxBuffer:1<<28})),wants=assemble({...base,...settings},web);
    const run=p=>rotaryOptions?post('rotary',{project:p,options:rotaryOptions}):post('generate',p);
    return [(await run(wants)).lines,(await run(asks)).lines];
  }finally{fs.rmSync(folder,{recursive:true,force:true});}
}

// ---- generated cases ----
let state=2026;
const random=()=>{state=(state*1103515245+12345)%2147483648;return state/2147483648;};
const between=(a,b)=>a+(b-a)*random(),whole=(a,b)=>Math.floor(between(a,b+1)),pick=list=>list[whole(0,list.length-1)];
const rectangle=(x,y,w,h)=>[[x,y],[x+w,y],[x+w,y+h],[x,y+h],[x,y]];
const ell=(x,y,a,b,t)=>[[x,y],[x+a,y],[x+a,y+t],[x+t,y+t],[x+t,y+b],[x,y+b],[x,y]];
const star=(x,y,r,n)=>{const p=Array.from({length:n},(_,i)=>{const a=2*Math.PI*i/n,d=r*between(.45,1);return [x+d*Math.cos(a),y+d*Math.sin(a)];});return [...p,[...p[0]]];};
const outline=()=>{const p=pick([()=>rectangle(between(0,50),between(0,50),between(1,60),between(1,60)),()=>ell(between(0,50),between(0,50),between(20,60),between(20,60),between(3,15)),()=>star(80,80,between(5,60),whole(3,14))])();return random()<.4?p.reverse():p;};

test('dog-bones, nesting in rows, V inlays and areas',{skip:none},()=>{
  const bones=[...Array.from({length:300},()=>[outline(),between(.05,8),{side:pick(['inside','outside']),...(random()<.2?{steps:whole(3,20),minAngle:between(0,40),maxAngle:between(100,180)}:{})}]),
    [rectangle(0,0,20,20),1.6],[rectangle(0,0,20,20),0],[rectangle(0,0,20,20),51],[rectangle(0,0,20,20),1,{side:'left'}],[[[0,0],[1,0],[0,0]],1],[[[0,0],[10,0],[10,10],[0,10]],1],
    [[[0,0],[10,0],[10,0],[20,.2],[20,20],[0,20],[0,0]],1],[[[0,0],[0,0],[1,0],[0,0]],1],[rectangle(0,0,4,4),1.6]];
  ask(bones.map(args=>['joinery.dogbone',args])).forEach((answer,i)=>{
    let want=null;try{want=joinery.dogbone(...structuredClone(bones[i]));}catch{}
    if(!want)return assert.ok('error' in answer,`dogbone ${i}`);
    assert.deepEqual([answer.value.corners,answer.value.skipped],[want.corners,want.skipped]);outlines(answer.value.path,want.path,`dogbone ${i}`,bones[i][1]*.04);
  });
  same('joinery.area',Array.from({length:40},()=>[outline()]),joinery.area);
  same('joinery.nest',[...Array.from({length:200},()=>[Array.from({length:whole(1,14)},()=>({w:between(0,70),h:between(0,70)})),between(60,400),between(60,400),between(0,8),{rotate:random()<.5}]),
    [[],100,100],[[{w:1,h:1}],0,10],[[{w:1,h:1}],10,10,-1],[[{w:200,h:10}],150,120,4],[[{w:10,h:140}],150,120,4,{rotate:true}],[[{w:10,h:10},{w:10,h:10}],20,10,0],[[{w:-1,h:1}],10,10]],joinery.nest);
  same('joinery.vInlay',[...Array.from({length:300},()=>{const d=between(.4,26);return [between(8,175),between(1,101),d,between(.1,d*1.1),between(.1,12),pick([.1,.2,.05,1,between(.1,1)])];}),
    [60,12.7,4,3,1.5],[60,12.7,4,3.9,1.5],[60,12.7,4,3.95,1.5]],joinery.vInlay);
});
test('nesting by outline',{skip:none},()=>{
  const parts=n=>Array.from({length:n},()=>({paths:[outline(),...(random()<.2?[outline()]:[])],fixed:random()<.2}));
  same('joinery.nestShapes',[...Array.from({length:60},()=>[parts(whole(1,9)),between(150,500),between(150,500),pick([0,2,between(0,10)]),{turns:pick(['none','quarter',45,15,120]),...(random()<.3?{cell:between(.6,3)}:{})}]),
    [parts(3),300,300],[[],100,100],[[{paths:[]}],100,100],[[{paths:[[[0,0]]]}],100,100],[[{paths:[rectangle(0,0,200,10)]}],100,100,2],[[{paths:[rectangle(0,0,99,99)]},{paths:[rectangle(0,0,99,99)]}],100,100,2],
    [parts(1),300,300,2,{turns:7}],[parts(1),300,300,2,{turns:'half'}],[parts(1),300,300,-2],[parts(1),20000,300,2],[[{paths:[[[0,0],[40,30]]]}],100,100,1]],joinery.nestShapes);
});
test('the wizards’ boxes, dividers and signs',{skip:none},()=>{
  const edge=()=>random()<.3?null:{count:pick([3,5,7,9]),male:random()<.5};
  same('wizards.fingers',Array.from({length:100},()=>[between(1,500),between(1,60)]),wizards.fingers);
  same('wizards.panel',Array.from({length:100},()=>[between(30,200),between(30,200),between(1,9),[edge(),edge(),edge(),edge()],between(-.3,.3)]),wizards.panel);
  same('wizards.box',Array.from({length:200},()=>[{width:between(5,300),depth:between(5,300),height:between(5,200),thickness:between(.4,12),fit:between(-1.05,1.05),lid:random()<.5,...(random()<.7?{finger:between(1,60)}:{})}]),wizards.box);
  same('wizards.dividers',[...Array.from({length:200},()=>[{width:between(8,400),depth:between(8,400),height:between(1,100),thickness:between(.4,8),columns:whole(0,9),rows:whole(0,9),...(random()<.5?{fit:between(-.5,.5)}:{})}]),
    [{width:100,depth:100,height:20,thickness:3,columns:1,rows:1}],[{width:100,depth:100,height:20,thickness:3,columns:2.5,rows:2}]],wizards.dividers);
  same('wizards.sign',Array.from({length:200},()=>[{width:between(8,300),height:between(8,300),radius:pick([0,between(0,60)]),hole:pick([0,between(0,55)]),...(random()<.5?{inset:between(0,60)}:{})}]),wizards.sign);
});
test('the joinery panel’s buttons',{skip:none},async()=>{
  const files=['joinery.js'];
  for(let i=0;i<40;i++){
    const objects=[{name:'Keep',designLayerId:'default',paths:[rectangle(0,0,5,5)]},{name:pick(['Slot','Slot · dog-bones']),shape:{kind:'rectangle'},gear:null,paths:[outline(),...(random()<.3?[[[0,0],[9,9]]]:[]),...(random()<.4?[rectangle(75,75,8,6)]:[])]}];
    const given={objects,settings:{tool_diameter:pick([3.175,6,1.5])},fields:{dogboneSide:pick(['inside','outside']),dogboneRadius:pick([.8,1.64,3.05,6])}};
    agree(await press(files,'dogboneApply',given),'joinery.dogboneApply',[drawing(given),given.fields],given);
  }
  for(let i=0;i<36;i++){
    const w=between(8,70),h=between(8,50),shape=pick([()=>rectangle(60,60,w,h),()=>ell(60,60,w+20,h+20,9),()=>star(120,120,between(10,40),whole(5,12))])();
    const v=random()<.6,given={objects:[{name:'Leaf',paths:[random()<.3?shape.reverse():shape],operationSettings:{tool_id:pick([1,2,3])}}],layer:pick(['default','walnut']),settings:{width:pick([750,750,200]),v_resolution:pick([.5,.1,0]),step:pick([.5,0,20])},
      fields:{inlayKind:v?'v':'straight',inlayTool:pick([3.175,6,1,.05]),inlayClearance:pick([0,.1,.35,2.5,1.6]),inlayAngle:pick([60,90,30]),inlayVDiameter:pick([12.7,6,32]),inlayDepth:pick([4,2,3.3]),inlayStart:pick([3,1.5,1.9]),inlayAbove:pick([1.5,.7])}};
    agree(await press(files,'inlayMake',given),'joinery.inlayMake',[drawing(given),given.fields],given,1e-7);
  }
  for(let i=0;i<16;i++){
    const objects=Array.from({length:whole(1,8)},(_,k)=>({name:'Part '+k,paths:[outline()],...(random()<.2?{output:false}:{}),...(random()<.2?{gear:{x:3,y:'a',teeth:9}}:{}),...(random()<.2?{surface:{x:1,y:2.5}}:{}),...(random()<.3?{shape:{kind:'r'},rotationPivot:[1,2]}:{})}));
    const given={objects,settings:{width:pick([300,420]),height:pick([200,300]),operation:pick(['line','outside']),tool_diameter:pick([3,5])},fields:{nestGap:pick([0,4,5.5]),nestMargin:pick([0,2,3.25,101]),nestTurns:pick(['quarter','none','45','15'])}};
    agree(await press(files,'nestApply',given),'joinery.nestApply',[drawing(given),given.fields],given);
  }
  for(const button of ['dogboneApply','inlayMake','nestApply']){
    const given={objects:[],fields:{dogboneSide:'inside',dogboneRadius:2,inlayKind:'straight',inlayTool:3,inlayClearance:.1,nestGap:1,nestMargin:1,nestTurns:'none'}};
    agree(await press(files,button,given),'joinery.'+button,[drawing(given),given.fields],given);
  }
  for(const tool of [3.175,6,0,1.234])assert.equal(ask([['joinery.reliefRadius',[{tool_diameter:tool}]]])[0].value,Math.ceil(((tool/2||1.5875)+.05)*100-1e-9)/100);
});
test('the holes of a part are relieved for the cutter that runs inside them',{skip:none},async()=>{
  // A part with a mortise and a notch, cut round the outside; and the same outlines as a pocket with an island.
  const part=[[[10,10],[90,10],[90,60],[60,60],[60,40],[40,40],[40,60],[10,60],[10,10]],rectangle(20,20,20,10)];
  for(const [side,corners] of [['outside',6],['inside',6]]){
    const given={objects:[{name:'Part',paths:part}],fields:{dogboneSide:side,dogboneRadius:1.64}},run=await press(['joinery.js'],'dogboneApply',given);
    agree(run,'joinery.dogboneApply',[drawing(given),given.fields],given);
    const hole=run.objects[0].paths[1],box=layout.extent({paths:[hole]});
    assert.match(run.said.at(-1)[0],new RegExp(`^${corners} dog-bone corners`));
    // The mortise grows at its corners; an island, with no corner that turns in, stays as it is.
    if(side==='outside')assert.ok(box[0]<20&&box[1]<20&&box[2]>40&&box[3]>30,`${box}`);else assert.deepEqual(hole,part[1]);
  }
});
test('nesting says when the cutter is wider than the gap',{skip:none},async()=>{
  for(const [own,gap,said] of [[undefined,4,true],[undefined,6,false],[{mode:'router',operation:'line',tool_diameter:6},4,false],[{mode:'router',operation:'outside',tool_diameter:3},4,false]]){
    const objects=[0,1].map(k=>({name:'Part '+k,paths:[rectangle(0,0,40,20)],...(own?{operationSettings:own}:{})}));
    const given={objects,settings:{operation:'outside',tool_diameter:6},fields:{nestGap:gap,nestMargin:3,nestTurns:'none'}},run=await press(['joinery.js'],'nestApply',given);
    agree(run,'joinery.nestApply',[drawing(given),given.fields],given);
    assert.equal(/nest again with a gap of at least 6 mm/.test(run.said.at(-1)[0]),said);
  }
});
test('a straight inlay goes together where the shape turns in',{skip:none},async()=>{
  const size=paths=>Math.abs(paths.reduce((sum,path)=>sum+path.slice(1).reduce((s,b,i)=>s+path[i][0]*b[1]-b[0]*path[i][1],0)/2,0)),geometry=async(action,distance,...shapes)=>
    (await post('geometry',{action,distance,objects:shapes.map(paths=>({paths}))}).catch(e=>{if(/empty/.test(e.message))return {paths:[]};throw e;})).paths;
  const hole=rectangle(30,30,15,15),wall=rectangle(36,30,2,15),two=[rectangle(20,20,20,20),rectangle(42,20,20,20)];
  for(const [shape,turns] of [[[rectangle(20,20,40,24)],false],[[ell(20,20,50,45,20)],true],[[rectangle(15,15,45,45),hole],true],[[rectangle(15,15,45,45),wall],true],[two,true]])for(const tool of [3.175,6]){
    const given={objects:[{name:'Part',paths:shape}],fields:{inlayKind:'straight',inlayTool:tool,inlayClearance:.1}},run=await press(['joinery.js'],'inlayMake',given);
    agree(run,'joinery.inlayMake',[drawing(given),given.fields],given,1e-7);
    const [pocket,plug]=run.objects.slice(1).map(o=>o.paths),shift=-(Math.max(...shape.flat().map(p=>p[0]))-Math.min(...shape.flat().map(p=>p[0]))+tool*2+4);
    // What each cut leaves: the ground the cutter covers in the pocket, and all it cannot reach from outside the plug.
    const open=await geometry('offset',tool/2,await geometry('offset',-tool/2,pocket)),left=await geometry('offset',-tool/2,await geometry('offset',tool/2,plug));
    const over=await geometry('difference',0,left.map(path=>path.map(([x,y])=>[x+shift,y])),open);
    assert.ok(size(over)<1e-3,`${size(over)} mm² of the plug meets the wall with a ${tool} mm cutter`);
    if(!turns)assert.deepEqual(pocket,shape);  // the shape itself, where nothing is in the way
    assert.equal(/Where the shape turns in/.test(run.said.at(-1)[0]),turns);
  }
});
test('the project wizards’ button',{skip:none},async()=>{
  const first={boxWidth:120,boxDepth:80,boxHeight:60,boxThickness:6,boxFinger:18,boxFit:0,boxLid:false,boxDogbones:true,dividerWidth:200,dividerDepth:150,dividerHeight:40,dividerThickness:3,dividerColumns:3,dividerRows:2,dividerFit:0,
    signWidth:200,signHeight:100,signRadius:10,signHole:5,signInset:12,wizardGap:6};
  for(let i=0;i<40;i++){
    const fields={...first,wizardKind:pick(['box','dividers','sign']),boxLid:random()<.5,boxDogbones:random()<.7,boxFinger:pick([18,7,12]),boxFit:pick([0,.05,-.1]),boxWidth:pick([120,2,180.5]),dividerColumns:pick([3,1,5]),dividerRows:pick([2,1]),signHole:pick([5,0]),signRadius:pick([10,0,60]),wizardGap:pick([6,0,120])};
    const given={objects:random()<.5?[{name:'a',paths:[rectangle(0,0,1,1)]}]:[],layer:pick(['default','birch']),settings:{mode:pick(['router','laser','knife']),width:pick([750,400,90]),tool_diameter:pick([3.175,9])},fields};
    const run=await press(['project-wizards.js'],'wizardAdd',given),made=agree(run,'wizards.add',[drawing(given),fields],given);
    if(made)assert.equal(made.note,run.$('wizardStatus').textContent);
    if(!made||given.settings.mode!=='router')continue;
    // Round the outside with the cutter that is set: every part stays on the sheet and whole.
    const parts=made.objects.slice(given.objects.length),tool=given.settings.tool_diameter,box=parts.map(o=>layout.extent(o));
    for(const b of box)assert.ok(b[0]>=tool/2-1e-9&&b[1]>=tool/2-1e-9&&b[2]<=given.settings.width-tool/2+1e-9,`${b} with ${tool}`);
    if(fields.wizardKind!=='sign')box.forEach((a,i)=>box.slice(0,i).forEach(b=>assert.ok(Math.max(a[0]-b[2],b[0]-a[2],a[1]-b[3],b[1]-a[3])>=tool-1e-9,`${a} and ${b} with ${tool}`)));
    const slot=fields.wizardKind==='dividers'?3+fields.dividerFit:null;
    if(slot)assert.equal(/3\.00 mm wide and will not be cut with a cutter of/.test(made.note),tool>=slot,made.note);
  }
});

const stl=()=>{  // a pyramid on a base plate
  const apex=[20,20,10],corners=[[0,0,0],[40,0,0],[40,40,0],[0,40,0]],facets=corners.map((c,i)=>[c,corners[(i+1)%4],apex]);
  facets.push([corners[0],corners[2],corners[1]],[corners[0],corners[3],corners[2]]);
  return Buffer.from('solid pyramid\n'+facets.map(f=>'facet normal 0 0 1\nouter loop\n'+f.map(v=>`vertex ${v.join(' ')}\n`).join('')+'endloop\nendfacet\n').join('')+'endsolid pyramid\n');
};
const place={shapeX:20,shapeY:20,shapeW:80,shapeH:80,reliefDepth:3,reliefTool:'ball',reliefAllowance:0,reliefResolution:48};
const pixels=side=>{const rgba=new Uint8ClampedArray(side*side*4),rgb=Buffer.alloc(side*side*3);for(let i=0;i<side*side;i++){for(let k=0;k<3;k++)rgb[i*3+k]=rgba[i*4+k]=whole(0,255);rgba[i*4+3]=255;}return {rgba,rgb:rgb.toString('base64')};};
test('a relief from an image or an STL: the request, the object, and the program of both',{skip:none},async()=>{
  const file={name:'pyramid.stl',size:900,bytes:stl()},model={stl:true,bytes:file.bytes.toString('base64')};
  for(const change of [{},{reliefTool:'flat',reliefAllowance:.4},{shapeX:700},{shapeW:0},{reliefResolution:200},{reliefResolution:15},{reliefResolution:20.5}]){
    const fields={...place,...change},given={file,fields,settings:{mode:'laser',operation:'pocket',stepover:1.5,tool_diameter:3}};
    const run=await press(['advanced-editor.js'],'makeRelief',given),refused=error(run),[request]=ask([['relief.request',[drawing(given),fields,model]]]);
    if(!run.asked.length){if(fields.reliefResolution!==20.5)assert.equal(request.error,refused);continue;}  // the desktop field takes whole numbers only
    near(request.value,run.asked[0][1]);
    const made=agree(run,'relief.add',[drawing(given),file.name,await post('relief',request.value)],given);
    if(made&&!change.reliefTool){
      const [want,got]=await programs(run.objects,made.objects,{...given.settings,...made.settings});
      assert.ok(want.length>200);assert.deepEqual(got,want);
    }
  }
  for(const side of [16,64,256,300,1024]){
    const map=pixels(side),fields={...place,reliefResolution:side},given={file:{name:'map.png',size:9},pixels:map.rgba,fields,settings:{stepover:3,tool_diameter:6}};
    const run=await press(['advanced-editor.js'],'makeRelief',given),[request]=ask([['relief.request',[drawing(given),fields,{bytes:map.rgb}]]]);
    near(request.value,run.asked[0][1],1e-15);
    agree(run,'relief.add',[drawing(given),'map.png',await post('relief',request.value)],given);
  }
  const map=pixels(16),given={file:{name:'map.png',size:9},pixels:map.rgba,fields:{...place,reliefResolution:1025}};
  assert.equal(ask([['relief.request',[drawing(given),given.fields,{bytes:map.rgb}]]])[0].error,error(await press(['advanced-editor.js'],'makeRelief',given)));
});
test('roughing: the request, both strategies, the tool numbers, and the same program',{skip:none},async()=>{
  const file={name:'pyramid.stl',size:900,bytes:stl()},model={stl:true,bytes:file.bytes.toString('base64')},rough={roughStrategy:'raster',roughTool:6.35,roughStep:2,roughAllowance:.5,roughStepover:2.5};
  const finish=(change={})=>({name:'Relief · pyramid.stl',paths:[[[20,20],[90,20]]],depths:[[-1,-2]],surface:{tool_shape:'ball',tool_diameter:3.175},...change});
  const cases=[[{},[]],[{},[{name:'a',paths:[rectangle(0,0,9,9)],operationSettings:{tool_id:1}},finish(),{name:'b',paths:[rectangle(0,0,9,9)]}]],
    [{roughStrategy:'adaptive'},[finish({operationSettings:{feed:90,tool_id:7}})]],[{roughStrategy:'adaptive',roughStepover:1.2,roughTool:3},[finish({surface:{tool_shape:'flat'},operationSettings:{feed:90,tool_id:'x'}})]],
    [{roughStepover:9},[]],[{roughTool:.05},[]],[{roughStrategy:'adaptive',roughStepover:.3},[]],[{roughStep:.75,roughAllowance:0},[finish()]],[{},[],{width:90}],
    // Deeper than 10 mm, and a deepest pass that is not a whole number of thousandths.
    [{reliefDepth:19},[]],[{reliefDepth:7.6543,roughAllowance:.3},[]]];
  for(const [change,objects,settings={}] of cases){
    const fields={...place,reliefDepth:8,...rough,...change},given={file,fields,objects,layer:pick(['default','oak']),settings:{mode:'laser',feed:700,...settings}};
    const run=await press(['advanced-editor.js','relief-roughing.js'],'makeRoughing',given),[relief]=ask([['relief.request',[drawing(given),fields,model]]]),[request]=ask([['relief.roughingRequest',[relief.value,fields]]]);
    if(!run.asked.length){assert.equal(request.error,error(run));continue;}
    near(request.value,run.asked[0][1]);
    const made=agree(run,'relief.addRoughing',[drawing(given),file.name,await post('relief-roughing',request.value),fields],given);
    if(!made)continue;
    const only=list=>list.filter(o=>o.name.startsWith('Relief roughing')),[want,got]=await programs(only(run.objects),only(made.objects),{...given.settings,...made.settings});
    assert.ok(want.length>100);assert.deepEqual(got,want);
    // Each pass carries its level and is cut once.
    assert.equal(want.filter(line=>line.startsWith('G1 Z')).length,only(run.objects).reduce((n,o)=>n+o.paths.length,0));
  }
});

const setupFields={rotaryDiameter:50,rotaryAxis:'Y',rotaryAngle:0,rotaryDirection:'1',rotaryPost:'grblhal',rotaryOutput:'A',rotaryFeed:'surface',rotaryFixture:false,rotaryMin:0,rotaryMax:300,rotaryRadius:0,rotaryCycles:6};
const setupOf=f=>({diameter:f.rotaryDiameter,wrap_axis:f.rotaryAxis,angle_offset:f.rotaryAngle,direction:Number(f.rotaryDirection),postprocessor:f.rotaryPost,output_axis:f.rotaryOutput,feed_reference:f.rotaryFeed,
  ...(f.rotaryFixture?{fixture:{axial_min:f.rotaryMin,axial_max:f.rotaryMax,min_radius:f.rotaryRadius}}:{})});
test('round a cylinder: the border, the seam, and the same program from both editors and the standalone post',{skip:none},async()=>{
  const files=['rotary-editor.js'];
  for(let i=0;i<30;i++){
    const f={...setupFields,rotaryDiameter:pick([50,10,33.3]),rotaryAxis:pick(['X','Y']),rotaryAngle:pick([0,15,-720.5]),rotaryDirection:pick(['1','-1']),rotaryPost:pick(['grblhal','linuxcnc','xpro-v5']),rotaryFeed:pick(['surface','cut']),rotaryCycles:pick([6,1,3,0,2.5,61])};
    f.rotaryOutput=f.rotaryPost==='xpro-v5'?'A':pick(['A','B','C']);
    const setup=setupOf(f),given={fields:f,layer:pick(['default','hull']),settings:{protocol:f.rotaryPost,width:pick([60,300]),height:pick([18,200]),feed:pick([600,1234.5]),depth:pick([.5,1.25]),step:2}};
    const run=await press(files,'rotaryBorder',given),refused=run.$('rotaryStatus').textContent,[answer]=ask([['rotary.border',[drawing(given),setup,f]]]);
    if(!run.objects.length){assert.equal(answer.error,refused);continue;}
    near(answer.value.objects,run.objects);assert.equal(answer.value.message,refused);assert.equal(answer.value.selected,run.selected);
    const settings={...given.settings,...answer.value.settings};
    near({...base,...settings},run.settings);
    const project=assemble({...base,...settings},answer.value.objects),seam=await press(files,'rotarySeam',{...given,settings,objects:run.objects}),[found]=ask([['rotary.seam',[project,setup]]]);
    assert.equal(found.value,seam.$('rotaryStatus').textContent);assert.match(found.value,/^1 seam/);
    const [want,got]=await programs(run.objects,answer.value.objects,settings,setup);
    assert.ok(want.length>60);assert.deepEqual(got,want);
    const alone=rotary.generate(project,setup).lines,code=lines=>lines.map(l=>l.replace(/ F[\d.]+$/,''));  // its feeds may differ in their last places
    assert.deepEqual(code(want),code(alone));
  }
});
test('the seam check, the preview’s description and the refusals',{skip:none},async()=>{
  const files=['rotary-editor.js'],turn=Math.PI*10,f={...setupFields,rotaryDiameter:10},setup=setupOf(f),settings={protocol:'grblhal',width:40,height:40,power:750,feed:600};
  const wave=change=>({name:'w',paths:[[[3,0],[6,turn/2],[3,turn]]],...change});
  const cases=[['router',[wave({depths:[[-.25,-.8,-.25]]})]],['router',[wave({depths:[[-.25,-.8,-.5]]})]],['router',[wave()]],['laser',[wave({powers:[[.2,.8,.2]]})]],['laser',[wave({powers:[[.2,.8,.3]]})]],['laser',[wave({powers:[[.2,.8,.2]]}),wave({paths:[[[9,0],[9,turn]]]})]],
    ['router',[{name:'none',paths:[[[1,1],[2,2]]]}]],['router',[wave({paths:[[[3,0],[4,turn]]]})]],['pen',[wave()]]];
  for(const [mode,objects] of cases){
    const given={objects,fields:f,settings:{...settings,mode}},run=await press(files,'rotarySeam',given),[answer]=ask([['rotary.seam',[assemble({...base,...given.settings},objects),setup]]]);
    assert.equal(answer.value??answer.error,run.$('rotaryStatus').textContent);
    const shown=await press(files,'rotaryPreview',given),metrics=shown.$('rotaryMetrics').textContent;
    if(shown.preview)assert.equal(ask([['rotary.describe',[shown.preview,setup]]])[0].value,metrics);
  }
  same('rotary.setup',[[{}],[{diameter:12,wrap_axis:'X',angle_offset:3,direction:-1,postprocessor:'xpro-v5',output_axis:'A',feed_reference:'cut',fixture:{axial_min:1,axial_max:9,min_radius:2}}],[{fixture:{}}]],
    o=>({diameter:o.diameter??50,wrap_axis:o.wrap_axis??'Y',angle_offset:o.angle_offset??0,direction:o.direction??1,postprocessor:o.postprocessor??'linuxcnc',output_axis:o.output_axis??'A',feed_reference:o.feed_reference??'surface',
      ...(o.fixture?{fixture:{axial_min:o.fixture.axial_min??0,axial_max:o.fixture.axial_max??300,min_radius:o.fixture.min_radius??0}}:{})}));
  // What stands in the way of streaming, and what the run is given.
  const idle={connected:true,protocol:'grblhal',rotary_axes:['A'],state:'Idle',active:false};
  for(const [status,protocol,post,confirmed] of [[idle,'grblhal','grblhal',true],[idle,'grblhal','grblhal',false],[idle,'grbl','grblhal',true],[idle,'linuxcnc','linuxcnc',true],[{},'grblhal','grblhal',true],[{...idle,protocol:'grbl'},'grblhal','grblhal',true],
    [{...idle,rotary_axes:['B']},'grblhal','grblhal',true],[{...idle,rotary_axes:null},'grblhal','grblhal',true],[{...idle,state:'Run',active:true},'grblhal','grblhal',true],[{...idle,state:'Hold'},'grblhal','grblhal',true]]){
    const fields={...f,rotaryPost:post},given={objects:[wave()],fields,settings:{...settings,protocol},status},run=await press(files,'rotaryPreview',given);
    if(error(run)||!run.preview){assert.fail(run.$('rotaryStatus').textContent);}
    const ways=run.$('rotaryAvailability').textContent,[blocked]=ask([['rotary.blocked',[setupOf(fields),status,protocol]]]);
    assert.equal(blocked.value,/^Target/.test(ways)?'':ways);
  }
});
test('streaming takes the reviewed setup, or says why not',{skip:none},async()=>{
  const f={...setupFields},previewed=setupOf(f),idle={connected:true,protocol:'grblhal',rotary_axes:['A'],state:'Idle'};
  const web=(status,protocol,confirmed,post='grblhal')=>{  // KerfKiteRotary.request, cut from its source
    const text=source('rotary-editor.js'),a=text.indexOf('  function request(project, job) {'),b=text.indexOf('  window.KerfKiteRotary=');
    return vm.runInNewContext(`${text.slice(a,b)};request({protocol:${JSON.stringify(protocol)}},{})`,{current:()=>({options:{...previewed,postprocessor:post}}),window:{studioSession:{rotary_stream:true}},latest:status,$:()=>({checked:confirmed})});
  };
  for(const args of [[idle,'grblhal',true],[idle,'grblhal',false],[idle,'grbl',true],[{},'grblhal',true],[{...idle,protocol:'xpro-v5'},'grblhal',true],[{...idle,rotary_axes:[]},'grblhal',true],[idle,'linuxcnc',true,'linuxcnc']]){
    let want,refused=null;
    try{want=JSON.parse(JSON.stringify(web(...args)));}catch(e){refused=e.message;}
    const [answer]=ask([['rotary.run',[{...previewed,postprocessor:args[3]??'grblhal'},args[0],args[1],args[2]]]]);
    if(refused)assert.equal(answer.error,refused);else assert.deepEqual(answer.value,want);
  }
  assert.ok('error' in ask([['rotary.run',[null,idle,'grblhal',true]]])[0]);
});

test('tiles, clearance and the simulated stock',{skip:none},async()=>{
  const objects=[{name:'a',paths:[rectangle(20,20,500,260),[[20,20],[520,280]]]}],settings={...base,width:600,height:300,depth:1.5,step:1.5};
  const project=assemble(settings,objects),plan=await post('tile',{project,tile_width:200.5,tile_height:150}),text=source('tiling.js');
  const line=(from,to)=>{const a=text.indexOf(from)+from.length;return text.slice(a,text.indexOf(to,a));};
  const state=vm.runInNewContext("`"+line("$('tileState').textContent=`",";\n for("),{plan});
  assert.equal(ask([['tiles.state',[plan]]])[0].value,state);
  assert.equal(ask([['tiles.state',[null]]])[0].value,'No tiles yet');
  for(const tile of [...plan.tiles,{...plan.tiles[0],holes:1},{...plan.tiles[0],holes:3}]){
    assert.equal(ask([['tiles.label',[tile]]])[0].value,vm.runInNewContext(line('label.textContent=',';'),{tile}));
    assert.equal(ask([['tiles.file',[tile]]])[0].value,vm.runInNewContext(line('const name=tile=>',';'),{tile}));
  }
  const fixture=source('fixture-collision.js'),piece=(from,to)=>{const a=fixture.indexOf(from)+from.length;return fixture.slice(a,fixture.indexOf(to,a));};
  const job=await post('generate',ask([['fixtures.lessonJob',[]]])[0].value);
  assert.deepEqual(job,await post('generate',vm.runInNewContext(`(${piece("await api('generate', ",');')})`)));
  for(const y of [21,40]){
    const [request]=ask([['fixtures.lesson',[job.lines,y]]]);
    assert.deepEqual(request.value,JSON.parse(JSON.stringify(vm.runInNewContext(`(${piece("report = await api('fixture-collision', {lines",');').replace(/^/,'{lines')})`,{job,y}))));
    const report=await post('fixture-collision',request.value);
    assert.equal(ask([['fixtures.clearance',[report]]])[0].value,vm.runInNewContext(piece('summary.textContent = ',';'),{report}));
    assert.deepEqual(ask([['fixtures.contacts',[report]]])[0].value,report.events.map(event=>vm.runInNewContext(piece('item.textContent = ',';'),{event})));
  }
  // The stock of a preview: the request the 3D preview's button makes.
  const advanced=source('advanced-editor.js'),a=advanced.indexOf("await api('simulate',")+"await api('simulate',".length,literal=advanced.slice(a,advanced.indexOf(');if(preview!==made)',a));
  const setup=advanced.slice(advanced.indexOf('const job=JSON.parse(previewProject)'),advanced.indexOf('const stock=await'));
  const circle=[{name:'a',paths:[Array.from({length:65},(_,i)=>[40+15*Math.cos(i*Math.PI/32),40+15*Math.sin(i*Math.PI/32)]).map((p,i,all)=>i===64?all[0]:p)]}];
  // The cutter is the job's own, also where an object or its layer brings it and the fields stand at another.
  const own=(operationSettings,extra={})=>circle.map(o=>({...o,...extra,operationSettings})),layer=[{id:'default',name:'Default',color:'#176a9a',visible:true,output:true,settings:{tool_diameter:8}}];
  for(const [change,made,layers,cutter] of [[{},objects,,[settings.tool_diameter,'ball',settings.v_angle]],[{operation:'vcarve',v_angle:90},circle,,[settings.tool_diameter,'v',90]],[{operation:'drill',tool_diameter:30},circle,,[30,'drill',118]],
    [{},own({tool_diameter:6,tool_shape:'flat'}),,[6,'flat',settings.v_angle]],[{},own({operation:'vcarve',v_angle:45}),,[settings.tool_diameter,'v',45]],[{operation:'vcarve'},own({operation:'line',tool_diameter:2}),,[2,'ball',settings.v_angle]],[{},circle,layer,[8,'ball',settings.v_angle]]]){
    const s={drill_point_angle:118,...settings,...change},project=JSON.parse(JSON.stringify(assemble(s,made,layers))),preview=await post('generate',project);
    const want=vm.runInNewContext(`${setup};(${literal})`,{preview,previewProject:JSON.stringify(project),$:id=>({value:id==='reliefTool'?'ball':s[id]})});
    assert.deepEqual([want.tool_diameter,want.tool_shape,want.v_angle],cutter);
    near(ask([['stock.request',[preview,project,'ball']]])[0].value,JSON.parse(JSON.stringify(want)));
  }
  for(const [preview,s] of [[null,settings],[{bounds:[0,0,1,1],segments:[]},{...settings,mode:'laser'}]])assert.ok('error' in ask([['stock.request',[preview,s,'ball']]])[0]);
});
