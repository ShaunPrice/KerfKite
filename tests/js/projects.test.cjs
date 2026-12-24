const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const vm=require('node:vm');
const {File}=require('node:buffer');
function harness(){
 const elements=new Map(), records=new Map(), events=[], listeners=new Map(), gate={paused:false,pending:[]};
 const element=()=>({value:'',childNodes:[],append(...v){this.childNodes.push(...v);},replaceChildren(...v){this.childNodes=v;},prepend(){},setAttribute(){}});
 const $=id=>{if(!elements.has(id))elements.set(id,element());return elements.get(id);};
 $('projectName').value='Untitled project';
 const summaries=new Map();
 const database={close(){},transaction(){
   const tx={};
   tx.objectStore=name=>{
     const store=name==='summaries'?summaries:records;
     return {
       get(k){const req={result:structuredClone(store.get(k))};queueMicrotask(()=>req.onsuccess?.());return req;},
       index(field){return {getAll(value){return {result:structuredClone([...store.values()].filter(row=>row[field]===value))};}};},
       put(r){store.set(r.key,structuredClone(r));return {result:r.key};},
       delete(k){store.delete(k);return {};}
     };
   };
   tx.abort=()=>{};
   setImmediate(()=>{const complete=()=>tx.oncomplete?.();if(gate.paused)gate.pending.push(complete);else complete();});
   return tx;
 }};
 const context={$,console,File,TextEncoder,crypto:require('node:crypto').webcrypto,Option:function(text,value){return {text,value};},CustomEvent:function(type,o){return {type,detail:o.detail};},document:{createElement:element,querySelector:element,addEventListener:(type,run)=>listeners.set('document '+type,run)},setTimeout:()=>1,clearTimeout(){},indexedDB:{open(){const req={result:database};setImmediate(()=>req.onsuccess());return req;}},objects:[{name:'Shape',paths:[[[0,0],[10,0],[10,10],[0,0]]]}],selected:0,project:()=>({mode:'router',depth:1}),emptiedSettings:()=>({}),invalidate(){},draw(){},message(){},download(...args){context.downloaded=args;},artifact:kind=>({name:kind,content:'old'}),task:fn=>fn,confirm:()=>true,studioReady:Promise.resolve({web_mode:true,username:'alice'}),addEventListener:(name,fn)=>listeners.set(name,fn),dispatchEvent:e=>events.push(e),loadFile:async function(file){const d=JSON.parse(await file.text());if(d.invalid)throw Error('Invalid project geometry');context.objects=d.objects;}};
 context.window=context;vm.createContext(context);vm.runInContext(fs.readFileSync('studio/static/projects.js','utf8'),context);return {context,records,events,$,listeners,gate};
}
const settle=async()=>{for(let i=0;i<50;i++)await new Promise(setImmediate);};  // turns of the loop, not time: a loaded machine takes longer
test('portable saves preserve named metadata and extras; failed loads do not replace extras',async()=>{
 const {context:c,$,events}=harness();await settle();$('projectName').value='Test gear';c.projectExtras={business:{price:12},rotary:{diameter:30}};
 const d=JSON.parse(c.artifact('project').content);assert.equal(d.metadata.name,'Test gear');assert.equal(d.extras.business.price,12);assert.equal(d.objects.length,1);
 await assert.rejects(c.loadFile(new File([JSON.stringify({...d,invalid:true,extras:{}})],'bad.json'),'project'),/Invalid project geometry/);assert.equal(c.projectExtras.business.price,12);
 await c.loadFile(new File([JSON.stringify({...d,metadata:{name:'Opened',customer:'A'},extras:{business:{price:15}}})],'good.json'),'project');assert.equal(c.projectMetadata.name,'Opened');assert.equal(c.projectMetadata.customer,'A');assert.equal(c.projectExtras.business.price,15);assert.equal(events.at(-1).type,'cnc-project-loaded');
});
test('IndexedDB saves are account scoped and revisions are bounded; duplicate creates a new record',async()=>{
 const {context:c,records,$}=harness();await settle();$('projectName').value='Part';await c.CNCProjects.save();
 for(let i=0;i<8;i++){c.objects[0].name='Revision '+i;await c.CNCProjects.save();}
 let rows=[...records.values()];assert.equal(rows.length,1);assert.equal(rows[0].namespace,'account:alice');assert.equal(rows[0].revisions.length,5);assert.equal(rows[0].document.objects[0].name,'Revision 7');
 await c.CNCProjects.save(true);rows=[...records.values()];assert.equal(rows.length,2);assert.equal(c.projectMetadata.name,'Part copy');
});
test('a project saved again as it was keeps its earlier saves',async()=>{
 const {context:c,records}=harness();await settle();
 for(const name of ['First','Second']){c.objects[0].name=name;await c.CNCProjects.save();}
 for(let i=0;i<8;i++)await c.CNCProjects.save();
 let [row]=records.values();assert.deepEqual(row.revisions.map(r=>r.document.objects[0].name),['First']);
 c.objects[0].name='Third';await c.CNCProjects.save();[row]=records.values();assert.deepEqual(row.revisions.map(r=>r.document.objects[0].name),['Second','First']);
});
test('Ctrl+S takes what was typed into the field that has the keyboard',async()=>{
 const {context:c,records,listeners}=harness();await settle();
 const calls=[];c.document.activeElement={blur(){calls.push('blur');c.objects[0].name='Typed';c.invalidate();},focus(){calls.push('focus');}};
 listeners.get('document keydown')({ctrlKey:true,key:'s',preventDefault(){}});await settle();
 assert.deepEqual(calls,['blur','focus']);assert.equal([...records.values()][0].document.objects[0].name,'Typed');
});
test('declining replacement preserves unsaved design and imports still enforce size limit',async()=>{
 const {context:c,$}=harness();await settle();$('projectName').value='Unsaved';c.confirm=()=>false;
 await c.loadFile(new File([JSON.stringify({format:'pi-cnc-studio/1',objects:[],settings:{}})],'empty.json'),'project');assert.equal(c.objects.length,1);
 await assert.rejects(c.loadFile(new File(['x'.repeat(4000001)],'large.json'),'project'),/4 MB/);
});

