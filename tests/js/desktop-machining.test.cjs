// The desktop editor's machining part against the web editor: its calculations against the modules, and its projects
// and G-code against the web editor's own scripts, run over a page of stand-ins and worked by the same fields and buttons.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),os=require('os'),path=require('path'),vm=require('vm');
const {spawnSync}=require('child_process');
const {ask,near,same,skip}=require('./desktop-functions.cjs');
const root=path.join(__dirname,'..','..'),web=path.join(root,'studio','static'),read=name=>fs.readFileSync(path.join(web,name),'utf8');
const build=process.env.KERFKITE_BUILD||path.join(root,'build','native');
const cam=['','.exe'].flatMap(end=>[path.join(build,'kerfkite-cam'+end),path.join(build,'Release','kerfkite-cam'+end)]).find(fs.existsSync);
const clone=value=>JSON.parse(JSON.stringify(value));
let seed=20261223;
const random=()=>{seed=seed+0x6D2B79F5|0;let t=Math.imul(seed^seed>>>15,1|seed);t=t+Math.imul(t^t>>>7,61|t)^t;return((t^t>>>14)>>>0)/4294967296;};
const pick=list=>list[Math.floor(random()*list.length)],whole=(a,b)=>a+Math.floor(random()*(b-a+1)),places=(v,n=2)=>Number(v.toFixed(n));

