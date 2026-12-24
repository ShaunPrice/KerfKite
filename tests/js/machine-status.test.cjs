const test=require('node:test'),assert=require('node:assert/strict');
const {position,notice,allowed,withdrawn,zeroQuestion}=require('../../studio/static/machine-status.js');
const {Page}=require('./web-page.cjs');
const idle={connected:true,state:'Idle',active:false,error:null,recoverable:true,position_lost:false,protocol:'grbl'};

test('the position is shown in work coordinates when the controller has said enough',()=>{
  assert.equal(position({position:{x:15,y:0,z:-1.5,basis:'MPos'},work_position:{x:5,y:0,z:-1.5,basis:'WPos'}}),'Work  X 5.000  Y 0.000  Z -1.500');
  assert.equal(position({position:{x:1,y:2,z:3,basis:'MPos'},work_position:null}),'Machine  X 1.000  Y 2.000  Z 3.000');
  assert.equal(position({position:{x:1,y:2,z:3,a:90,basis:'WPos'}}),'Work  X 1.000  Y 2.000  Z 3.000  A 90.000');
  for(const none of [null,{},{position:null}])assert.equal(position(none),'Position unavailable');
});
test('a machine that starts locked can be homed or unlocked and nothing else',()=>{
  const status={...idle,state:'Alarm',position_lost:true};
  assert.match(notice(status).text,/locked.*Use Home/);assert.equal(notice(status).level,'warning');
  const can=allowed(status);
  assert.ok(can.home&&can.unlock&&can.reset);
  assert.ok(!can.jog&&!can.zero&&!can.run&&!can.hold&&!can.resume);
});
test('a stop names its reason and the way on',()=>{
  const status={...idle,state:'Fault',error:'ALARM:1 (a limit switch was hit; the position may be lost)'};
  assert.match(notice(status).text,/^ALARM:1 .*Check the machine, then use Home/);
  assert.ok(allowed(status).home&&allowed(status).unlock&&!allowed(status).jog&&!allowed(status).run&&!allowed(status).hold);
  const waiting={...status,recoverable:false};
  assert.match(notice(waiting).text,/Waiting for the controller/);
  assert.ok(!allowed(waiting).home&&!allowed(waiting).unlock&&allowed(waiting).reset);
  const own={...idle,state:'Stopped',error:'Stopped. Check the machine, then use Unlock or Home before going on.'};
  assert.equal(notice(own).text,own.error);
});
test('a job waits for a work zero, and jogging and zeroing do not',()=>{
  const status={...idle,position_lost:true};
  assert.match(notice(status).text,/Work zero is not set/);
  assert.ok(!allowed(status).run&&allowed(status).jog&&allowed(status).zero&&allowed(status).home);
  assert.match(notice(status).text,/Homing does instead/);
  assert.match(notice({...status,protocol:'marlin'}).text,/Marlin forgets it .* after homing\.$/);  // homing takes it away there
  assert.equal(notice({...status,active:true,state:'Run'}).text,'');
  assert.ok(allowed(idle).run&&!allowed(idle).hold);assert.equal(notice(idle).text,'');
});
test('a rotary axis whose zero has moved is set with the others, and named',()=>{
  assert.equal(zeroQuestion(idle),'Set work zero to where the tool is now, on X, Y and Z?');assert.equal(zeroQuestion({}),zeroQuestion({...idle,zero_axes:'XYZ'}));
  const lost={...idle,position_lost:true};
  assert.doesNotMatch(notice({...lost,zero_axes:'XYZ'}).text,/rotary/);
  assert.equal(zeroQuestion({...lost,zero_axes:'XYZA'}),'Set work zero to where the tool is now, on X, Y, Z and A? The rotary axis has to be at its start angle.');
  assert.match(notice({...lost,zero_axes:'XYZAB'}).text,/Turn the rotary axis to its start angle first: work zero is set on X, Y, Z, A and B together\.$/);
});
test('a running or held job',()=>{
  const run={...idle,state:'Run',active:true,recoverable:false},held={...run,state:'Hold'},door={...run,state:'Door open'};
  assert.ok(allowed(run).hold&&!allowed(run).resume&&!allowed(run).home&&!allowed(run).run);
  for(const state of ['Jog','Home'])assert.ok(allowed({...idle,state}).hold);  // moving without a job
  assert.ok(!allowed(held).hold&&allowed(held).resume);
  assert.ok(!allowed(door).resume&&!allowed(door).hold);assert.match(notice(door).text,/door is open/);
});
test('nothing is offered without a connection',()=>{
  for(const status of [null,{},{connected:false,state:'Disconnected'}])assert.ok(Object.values(allowed(status)).every(v=>!v));
});
test('a confirmation is not for a machine connected since, or without its work zero',()=>{
  // Disconnected and connected again, by another tab, between two looks at the status.
  assert.ok(withdrawn({...idle,connections:1},{...idle,connections:2})&&!withdrawn({...idle,connections:1},{...idle,connections:1}));
  assert.ok(withdrawn(idle,{connected:false})&&withdrawn(idle,{...idle,position_lost:true}));
  assert.ok(!withdrawn({},idle)&&!withdrawn(idle,idle)&&!withdrawn({...idle,position_lost:true},{...idle,position_lost:true})&&!withdrawn({},{connected:false}));
});
test('A controller that has not told its settings yet is offered only the stop',()=>{
  const status={connected:true,active:false,error:null,state:'Idle',ready:false,position_lost:false};
  assert.deepEqual(Object.entries(allowed(status)).filter(([,on])=>on).map(([name])=>name),['reset']);
  assert.match(notice(status).text,/^Reading the controller's settings/);
  const ready={...status,ready:true};
  assert.ok(allowed(ready).run&&allowed(ready).zero&&allowed(ready).jog&&allowed(ready).home);assert.equal(notice(ready).text,'');
});

// The page itself, with a stand-in for the workstation server that answers for one machine.
function connected(change={}){
  const machine={connected:true,simulated:true,protocol:'grbl',active:false,error:null,state:'Idle',position_lost:false,stops:0,work_position:{x:1,y:2,z:3},...change},sent=[];
  const page=new Page({server:(path,body)=>{
    if(['session','profiles','ports'].includes(path))return;
    if(path==='status')return page.status?page.status():machine;
    sent.push([path,body]);
    if(path==='generate')return {lines:['G21','M5'],segments:[[0,0,1,1,-1,null,-1]],cut_length:1,cut_minutes:1,warnings:[],mode:'router',bounds:[0,0,1,1]};
    return page.answer?.(path,body)??{};
  }});
  return Object.assign(page,{machine,sent,of:path=>sent.filter(([p])=>p===path).map(([,body])=>body)});
}
const button=(page,name)=>page.elements.find(e=>e.dataset.command===name||e.dataset.jog===name);
async function previewed(page){
  await page.settle();
  page.get("add('Square',[[[10,10],[20,10],[20,20],[10,10]]])");
  await page.press('preview');assert.equal(page.$('run').disabled,false);
}
test('a server that stops answering is not shown as an idle machine',async()=>{
  const page=connected(),ends=[];page.context.AbortSignal={timeout:ms=>{const end=new AbortController();ends.push([ms,end]);return end.signal;}};
  await previewed(page);
  assert.equal(page.$('position').textContent,'Work  X 1.000  Y 2.000  Z 3.000');assert.equal(button(page,'X,1').disabled,false);
  page.status=()=>new Promise(()=>{});  // the answer never comes
  await page.run(700);
  const [ms,end]=ends.at(-1);assert.equal(ms,4000);end.abort(Error('timeout'));await page.settle();
  assert.equal(page.$('state').textContent,'Server unavailable');assert.equal(page.$('position').textContent,'Position unavailable');
  for(const name of ['home','zero','unlock','resume','X,1','Z,-1'])assert.ok(button(page,name).disabled,name);
  assert.ok(page.$('run').disabled);
  for(const name of ['hold','reset'])assert.ok(!button(page,name).disabled,name);  // the machine may still be moving
  page.status=null;await page.run(700);
  assert.match(page.$('state').textContent,/Idle/);assert.equal(page.$('run').disabled,false);assert.equal(button(page,'home').disabled,false);
});
test('a job is submitted once for one tick, however often Run is pressed',async()=>{
  const page=connected();await previewed(page);
  await assert.rejects(page.press('run'),/Confirm machine setup first/);
  page.$('confirmed').checked=true;
  let answered;page.answer=path=>path==='run'?new Promise(done=>{answered=done;}):{};
  const first=page.$('run').onclick();
  await assert.rejects(page.press('run'),/already being submitted/);
  await page.settle();answered({lines:2});await first;
  assert.equal(page.of('run').length,1);assert.match(page.$('message').textContent,/Job submitted/);
  await assert.rejects(page.press('run'),/Confirm machine setup first/);  // a second job needs its own word
  // Nor does a refused job leave the tick behind.
  page.$('confirmed').checked=true;page.answer=()=>{throw Error('Controller must be idle');};
  await assert.rejects(page.press('run'),/Controller must be idle/);assert.equal(page.$('confirmed').checked,false);
});
test('the confirmations are not kept for a machine connected since, however quickly',async()=>{
  const page=connected();page.context.MutationObserver=class{observe(){}};page.load('rotary-editor.js');
  await previewed(page);
  // The status is asked for every 700 ms: a new connection within that time is never seen as a gap.
  for(const name of ['connect','disconnect']){
    page.$('confirmed').checked=page.$('rotaryConfirmed').checked=true;
    await page.press(name);assert.ok(!page.$('confirmed').checked&&!page.$('rotaryConfirmed').checked,name);
  }
  page.$('confirmed').checked=page.$('rotaryConfirmed').checked=true;
  page.machine.position_lost=true;await page.run(700);
  assert.ok(!page.$('confirmed').checked&&!page.$('rotaryConfirmed').checked);
});
test('a jog button never moves the other way',async()=>{
  const page=connected();await previewed(page);
  const press=async name=>{page.$('message').className='';await button(page,name).onclick();if(page.$('message').className)throw Error(page.$('message').textContent);};
  for(const typed of ['-5','','0']){page.$('jogDistance').value=typed;await assert.rejects(press('X,1'),/above 0 mm/);await assert.rejects(press('Z,-1'),/above 0 mm/);}
  assert.equal(page.of('command').length,0);
  page.$('jogDistance').value='5';await press('X,1');await press('Z,-1');
  assert.deepEqual(page.of('command'),[{action:'jog',axis:'X',distance:5,feed:300},{action:'jog',axis:'Z',distance:-5,feed:300}]);
});
test('a tile is not cut level while the probed surface is to be followed',async()=>{
  const page=connected();await previewed(page);
  page.load('tiling.js');
  page.answer=path=>{
    if(path==='tile')return {tile_width:300,tile_height:200,columns:1,rows:1,bounds:[0,0,1,1],tiles:[{column:0,row:0,origin:[0,0],cut_length:1,lines:['M5']}]};
    return {lines:1};
  };
  await page.press('tilePlan');
  const run=page.$('tileList').children[0].children.at(-1);assert.equal(run.textContent,'Run this tile');
  page.context.KerfKiteLeveling={runOptions:()=>({leveled:true})};
  page.$('confirmed').checked=true;await run.onclick();
  assert.equal(page.of('run')[0].leveled,true);assert.deepEqual(page.of('run')[0].tile,{width:300,height:200,column:0,row:0});  // which the server refuses
  assert.equal(page.$('confirmed').checked,false);
});

test('what was said of the plate and the probe is for this set-up: not after a job, for another machine or another probing',async()=>{
  const page=connected({settings:{100:'80'}});page.context.studioSession={};await previewed(page);
  for(const file of ['probe-leveling.js','tiling.js','setup-tools.js'])page.load(file);await page.settle();
  const said=['confirmed','setupProbeConfirmed','levelConfirmed'],say=()=>{for(const id of said)page.$(id).checked=true;},kept=()=>said.filter(id=>page.$(id).checked);
  say();await page.press('connect');assert.deepEqual(kept(),[]);
  say();page.machine.connected=false;await page.run(700);assert.deepEqual(kept(),[]);page.machine.connected=true;await page.run(700);
  say();await page.press('run');assert.deepEqual(kept(),[]);
  say();page.answer=path=>path==='arm'?{arm_id:'a'}:{};await page.press('armPhone');assert.deepEqual(kept(),[]);
  page.$('setupProbeConfirmed').checked=true;page.$('setupProbeAxes').value='xyz';page.$('setupProbeAxes').onchange();assert.deepEqual(kept(),[]);  // the cutter has to stand elsewhere
  // New steps per mm lose work zero. The tool that wrote them is the first to hear of it.
  say();page.answer=path=>{if(path==='setup/setting')page.machine.position_lost=true;return {};};
  page.set({setupCalAxis:'X',setupCalSteps:80,setupCalCommanded:100,setupCalMeasured:98});
  const written=page.$('setupCalWrite').onclick();await page.settle();await page.run(300);await written;
  assert.equal(page.of('setup/setting').length,1);await page.run(700);assert.deepEqual(kept(),[]);
});

// The phone monitor, over stand-ins. answer(path, token) gives the server's {status, body}, or throws.
function monitor(hash,answer,confirm=()=>true){
  const fs=require('node:fs'),vm=require('node:vm'),path=require('node:path'),read=name=>fs.readFileSync(path.join(__dirname,'../../studio/static',name),'utf8');
  const made=new Map(),listeners={},timers=[],store={},html=read('monitor.html'),location={hash,pathname:'/monitor.html',reload(){location.reloaded=true;}};
  const el=id=>{if(!made.has(id))made.set(id,{hidden:new RegExp(`id="${id}"[^>]*\\shidden`).test(html),textContent:'',dataset:{}});return made.get(id);};
  const buttons=['start','pause','resume','stop'].map(action=>Object.assign(el(action),{dataset:{action}}));
  const context=vm.createContext({URLSearchParams,AbortController,location,confirm,setTimeout(run,ms){timers.push({run,ms});},clearTimeout(){},history:{replaceState(){location.hash='';}},
    sessionStorage:{getItem:key=>store[key]??null,setItem(key,value){store[key]=value;},removeItem(key){delete store[key];}},addEventListener(type,run){(listeners[type]??=[]).push(run);},
    document:{getElementById:el,querySelectorAll:()=>buttons},fetch:async(to,{headers,body:sent})=>{const {status=200,body={}}=answer(to,headers.Authorization,sent&&JSON.parse(sent));return {ok:status===200,status,json:async()=>body};}});
  vm.runInContext(read('monitor.js'),context);
  const settle=async()=>{for(let i=0;i<20;i++)await new Promise(setImmediate);};
  return {el,location,settle,again:async()=>{timers.findLast(timer=>timer.ms===1000).run();await settle();},open:to=>{location.hash=to;for(const run of listeners.hashchange??[])run({});}};
}
test('the phone offers Stop although its first look at the machine fails',async()=>{
  let status={status:503};const page=monitor('#token=new',()=>status);await page.settle();
  assert.equal(page.el('controls').hidden,false);assert.equal(page.el('stop').disabled,false);assert.equal(page.el('start').disabled,true);
  // Not where nothing is paired, or the pairing is refused, or the server gives this phone no controls.
  for(const [hash,answer] of [['',{}],['#token=old',{status:401}],['#token=look',{body:{...idle,controls:false}}]]){
    status=answer;const other=monitor(hash,()=>status);await other.settle();assert.equal(other.el('controls').hidden,true,hash);
  }
  status={status:503};const seen=monitor('#token=look',()=>status={body:{...idle,controls:true}});await seen.settle();await seen.again();assert.equal(seen.el('controls').hidden,false);
});
test('a new pairing link opened over an expired monitor is taken',async()=>{
  const page=monitor('#token=old',()=>({status:401}));await page.settle();assert.match(page.el('fresh').textContent,/Pairing expired/);
  page.open('#elsewhere');assert.ok(!page.location.reloaded);page.open('#token=new');assert.ok(page.location.reloaded);
});
test('Start and Resume on the phone say how old the status they were chosen from is',async()=>{
  const sent=[];let clock=50;
  const page=monitor('#token=new',(to,_,data)=>{if(data)sent.push(data);return {body:data?{ok:true}:{...idle,controls:true,armed:true,control_epoch:'e',as_of:clock++}};});await page.settle();
  clock=90;await page.el('start').onclick();await page.settle();await page.el('stop').onclick();
  assert.deepEqual(sent,[{action:'start',control_epoch:'e',as_of:90},{action:'stop'}]);
  // A status that cannot be read says nothing, and then nothing is sent but a Stop.
  let out=false;const cut=monitor('#token=new',(to,_,data)=>{if(data)sent.push(data);return out&&!data?{status:503,body:{error:'Busy'}}:{body:data?{ok:true}:{...idle,controls:true,armed:true,control_epoch:'e',as_of:1}};});await cut.settle();
  sent.length=0;out=true;await cut.el('start').onclick();await cut.settle();assert.deepEqual(sent,[]);assert.match(cut.el('actionResult').textContent,/Busy/);
  await cut.el('stop').onclick();assert.deepEqual(sent,[{action:'stop'}]);
});

// A relief that the job cuts with another cutter than it was worked out for.
const deep={cutter_warnings:['This relief was worked out for another cutter. That would cut too deep.'],cuts_too_deep:true},shallow={cutter_warnings:['That would leave ridges or stock standing.'],cuts_too_deep:false};
async function relief(warned){
  const page=connected(),asked=[];let yes=false;page.context.confirm=text=>{asked.push(text);return yes;};
  const generated={lines:['G21','M5'],segments:[[0,0,1,1,-1,null,-1]],cut_length:1,cut_minutes:1,warnings:warned.cutter_warnings??[],mode:'router',bounds:[0,0,1,1],...warned};
  const api=page.get('api');page.context.__api=async(path,body)=>path==='generate'?generated:api(path,body);page.get('api=__api');
  await page.settle();page.get("add('Relief',[[[10,10],[20,10]]])");await page.$('preview').onclick();
  return Object.assign(page,{asked,say:answer=>{yes=answer;}});
}
test('a relief that its cutter would cut too deep is warned of, and sent only after a yes',async()=>{
  const page=await relief(deep);
  assert.match(page.$('message').textContent,/^Preview ready\. .*That would cut too deep\.$/);assert.equal(page.$('message').className,'error');
  for(const button of ['run','armPhone']){
    page.$('confirmed').checked=true;await assert.rejects(page.press(button),/^Error: Nothing was sent\. This relief/);
    assert.equal(page.of('run').length+page.of('arm').length,0);assert.match(page.asked.at(-1),/cut too deep\.\n\nCut it with this cutter all the same\?$/);
  }
  assert.equal(page.asked.length,2);page.say(true);
  page.$('confirmed').checked=true;await page.press('run');
  assert.equal(page.of('run')[0].cutter_confirmed,true);assert.equal(page.asked.length,3);
  page.get('download=()=>{}');await assert.rejects(page.press('export'),/^Error: Exported\. This relief/);  // the file is made, and it says so
});
test('a relief whose cutter leaves stock is told of and not asked about, and the right cutter is not mentioned',async()=>{
  for(const [job,said] of [[shallow,/^Preview ready\. .*stock standing\.$/],[{},/^Preview ready\. Confirm setup before running\.$/]]){
    const page=await relief(job);assert.match(page.$('message').textContent,said);
    page.$('confirmed').checked=true;await page.press('run');
    assert.equal(page.asked.length,0);assert.ok(!('cutter_confirmed' in page.of('run')[0]));
  }
});
test('the phone shows what the workstation says of the armed job, and asks with it',async()=>{
  const asked=[],body={...idle,controls:true,armed:true,control_epoch:'e',as_of:1,caution:deep.cutter_warnings[0]};
  const page=monitor('#token=new',(to,_,data)=>({body:data?{ok:true}:body}),text=>{asked.push(text);return false;});await page.settle();
  assert.match(page.el('armed').textContent,/^Preview armed on the workstation\. .*cut too deep/);
  await page.el('start').onclick();assert.match(asked[0],/^This relief.*cut too deep\.\n\nStart the job armed/);
  delete body.caution;await page.again();assert.equal(page.el('armed').textContent,'Preview armed on the workstation');
  await page.el('start').onclick();assert.match(asked[1],/^Start the job armed/);
});