test('edits during an awaited save remain dirty and are not claimed by the stored snapshot',async()=>{
 const {context:c,records,$,listeners,gate}=harness();await settle();$('projectName').value='Saved title';
 gate.paused=true;const pending=c.CNCProjects.save();await settle();assert.equal(gate.pending.length,1);
 c.objects[0].name='Edited during save';$('projectName').value='New unsaved title';c.invalidate();
 gate.paused=false;gate.pending.splice(0).forEach(complete=>complete());await pending;
 const row=[...records.values()][0];assert.equal(row.document.objects[0].name,'Shape');assert.equal(row.document.metadata.name,'Saved title');
 assert.equal(c.objects[0].name,'Edited during save');assert.equal(c.projectMetadata.name,'New unsaved title');
 let prevented=false;listeners.get('beforeunload')({preventDefault(){prevented=true;}});assert.equal(prevented,true);
});

// The whole editor over a page of stand-ins (web-page.cjs), with its project library's scripts.
const {Page}=require('./web-page.cjs');
async function editor(){
 const page=new Page({files:['transfer.js','projects.js']});await page.settle();
 const outline=x=>[[x,x],[x+10,x],[x+10,x+10],[x,x]];
 return Object.assign(page,{
  file:(name,change={})=>({format:'pi-cnc-studio/1',settings:page.json('editorSettings()'),objects:[{name,paths:[outline(10)]}],metadata:{id:name,name},extras:{},...change}),
  async load(project){page.context.__file=new File([JSON.stringify(project)],'x.cncstudio.json');await page.get("loadFile(__file,'project')");},
  names:()=>page.json('objects.map(o=>o.name)'),
 });
}
test('undo never brings back the project that was open before',async()=>{
 const page=await editor();
 await page.load(page.file('First'));page.get("add('More',[[[1,1],[5,5]]])");
 await page.load(page.file('Second'));assert.deepEqual(page.names(),['Second']);
 page.$('undo').onclick();page.$('undo').onclick();
 assert.deepEqual(page.names(),['Second']);assert.equal(page.json('projectMetadata').id,'Second');  // Save would have put First in its place
 page.get("add('New here',[[[1,1],[5,5]]])");page.$('undo').onclick();assert.deepEqual(page.names(),['Second']);
 page.$('redo').onclick();assert.deepEqual(page.names(),['Second','New here']);
 page.get('CNCProjects.newProject()');page.$('undo').onclick();assert.deepEqual(page.names(),[]);
});
test('a setting a project does not name is the first value, not the last project\'s',async()=>{
 const page=await editor(),{ask,skip}=require('./desktop-functions.cjs'),first=page.json('editorSettings()'),defaults=page.json('fieldDefaults');
 assert.deepEqual(first,Object.fromEntries(Object.entries(defaults).map(([k,v])=>[k,typeof v==='number'?v:String(v)])));
 if(!skip){const [{value}]=ask([['document.save',[{format:'pi-cnc-studio/1',objects:[]}]]]);for(const [k,v] of Object.entries(defaults))assert.equal(value.settings[k],v,k);}  // the window's too
 page.set({kerf:.9,depth:18,tool_diameter:12,stock_thickness:19,passes:7,pen_lift:'servo',laser_dash:9});page.get('invalidate()');
 await page.load(page.file('Older',{settings:{mode:'router',width:300,height:200,feed:500,power:9000,depth:null}}));
 assert.deepEqual(page.json('editorSettings()'),{...first,width:300,height:200,feed:500,power:9000});
 page.set({depth:18});await page.load(page.file('Drawing only',{settings:undefined}));assert.deepEqual(page.names(),['Drawing only']);assert.deepEqual(page.json('editorSettings()'),first);
 for(const settings of ['x',[1]])await assert.rejects(page.load(page.file('Bad',{settings})),/Invalid project settings/);
 assert.deepEqual(page.names(),['Drawing only']);
});
test('a project with damaged layers is refused, and the open one stays whole',async()=>{
 const page=await editor();await page.load(page.file('Good'));
 for(const designLayers of [[{id:'x'}],[],'x',null,[{id:'cut',name:'Cut',color:'#112233',visible:true,output:true,settings:{}}]]){
  await assert.rejects(page.load(page.file('Damaged',{extras:{designLayers}})),/layers cannot be read/);
  assert.deepEqual(page.names(),['Good']);assert.equal(page.json('projectMetadata').name,'Good');assert.equal(page.json('machiningProject().operations.length'),1);
 }
});
test('a save that finishes late says nothing of the project opened since',async()=>{
 const {context:c,records,$,gate}=harness();await settle();$('projectName').value='First';
 gate.paused=true;const pending=c.CNCProjects.save(),again=c.CNCProjects.save();await settle();
 c.CNCProjects.newProject();
 gate.paused=false;gate.pending.splice(0).forEach(complete=>complete());await settle();await Promise.all([pending,again]);
 assert.equal(records.size,1);  // pressed twice, it is still one project
 assert.equal(c.projectMetadata.name,'Untitled project');assert.equal(c.projectMetadata.id,undefined);
 c.objects=[{name:'Another',paths:[]}];await c.CNCProjects.save();  // it took the first one's place
 assert.deepEqual([...records.values()].map(r=>[r.document.metadata.name,r.document.objects.map(o=>o.name)]),[['First',['Shape']],['Untitled project',['Another']]]);
});
test('a project that opens slowly does not replace the one opened after it, nor what was drawn meanwhile without asking',async()=>{
 const checks=[],page=new Page({files:['transfer.js','projects.js'],server:path=>path==='generate'?new Promise(done=>checks.push(done)):undefined});await page.settle();
 let say=false,asked=0;page.context.confirm=()=>{asked++;return say;};
 const names=()=>page.json('objects.map(o=>o.name)'),open=async name=>{page.context.__file=new File([JSON.stringify({format:'pi-cnc-studio/1',settings:{},objects:[{name,paths:[[[1,1],[5,1],[5,5],[1,1]]]}],metadata:{id:name,name}})],'x.json');
  const done=page.get("loadFile(__file,'project')");await page.settle();return done;};
 const [slow]=[open('Slow')];await page.settle();const quick=open('Quick');await page.settle();
 checks.pop()({});await quick;assert.deepEqual(names(),['Quick']);
 page.get("add('Drawn since',[[[1,1],[5,5]]])");checks.pop()({});await slow;
 assert.deepEqual(names(),['Quick','Drawn since']);assert.equal(page.json('projectMetadata').id,'Quick');
 say=true;const next=open('Next');await page.settle();asked=0;say=false;
 page.get("add('Drawn while it opened',[[[1,1],[5,5]]])");checks.pop()({});await next;
 assert.equal(asked,1);assert.deepEqual(names(),['Quick','Drawn since','Drawn while it opened']);
});
test('an emptied setting stays empty through undo and a saved project',async()=>{
 const page=await editor();page.set({drill_peck:''});page.get('invalidate()');
 page.get("add('One',[[[1,1],[5,5]]]);add('Two',[[[1,1],[5,5]]])");page.$('undo').onclick();
 assert.deepEqual(page.names(),['One']);assert.equal(page.$('drill_peck').value,'');  // 0 is one plunge to the full depth
 const saved=JSON.parse(page.json("artifact('project').content"));page.set({drill_peck:2});
 await page.load(saved);assert.equal(page.$('drill_peck').value,'');assert.throws(()=>page.get('machiningProject()'),/Enter a number for/);
});