// ---- the calculations ----
test('numbers are rounded and written as the web editor writes them',{skip},()=>{
  const cases=[];
  for(let i=0;i<4000;i++){const n=whole(0,6);cases.push([pick([1,-1])*(i%4?random()*10**whole(-4,6):whole(0,4000)/pick([2,4,8,16,32,1000])),n]);}
  same('machining.fixed',cases,(v,n)=>{const text=v.toFixed(n);return Number(text)===0?text.replace('-',''):text;});
  same('machining.text',[...cases.map(([v])=>[v]),...[0,1e21,1e-7,1.5e-7,1e-6,123456789012345680000,1e300,.1,100].map(v=>[v])],String);
  same('machining.hypot',cases.map(([v],i)=>[v,cases[(i*7+1)%cases.length][0]]),Math.hypot,0);
});
test('tool library',{skip},()=>{
  const lib=require(path.join(web,'tool-library.js')),start=lib.starter();
  same('tool-library.starter',[[]],lib.starter);
  same('tool-library.names',[[]],()=>({shapes:lib.SHAPES,cuts:lib.CUTS,rigidity:Object.fromEntries(Object.entries(lib.RIGIDITY).map(([k,v])=>[k,v.name])),materials:Object.fromEntries(lib.MATERIALS.map(m=>[m.id,m.name]))}));
  const raw=[...start.tools,null,[],{},{name:' Bit ',shape:'flat',diameter:'3.175',flutes:2,number:'4',notes:' spare '},{name:'V',shape:'v',diameter:6},{name:'',shape:'flat',diameter:3},
    {name:'x',shape:'cone',diameter:3},{name:'x',shape:'flat',diameter:0},{name:'x',shape:'flat',diameter:'three'},{name:'x',shape:'flat',diameter:3,flutes:1.5},{name:'x',shape:'v',diameter:3,angle:5},
    {name:'x',shape:'flat',diameter:3,number:1000},{name:'x\ny',shape:'flat',diameter:3},{name:'é'.repeat(80),shape:'drill',diameter:3,flutes:null},{name:'é'.repeat(81),shape:'drill',diameter:3},
    {name:'x',shape:'flat',diameter:3,notes:'n'.repeat(300),number:''},{name:'x',shape:'flat',diameter:3,number:null}];
  same('tool-library.tool',raw.map(v=>[v]),lib.tool);
  same('tool-library.machine',[{},null,{minRpm:20000,maxRpm:10000},{rigidity:'wobbly'},{rigidity:'light',maxFeed:'900'},{maxFeed:5},{minRpm:null},{minRpm:''}].map(v=>[v]),lib.machine);
  same('tool-library.library',[start,{format:'other',tools:[]},{format:lib.FORMAT},{format:lib.FORMAT,tools:[start.tools[0],{...start.tools[0],name:start.tools[0].name.toUpperCase()}]},{format:lib.FORMAT,tools:[]},
    {format:lib.FORMAT,tools:Array.from({length:201},(_,i)=>({...start.tools[0],name:'t'+i}))},{...start,machine:{rigidity:'none'}}].map(v=>[v]),lib.library);
  const cases=[];
  for(const tool of start.tools)for(const material of lib.MATERIALS)for(const rigidity of Object.keys(lib.RIGIDITY))for(const cut of Object.keys(lib.CUTS))
    cases.push([tool,material.id,{...start.machine,rigidity},{cut,depth:pick([.2,1,3,6])}]);
  for(let i=0;i<600;i++)cases.push([{name:'g',shape:pick(Object.keys(lib.SHAPES)),diameter:places(.05+random()*40,3),flutes:whole(1,8),angle:whole(10,170)},pick(lib.MATERIALS).id,
    {rigidity:pick(Object.keys(lib.RIGIDITY)),minRpm:whole(100,12000),maxRpm:whole(12000,60000),maxFeed:whole(10,9000)},{cut:pick(Object.keys(lib.CUTS)),depth:places(random()*20)}]);
  cases.push([start.tools[0],'granite',{},{}],[start.tools[0],'mdf',{},{cut:'plunge'}]);
  // The text is the panel's, cut out of the module.
  const source=read('tool-library.js'),line=source.split('\n').find(l=>l.includes(".textContent=`${r.rpm.toLocaleString"));
  const text=new Function('r','return '+line.trim().replace(/^\$\('toolLibraryResult'\)\.textContent=/,''));
  same('tool-library.recommend',cases,(...a)=>{const result=lib.recommend(...a);return {result,fields:lib.fields(result),text:text(result)};});
});
test('cycle time, and the estimate',{skip},()=>{
  const {timing,calibrated}=require(path.join(web,'cycle-time.js')),{estimate}=require(path.join(web,'business.js'));
  const setup={rapid:[1200,600,100],start:[0,0,0]},cases=[];
  const good=['G21','G90','G17','M3 S1000','G0 X60 Y60 Z5','G1 X63 Y64 F100','','  G1   Z0 ','G4 P2000','G1 X-1.5 Y.5 Z-2. F20.5 S3','M5','M30'];
  for(const p of ['grbl','marlin','mach3','uccnc','linuxcnc'])for(const d of ['','seconds','milliseconds'])cases.push([good,setup,p,d]);
  for(const bad of ['G20','G91','G1 A360 F20','G1 X1 X2 F10','G1 X F10','G1 X1.2.3 F10','G1 X1e3 F10','G4','G4 P-1','G1 X--1','G2 X1'])cases.push([['G21','G90',bad],setup,'grbl','']);
  cases.push([['G1 X10 F20'],setup,'grbl',''],[['G21','G90','G1 X10'],setup,'grbl',''],[good,{...setup,rapid:[0,1,1]},'grbl',''],[good,{...setup,start:[0,0,10001]},'grbl',''],[good,{...setup,rapid:[1,1]},'grbl','']);
  same('cycle-time.timing',cases,timing);
  same('cycle-time.calibrated',[[{cut:1,travel:1,dwell:.5},3],[{cut:1,travel:1,dwell:.5},.5],[{cut:0,travel:0,dwell:0},1],[{cut:1,travel:1,dwell:.5},null]],(r,a)=>calibrated(r,a??NaN));
  const base={quantity:2,material:10,waste:10,minutes:30,timeFactor:1,extraMinutes:0,machineRate:60,setupMinutes:30,finishMinutes:15,laborRate:40,tooling:2,other:4,margin:20,tax:10};
  const costs=[base,{...base,quantity:1.5},{...base,margin:96},{...base,tax:-1},{...base,timeFactor:0},{...base,material:1e9,quantity:1e5,margin:95},{}];
  for(let i=0;i<800;i++)costs.push({quantity:whole(1,60),material:places(random()*90),waste:whole(0,40),minutes:places(random()*200,3),timeFactor:places(1+random()*2),extraMinutes:whole(0,9),machineRate:places(random()*80),
    setupMinutes:whole(0,50),finishMinutes:places(random()*20),laborRate:places(random()*90),tooling:places(random()*5),other:places(random()*30),margin:whole(0,95),tax:pick([0,10,12.5,20])});
  same('business.estimate',costs.map(v=>[v]),estimate);
});
test('tab stations',{skip},()=>{
  const {stations,projectStation,atStation}=require(path.join(web,'tab-placement.js')),shapes=[];
  for(let i=0;i<60;i++){const n=whole(3,30),p=Array.from({length:n},(_,k)=>[places(50+(10+random()*30)*Math.cos(k*2*Math.PI/n),3),places(50+(10+random()*30)*Math.sin(k*2*Math.PI/n),3)]);if(i%5===0)p.splice(1,0,p[0].slice());shapes.push([...p,p[0].slice()]);}
  same('tab-placement.stations',[...shapes,[[0,0],[1,1],[0,0]],[[0,0],[1,0],[1,1],[0,1]],[[1,1],[1,1],[1,1],[1,1]]].map(p=>[p]),stations,0);
  same('tab-placement.projectStation',shapes.flatMap(p=>Array.from({length:8},()=>[p,random()*100,random()*100])),(p,x,y)=>projectStation(stations(p),x,y));
  same('tab-placement.atStation',shapes.flatMap(p=>[0,.25,random(),.99999,1].map(f=>[p,f])),(p,f)=>atStation(stations(p),f));
});
test('the planned laser order, ties and refusals included',{skip},()=>{
  const {plan}=require(path.join(web,'laser-order.js')),cases=[];
  const base={mode:'laser',operation:'line',protocol:'grbl',width:200,height:150,feed:400,power:800,passes:1};
  const box=(x,y,w,h)=>{const p=[[x,y],[x+w,y],[x+w,y+h],[x,y+h]],k=whole(0,3),r=[...p.slice(k),...p.slice(0,k)];if(random()<.4)r.reverse();return [...r,r[0].slice()];};
  for(let i=0;i<500;i++){
    const operations=[],layers=[];
    for(let k=whole(1,7);k--;){
      const paths=Array.from({length:whole(1,i%50?6:70)},()=>{const x=whole(0,20)*5,y=whole(0,12)*5;return random()<.75?box(x,y,whole(1,12)*5,whole(1,8)*5):[[x,y],[whole(0,20)*5,whole(0,12)*5+(random()<.1?.1:0)]];});
      operations.push({...base,...pick([{},{},{},{},{power:300},{passes:2},{lead_in:1},{operation:'fill'},{laser_pattern:'perforate'},{tabs:null},{tabs:{count:1}},{passes:null},{operation:''},{path_powers:[]},{mode:'router'}]),paths:clone(paths)});
      layers.push(pick(['a','a','a','b']));
    }
    cases.push([{...base,mode:i%60===7?'router':'laser',paths:operations.flatMap(o=>o.paths),operations},i%60===9?[]:layers,{nearest:random()<.7,inside:random()<.7,dedupe:random()<.5}]);
  }
  const ring=(n,r)=>{const p=Array.from({length:n},(_,k)=>[places(90+r*Math.cos(k*2*Math.PI/n),3),places(70+r*Math.sin(k*2*Math.PI/n),3)]);return [...p,p[0].slice()];};
  const one=paths=>[{...base,paths,operations:[{...base,paths}]},['a'],{nearest:true,inside:true,dedupe:true}];
  cases.push(one(Array.from({length:201},(_,i)=>[[i/2,2],[i/2+1,2]])),one([ring(800,60),ring(800,40)]),one([ring(8000,60),ring(7100,40)]),one([[[0,0],[1,1]],[[0,0]]]),[{mode:'laser',operations:[],paths:[]},[],{}]);
  same('laser-order.plan',cases,plan);
});
test('the materials catalogue is the web editor’s, and the notebook takes the same samples',{skip},()=>{
  const data=require(path.join(web,'materials-data.js'));
  same('materials-data.all',[[]],()=>data,0);
  const status=[];
  for(const m of data.materials)for(const t of data.tools)for(const o of t.operations)status.push([m.id,t.id,o.id]);
  same('materials-guide.assessment',status,(m,t,o)=>{const entry=data.materials.find(x=>x.id===m).tools[t],detail=entry.operations[o];return {status:detail?.status??entry.status,advice:detail?.advice||entry.summary};});
  const box={KerfMaterialsData:data,window:{},location:{protocol:'file:'},indexedDB:null,console};
  const validate=vm.runInNewContext(read('materials-notebook.js').replace('window.KerfMaterialsNotebook = {show};','window.validate=validate;')+';window.validate',box);
  const row={id:'ab-12',date:'2026-12-23T04:05:06.789Z',material:'pvc-vinyl',tool:'knife',operation:'kiss',stock:'A',thickness:.15,settings:'',result:'pass',notes:'Fine'};
  const wrong=[{},{id:''},{id:'a b'},{id:'x'.repeat(65)},{date:'yesterday'},{date:'2026-13-01'},{date:'2026-12-23'},{material:'cheese'},{tool:'saw'},{operation:'peck'},{stock:'s'.repeat(101)},{thickness:0},{thickness:-1},{thickness:null},{thickness:'1'},
    {result:'fine'},{notes:'  '},{notes:'n'.repeat(1001)},{settings:null},{extra:1}].map(change=>[{...row,...change}]);
  same('materials-notebook.validate',[...wrong,[null],[{...row,thickness:undefined}]],validate);
});

