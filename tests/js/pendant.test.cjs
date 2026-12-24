const test=require('node:test');const assert=require('node:assert/strict');
const {keyboard,gamepad,command,createJogger}=require('../../studio/static/pendant.js');
const pad=(axes,mapping='standard',held=true)=>({connected:true,mapping,axes,buttons:Array.from({length:6},(_,i)=>({pressed:i===4&&held}))});
test('keyboard maps only navigation jog keys and bounds the payload',()=>{assert.deepEqual(keyboard('PageUp'),['Z',1]);assert.equal(keyboard('s'),null);assert.deepEqual(command(['X',-1],.1,300),{action:'jog',axis:'X',distance:-.1,feed:300});assert.throws(()=>command(['A',1],1,300));assert.throws(()=>command(['X',1],100,300));assert.throws(()=>command(['X',1],1,Infinity));assert.throws(()=>command(['X',1],1,1001));});
test('standard gamepad requires deadman, deadzone and explicit axis mapping',()=>{assert.equal(gamepad(pad([.9,0],'',true)),null);assert.equal(gamepad(pad([.9,0],'standard',false)),null);assert.equal(gamepad(pad([.3,.4])),null);assert.deepEqual(gamepad(pad([.7,-.9])),['Y',1]);assert.equal(gamepad(pad([0,0,0,-.9]),'xy'),null);assert.deepEqual(gamepad(pad([0,0,0,-.9]),'xyz'),['Z',1]);assert.equal(gamepad(pad([.9,0]),'unknown'),null);});
test('only one request is outstanding; disabling while status is pending sends no motion',async()=>{let resolve,enabled=true,sends=0;const q=createJogger({status:()=>new Promise(r=>resolve=r),enabled:()=>enabled,send:async()=>sends++});const first=q.jog(command(['X',1],1,300));assert.equal(await q.jog(command(['Y',1],1,300)),false);enabled=false;resolve({connected:true,state:'Idle'});assert.equal(await first,false);assert.equal(sends,0);assert.equal(q.pending,false);});
test('deadman release during awaited status prevents dispatch and busy state rejects jog',async()=>{let resolve,held=true,sends=0;const q=createJogger({status:()=>new Promise(r=>resolve=r),enabled:()=>true,send:async()=>sends++});const request=q.jog(command(['X',1],1,300),()=>held);held=false;resolve({connected:true,state:'Idle'});assert.equal(await request,false);assert.equal(sends,0);const busy=createJogger({status:async()=>({connected:true,state:'Run',active:true}),enabled:()=>true,send:async()=>sends++});assert.equal(await busy.jog(command(['X',1],1,300)),false);assert.equal(sends,0);});
test('idle authorized jog dispatches exactly one bounded command',async()=>{const sent=[];const q=createJogger({status:async()=>({connected:true,state:'Idle',active:false}),enabled:()=>true,send:async payload=>sent.push(payload)});assert.equal(await q.jog(command(['Z',-1],.01,50)),true);assert.equal(sent.length,1);assert.equal(sent[0].distance,-.01);});
test('Reset asks nothing while the machine moves: the question would shut STOP out',async()=>{
  const fs=require('fs'),path=require('path'),{Page}=require('./web-page.cjs'),page=new Page(),sent=[];let asked=0;
  await page.get('studioReady');page.context.document.addEventListener=()=>{};
  Object.assign(page.context,{confirm:()=>{asked++;return false;},__api:async(name,data)=>{sent.push(data.action);}});page.get('api=__api');
  page.get(fs.readFileSync(path.join(__dirname,'..','..','studio','static','pendant.js'),'utf8').replace("typeof module!=='undefined'&&module.exports",'false'));
  const idle={connected:true,ready:true,state:'Idle',active:false};
  for(const [status,questions,stops] of [[idle,1,0],[{...idle,state:'Run',active:true},1,1],[{...idle,state:'Jog'},1,2],[{...idle,state:'Hold',active:true},1,3]]){
    page.context.__status=status;page.get('latest=__status');await page.$('pendantReset').onclick();
    assert.deepEqual([asked,sent.length],[questions,stops],status.state);
  }
});
test('a jog carries the stops counted when the key was pressed, not when the controller had answered',async()=>{
  const sent=[],source={stops:3};
  const q=createJogger({status:async()=>{source.stops=4;return {connected:true,state:'Idle',active:false};},enabled:()=>true,send:async(payload,stops)=>sent.push(stops)});
  assert.equal(await q.jog(command(['X',1],1,300),undefined,source.stops),true);assert.deepEqual(sent,[3]);
  assert.match(require('fs').readFileSync(require('path').join(__dirname,'..','..','studio','static','pendant.js'),'utf8'),/guard\(\),api\.stops\)/);
});
