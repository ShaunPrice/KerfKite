const test=require('node:test'),assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm');
const source=fs.readFileSync(require('node:path').resolve(__dirname,'../../studio/static/app.js'),'utf8');
const start=source.indexOf('async function api(');
const apiSource=source.slice(start,source.indexOf('\nfunction ',start));
test('old server cannot silently drop holding tabs in preview, rotary or tool stages',async()=>{
 let calls=0;const context={offline:false,window:{studioSession:{advanced_cam:true,depth_paths:true}},token:'test',fetch:async()=>{calls++;return {ok:true,json:async()=>({})};},JSON};vm.createContext(context);vm.runInContext(apiSource,context);
 const project={mode:'router',operations:[{tabs:{width:5,height:1,count:3}}]};
 for(const path of ['generate','rotary','tool-changes'])await assert.rejects(context.api(path,path==='generate'?project:{project}),/cannot preserve/);
 assert.equal(calls,0);context.window.studioSession.holding_tabs=true;await context.api('generate',project);assert.equal(calls,1);
});
// What was asked for before a stop and reaches the server after it is refused there, by the count of stops it carries.
function editor(answers){
 const sent=[],context={offline:false,window:{studioSession:{}},token:'test',JSON,AbortSignal,fetch:async(url,{method,headers})=>{sent.push([url,method,headers['X-KerfKite-Stops']]);const [ok,body]=answers(url);return {ok,json:async()=>body};}};
 vm.createContext(context);vm.runInContext(apiSource,context);return {api:context.api,sent};
}
test('every request to the machine carries the stops counted when it was asked for',async()=>{
 let stops=3;const {api,sent}=editor(()=>[true,{stops}]),jog={action:'jog',axis:'X',distance:1,feed:300};
 await api('command',jog);assert.deepEqual(sent.pop(),['/api/command','POST',undefined]);  // not told yet: the server counts on arrival
 await api('status');assert.deepEqual(sent.pop(),['/api/status','GET',undefined]);
 for(const path of ['command','run','arm','head','level/probe','setup/probe','setup/setting','setup/macro']){await api(path,{});assert.deepEqual(sent.pop(),['/api/'+path,'POST','3']);}
 const asked=api.stops;stops=4;await api('status');sent.pop();
 await api('command',jog,asked);assert.equal(sent.pop()[2],'3');await api('command',jog);assert.equal(sent.pop()[2],'4');
 stops=3;await api('status');sent.pop();await api('command',jog);assert.equal(sent.pop()[2],'4');  // an answer that was overtaken
});
test('after its own stop the editor asks for the count before the next request, also when the controller refused it',async()=>{
 for(const taken of [true,false]){
  let stops=7;const {api,sent}=editor(url=>url==='/api/command'?(stops++,[taken,taken?{ok:true}:{error:'Connect first'}]):[true,{stops}]);
  await api('status');const stop=api('command',{action:'reset'});
  if(taken)await stop;else await assert.rejects(stop,/Connect first/);
  assert.deepEqual(sent.map(([url])=>url),['/api/status','/api/command','/api/status']);assert.equal(api.stops,8);
 }
});