// ---- the web editor's own scripts, over stand-ins ----
class Element{
  constructor(page,tag,attributes={}){this.page=page;this.localName=tag;this.attributes=attributes;this.children=[];this.style={};this.dataset={};this.listeners={};this.hidden='hidden' in attributes;this.disabled='disabled' in attributes;
    this.value=attributes.value??'';this.type=attributes.type??'';this.checked='checked' in attributes;this.textContent='';this.firstChild={textContent:''};this.isConnected=true;this.classList={add(){},remove(){}};}
  get valueAsNumber(){return this.value===''?NaN:Number(this.value);}
  set innerHTML(html){this.page.parse(html);}
  append(...n){this.children.push(...n);if(this.localName==='select'&&this.value==='')this.value=n[0]?.value??'';} prepend(...n){this.children.unshift(...n);} before(){} after(){} replaceChildren(...n){this.children=n;} setAttribute(k,v){this.attributes[k]=v;} getAttribute(k){return this.attributes[k];} removeAttribute(){}
  addEventListener(type,run){(this.listeners[type]??=[]).push(run);} dispatchEvent(event){this['on'+event.type]?.(event);for(const run of this.listeners[event.type]??[])run(event);}
  querySelector(){return new Element(this.page,'x');} querySelectorAll(){return [];} getScreenCTM(){return null;} getContext(){return new Proxy({},{get:()=>()=>{},set:()=>true});} closest(){return this;} click(){this.onclick?.();} showModal(){} close(){} focus(){}
}
class Page{
  constructor(){
    this.byId=new Map();this.parse(read('index.html'));
    const $=id=>this.byId.get(id)??(this.byId.set(id,new Element(this,'x')),this.byId.get(id)),listeners={};
    this.$=$;
    this.context=vm.createContext({console,structuredClone,crypto,URL,setTimeout(){},clearTimeout(){},requestAnimationFrame(){},cancelAnimationFrame(){},localStorage:{getItem:()=>null,setItem(){}},
      location:{protocol:'file:',href:'file:///index.html'},Event:class{constructor(type){this.type=type;}},Option:function(label,value){return {label,value};},confirm:()=>true,prompt:()=>null,fetch:async()=>{throw Error('no server');},
      addEventListener(type,run){(listeners[type]??=[]).push(run);},dispatchEvent(event){for(const run of listeners[event.type]??[])run(event);},
      ResizeObserver:class{observe(){}},document:{getElementById:$,createElement:tag=>new Element(this,tag),createElementNS:(_,tag)=>new Element(this,tag),createTextNode:text=>text,querySelector:()=>new Element(this,'x'),querySelectorAll:()=>[],body:new Element(this,'body')}});
    this.get('globalThis.window=globalThis');
    for(const name of ['protocols.js','router-entry.js','drill-cam.js','offline-cam.js','machine-status.js','app.js','advanced-editor.js','layers.js','pen.js','tool-changes.js','tool-library.js','holding-tabs.js','design-layers.js',
      'laser-order.js','drill-editor.js','tab-placement.js'])vm.runInContext(read(name),this.context,{filename:name});
  }
  // The elements with a name, with their first values; a label's words are its first child's.
  parse(html){
    let select=null,label=null;
    for(const [,close,tag,rest,words] of html.matchAll(/<(\/?)([a-z0-9]+)((?:\s+[a-zA-Z-]+(?:="[^"]*")?)*)\s*\/?>([^<]*)/g)){
      if(close){if(tag==='select')select=null;continue;}
      const attributes=Object.fromEntries([...rest.matchAll(/([a-zA-Z-]+)(?:="([^"]*)")?/g)].map(([,k,v])=>[k,v??'']));
      if(tag==='option'&&select){if(!select.filled||'selected' in attributes)select.value=attributes.value??words;select.filled=true;continue;}
      const element=new Element(this,tag,attributes);element.firstChild={textContent:words};element.textContent=words;
      if(tag==='select')select=element;
      if(attributes.id)this.byId.set(attributes.id,element);
    }
  }
  get(code){return vm.runInContext(code,this.context);}
  json(code){return JSON.parse(this.get(`JSON.stringify(${code})??'null'`));}
  open(project,selected=0){
    this.context.projectExtras=clone(project.extras??{});
    for(const [k,v] of Object.entries(project.settings))if(this.byId.has(k))this.$(k).value=String(v);
    this.context.__objects=clone(project.objects);this.get(`objects=__objects;selected=${selected};modeUI();invalidate();`);
    this.context.dispatchEvent({type:'cnc-project-loaded'});
    return this;
  }
  async press(id){this.$('message').className='';await this.$(id).onclick();if(this.$('message').className==='error')throw Error(this.$('message').textContent);}
  set(values){for(const [k,v] of Object.entries(values))this.$(k).value=String(v);}
}
let page,first;
async function editor(){
  if(!page){page=new Page();await page.get('studioReady');first=page.json('editorSettings()');}
  return page;
}

const closed=points=>[...points,points[0].slice()];
const box=(x,y,w,h)=>closed([[x,y],[x+w,y],[x+w,y+h],[x,y+h]]);
const round=(x,y,r,n=48)=>closed(Array.from({length:n},(_,i)=>[places(x+r*Math.cos(i*2*Math.PI/n),4),places(y+r*Math.sin(i*2*Math.PI/n),4)]));
function settings(){
  const mode=pick(['router','router','router','laser','laser','knife','pen']);
  return {...first,mode,protocol:pick(mode==='laser'?['grbl','xpro-v5','fluidnc','grblhal']:['grbl','marlin','linuxcnc','mach3','uccnc','mach4','grblhal']),dwell_units:pick(['seconds','milliseconds','seconds','']),width:300,height:200,
    operation:mode==='router'?pick(['line','outside','inside','pocket','pocket','vcarve']):mode==='laser'?pick(['line','line','inside','outside','fill']):mode==='pen'?pick(['line','fill']):'line',
    tool_diameter:pick([2,3.175,4]),stepover:pick([.8,1]),kerf:pick([0,.1,.2]),interval:pick([.5,1]),hatch_angle:pick([0,30,45]),crosshatch:pick([0,1]),feed:whole(200,3000),power:whole(100,1000),depth:pick([1,2,3.5]),step:pick([.5,1,2]),
    safe:pick([3,5]),plunge:whole(60,400),passes:pick([1,1,1,2]),stock_thickness:pick([4,10]),...(mode==='router'&&random()<.5?{router_entry:pick(['ramp','helix']),entry_angle:pick([3,8]),entry_radius:pick([.8,1])}:{}),
    ...(mode==='laser'&&random()<.4?{laser_pattern:pick(['perforate','bridges']),laser_dash:pick([2,5]),laser_gap:pick([.5,1]),laser_bridge_count:whole(2,6)}:{}),
    ...(mode==='laser'&&random()<.35?{lead_shape:pick(['straight','arc-left','arc-right']),lead_in:pick([0,2]),lead_out:pick([0,1.5]),ramp_in:pick([0,3]),ramp_out:pick([0,2]),start_power:pick([100,40]),end_power:pick([100,30])}:{}),
    ...(mode==='pen'?{pen_lift:pick(['z','servo']),pen_nib:pick([0,1.2]),pen_nib_angle:pick([0,45]),pen_up_power:pick([0,200]),pen_dwell:pick([.2,.35])}:{})};
}
function project(){
  const s=settings(),objects=[],tool=random()<.3,rows=random()<.5?undefined:[{id:'default',name:'Default',color:'#176a9a',visible:true,output:true,settings:{}},{id:'cut',name:'Cut',color:'#aa0000',visible:random()<.8,output:random()<.85,settings:pick([{},{feed:777},{power:321,passes:1}])}];
  if(rows&&random()<.5)rows.reverse();
  if(random()<.9&&(s.router_entry==='helix'&&s.operation!=='pocket'||s.operation==='vcarve'))s.router_entry=s.operation==='vcarve'?'plunge':'ramp';
  for(let i=whole(1,4);i--;){
    const x=whole(4,22)*10,y=whole(3,13)*10,size=whole(3,5)*8,paths=[pick([box(x,y,size,size*.75),round(x+size/2,y+size/2,size/2)])];
    if(random()<.35)paths.push(round(x+size/2,y+size*.4,size/5,24));
    const own=random();
    objects.push({name:'o'+i,paths,...(rows&&random()<.5?{designLayerId:'cut'}:{}),...(random()<.1?{output:false}:{}),...(tool||own<.3?{operationSettings:{feed:whole(100,900),depth:pick([.5,1]),...(tool?{tool_id:3,tool_name:'T',tool_shape:'flat'}:{})}}:{}),
      ...(s.mode==='laser'&&s.operation==='line'&&own>.9?{powers:paths.map(p=>p.map(()=>places(random())))}:{}),...(s.mode==='router'&&s.operation==='line'&&own>.9?{depths:paths.map(p=>p.map(()=>-places(random()*2)))}:{})});
  }
  return {format:'pi-cnc-studio/1',settings:s,objects,extras:{...(rows?{designLayers:rows}:{}),...(s.mode==='laser'&&random()<.7?{laserOrder:{enabled:true,nearest:random()<.8,inside:random()<.8,dedupe:random()<.5}}:{})}};
}
function programs(requests){
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),'kk-machining-')),file=path.join(folder,'jobs.jsonl');
  try{
    fs.writeFileSync(file,requests.map(project=>JSON.stringify({project})).join('\n')+'\n');
    const run=spawnSync(cam,['batch','--own',file],{encoding:'utf8',maxBuffer:1<<30});
    assert.equal(run.status,0,run.stderr);
    return run.stdout.trim().split('\n').map(line=>JSON.parse(line));
  }finally{fs.rmSync(folder,{recursive:true});}
}
// The same request, and the same G-code or the same refusal from the core for both.
function machined(projects,wanted){
  const answers=ask(projects.map(p=>['machining.request',[p]])),got=answers.map((a,i)=>{assert.ok(a.value,`${i}: ${a.error}`);return a.value.request;});
  got.forEach((g,i)=>near(g,wanted[i].request,1e-12,'request '+i));
  answers.forEach((a,i)=>assert.equal(a.value.order,wanted[i].order.replace('→','to').trim(),'order '+i));
  const ours=programs(got),theirs=programs(wanted.map(w=>w.request));
  let made=0;
  ours.forEach((job,i)=>{assert.deepEqual(job,theirs[i],'program '+i);made+=job.ok?.lines?.length>0?1:0;});
  return made;
}
const wants=p=>({request:p.json('project()'),order:p.$('laser-order-report').textContent});

test('the CAM fields, and what the panel shows of them',{skip},async()=>{
  const p=await editor();
  same('machining.fields',[[]],()=>p.json('fields'));
  const answers=[],states=[];
  for(const mode of ['router','laser','knife','pen'])for(const operation of ['line','outside','inside','pocket','fill','vcarve','drill'])for(const router_entry of ['plunge','ramp','helix'])for(const laser_pattern of ['continuous','perforate','bridges'])for(const pen_lift of ['z','servo'])
    states.push({...first,mode,operation,router_entry,laser_pattern,pen_lift});
  for(const [i,a] of ask(states.map(s=>['machining.panel',[s]])).entries()){
    const s=states[i],shown=new Set(a.value.fields);p.open({settings:s,objects:[]},-1);
    const label=id=>p.$(id).firstChild.textContent,hidden=id=>p.$(id).hidden;
    assert.equal(a.value.power,label('powerLabel'));assert.equal(a.value.depth,label('depthLabel'));assert.equal(a.value.safe,label('safeLabel'));
    if(s.operation!=='vcarve'||s.mode!=='router')assert.equal(a.value.mode,p.$('modeHint').textContent);
    assert.equal(a.value.entry,hidden('entryHint')?'':p.$('entryHint').textContent);assert.equal(a.value.pattern,hidden('laserPatternHint')?'':p.$('laserPatternHint').textContent);
    // What the web editor hides is not shown; what it shows and is not here belongs to another operation.
    const groups={routerSettings:['depth','safe','plunge'],laserSettings:['laser_pattern','lead_shape','lead_in','start_power'],penSettings:['pen_lift','pen_nib','pen_tip'],routerEntryPanel:['router_entry']};
    for(const [group,names] of Object.entries(groups))for(const name of names)assert.equal(shown.has(name),!hidden(group),`${name} for ${s.mode} ${s.pen_lift}`);
    for(const [id,name,group] of [['laserDashLabel','laser_dash','laserSettings'],['laserGapLabel','laser_gap','laserSettings'],['laserBridgeLabel','laser_bridge_count','laserSettings'],['entryAngleLabel','entry_angle','routerEntryPanel'],['entryRadiusLabel','entry_radius','routerEntryPanel'],['penDwellLabel','pen_dwell','penSettings'],['penUpLabel','pen_up_power','penSettings']])
      assert.equal(shown.has(name),!hidden(id)&&!hidden(group),`${name} for ${s.mode}`);
  }
});
test('the materials guide opens for the work in hand',{skip},()=>{
  const source=read('tool-tabs.js'),start=source.indexOf('  function updateLink() {'),body=source.slice(start,source.indexOf("  for (const event of ['focus'"));
  const cases=[];
  for(const mode of ['router','laser','knife','pen'])for(const operation of ['line','outside','inside','pocket','fill','vcarve','drill'])for(const drill_peck of [0,1])for(const shape of ['flat','ball','v','drill'])cases.push([{mode,operation,drill_peck},shape]);
  same('machining.guide',cases,(s,shape)=>{
    const values={mode:s.mode,operation:s.operation,manualToolShape:shape,drill_peck:s.drill_peck},link={};
    new Function('document','link','context','location','URL',body+'updateLink();')({getElementById:id=>({value:String(values[id])})},link,'cam',{href:'http://a/index.html'},URL);
    const q=new URL(link.href).searchParams;return {tool:q.get('tool'),operation:q.get('operation')??''};
  });
});
test('the same G-code as the web editor for generated projects',{skip:skip||(cam?false:'kerfkite-cam is not built')},async()=>{
  const p=await editor(),projects=Array.from({length:240},project),made=machined(projects,projects.map(each=>wants(p.open(each))));
  assert.ok(made>140,`${made} of ${projects.length} projects made a program`);
});
test('the same project and G-code after the panels’ own steps',{skip:skip||(cam?false:'kerfkite-cam is not built')},async()=>{
  const p=await editor(),projects=[],wanted=[];let refusals=0,done={};
  for(let i=0;i<260;i++){
    let given=project();
    const at=whole(0,given.objects.length-1),step=pick(['assign','clear','tabs','tabs','tabs','no-tabs','tool','tool','drill','pen','preset']);
    if(step==='drill'||step==='tabs')Object.assign(given.settings,{mode:random()<.93?'router':'laser',operation:step==='tabs'?pick(['line','outside','inside','pocket']):given.settings.operation,...(step==='tabs'?{depth:given.settings.stock_thickness,step:2,router_entry:pick(['plunge','ramp'])}:{})});
    if((step==='no-tabs'||step==='clear')&&random()<.7)(given.objects[at].operationSettings??={}).tabs=pick([{width:4,height:1,count:3},null,false]);
    p.open(given,at);
    let button,values={},preset;
    if(step==='assign')button='assignOperation';
    if(step==='clear')button='clearOperation';
    if(step==='no-tabs')button='removeHoldingTabs';
    if(step==='pen')button='penDefaults';
    if(step==='tabs'){
      const thickness=random()<.9?given.settings.stock_thickness:pick([0,60,12]);
      values={thickness,width:pick([3,5,5,0,101]),height:pick([1,1.5,2,0,30]),placement:pick(['count','positions']),count:pick([1,2,4,4,0,2.5,101]),positions:pick(['12.5, 37.5,62.5','0,50','5','','12,,4','100','-1','x','1e1, .5'])};
      if(random()<.6)Object.assign(values,{width:4,height:1,count:3,positions:'10, 60'});
      p.set({tabStockThickness:values.thickness,tabWidth:values.width,tabHeight:values.height,tabPlacement:values.placement,tabCount:values.count,tabPositions:values.positions});button='assignHoldingTabs';
    }
    if(step==='tool'){values={number:pick([1,7,999,0,1000,2.5]),name:pick(['Tool 1',' Finishing ','','n'.repeat(81)]),shape:pick(['flat','ball','v','drill'])};if(random()<.6)Object.assign(values,{number:3,name:'Cutter'});p.set({manualToolNumber:values.number,manualToolName:values.name,manualToolShape:values.shape});button='assignManualTool';}
    if(step==='drill'){values={x:pick([20,30.5,0]),y:20,columns:pick([1,3,4,31,1.5]),rows:pick([1,2,0]),dx:pick([10,12.5,1]),dy:10};if(random()<.6)Object.assign(values,{x:25,columns:3,rows:2,dx:11});p.set({drillX:values.x,drillY:values.y,drillCols:values.columns,drillRows:values.rows,drillDX:values.dx,drillDY:values.dy});button='addDrillHoles';}
    let refused=null;
    try{
      if(step==='preset'){
        preset={...settings()};for(const k of Object.keys(preset))if(random()<.2)delete preset[k];values=preset;
        p.context.__preset=Object.fromEntries(Object.entries(preset).map(([k,v])=>[k,String(v)]));p.get("presets={saved:__preset}");p.$('materialPreset').value='saved';p.$('materialPreset').onchange();
      }else await p.press(button);
    }catch(e){refused=e.message;}
    const [answer]=ask([['machining.step',[given,at,step,values]]]);
    if(refused!==null){refusals++;assert.ok(answer.error,`${i} ${step}: the web editor refuses (${refused})`);assert.equal(answer.error,refused.replace('–',' to ').replace('–',' to '),`${i} ${step}`);continue;}
    assert.ok(answer.value,`${i} ${step}: ${answer.error}`);
    const state=p.json("({settings:editorSettings(),objects})");
    // layers.js reads this choice as a number and leaves an object of a pen job with none; the desktop editor keeps it.
    for(const [k,o] of state.objects.entries())if(o.operationSettings&&'pen_lift' in o.operationSettings&&o.operationSettings.pen_lift===null)o.operationSettings.pen_lift=answer.value.objects[k].operationSettings.pen_lift;
    near(answer.value.objects,state.objects,1e-12,`${i} ${step} objects`);
    for(const [k,v] of Object.entries(state.settings))near(answer.value.settings[k],v,1e-12,`${i} ${step} ${k}`);
    done[step]=(done[step]??0)+1;
    p.open({...answer.value,settings:state.settings},at);projects.push(answer.value);wanted.push(wants(p));
  }
  assert.ok(refusals>20&&['assign','clear','tabs','no-tabs','tool','drill','pen','preset'].every(k=>done[k]>5),JSON.stringify({refusals,...done}));
  const made=machined(projects,wanted);
  assert.ok(made>projects.length/2,`${made} of ${projects.length} projects made a program`);
});
