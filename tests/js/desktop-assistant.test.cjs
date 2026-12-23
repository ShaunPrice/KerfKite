// The desktop editor as an assistant's workshop: the program started as a client starts it, over its standard input
// and output. No screen is needed. The tools themselves are tested in native/tests/desktop/workbench.cpp.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),os=require('os'),path=require('path'),{spawn}=require('child_process');
const build=process.env.KERFKITE_BUILD||path.join(__dirname,'..','..','build','native');
const program=['kerfkite-desktop','kerfkite-desktop.exe','kerfkite-desktop.app/Contents/MacOS/kerfkite-desktop'].flatMap(name=>[path.join(build,name),path.join(build,'Release',name)]).find(fs.existsSync);

function start(folder,more=[]){
  const child=spawn(program,['--assistant',folder,'--templates',path.join(__dirname,'..','..','studio','builtin_templates.kkart'),...more],{env:{...process.env,QT_QPA_PLATFORM:'offscreen'},stdio:['pipe','pipe','pipe']});
  const waiting=new Map();let rest='',next=0,errors='';
  const ended=new Promise(done=>child.on('exit',code=>{for(const {fail} of waiting.values())fail(Error('The program ended: '+errors));done(code);}));
  child.stderr.on('data',data=>{errors+=data;});
  child.stdout.setEncoding('utf8').on('data',data=>{
    rest+=data;
    for(let end;(end=rest.indexOf('\n'))>=0;rest=rest.slice(end+1)){
      const message=JSON.parse(rest.slice(0,end));  // nothing but messages is written there
      waiting.get(message.id)?.answer(message);waiting.delete(message.id);
    }
  });
  const send=message=>child.stdin.write(JSON.stringify({jsonrpc:'2.0',...message})+'\n');
  const ask=(method,params)=>new Promise((answer,fail)=>{const id=++next;waiting.set(id,{answer,fail});send({id,method,params});});
  const tool=async(name,args={})=>{
    const {result}=await ask('tools/call',{name,arguments:args});
    if(result.isError)throw Error(result.content[0].text);
    return result.structuredContent?.result??result.structuredContent??result;
  };
  return {child,ended,send,ask,tool,errors:()=>errors};
}

test('an assistant draws, models and exports in a window of its own',{skip:program?false:'kerfkite-desktop is not built',timeout:60000},async t=>{
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),'kerfkite-assistant-'));
  const {child,ended,send,ask,tool,errors}=start(folder);
  t.after(()=>{child.kill();fs.rmSync(folder,{recursive:true,force:true});});
  const hello=await ask('initialize',{protocolVersion:'2025-06-18',capabilities:{},clientInfo:{name:'test',version:'1'}});
  assert.equal(hello.result.serverInfo.name,'KerfKite Studio');
  send({method:'notifications/initialized'});
  const names=(await ask('tools/list',{})).result.tools.map(each=>each.name);
  for(const name of ['workshop_state','workshop_controls','workshop_action','workshop_command','workshop_macros','workshop_save_macro','workshop_macro','workshop_export','workshop_upload',
    'workshop_read_file','workshop_text','workshop_print','workshop_snapshot','design_actions','design_call','list_templates','preview_job','export_gcode'])assert.ok(names.includes(name),name);
  assert.ok(!names.some(name=>name.startsWith('pendant_')||name.startsWith('hosted_')));
  assert.equal((await tool('workshop_state')).objects,0);
  assert.equal((await tool('workshop_macro',{name:'Drawing frame',parameters:{width:80}})).state.objects,1);
  assert.deepEqual((await tool('workshop_macro',{name:'Mounting plate'})).state.featureNames,['Mounting plate1']);
  await assert.rejects(tool('workshop_command',{line:'rect -1 2'}),/positive dimensions/);
  const project=await tool('workshop_export',{kind:'project'}),data=await tool('workshop_read_file',{artifact:project.artifact,length:131072});
  const saved=JSON.parse(Buffer.from(data.content_base64,'base64'));
  assert.equal(saved.objects.length,1);
  assert.equal(saved.extras.solidCAD.features[0].scriptParameters.width,70);
  const image=(await ask('tools/call',{name:'workshop_snapshot',arguments:{}})).result.content[0];
  assert.ok(image.type==='image'&&Buffer.from(image.data,'base64').subarray(1,4).toString()==='PNG');
  // One workshop for a folder, and never a physical controller.
  const second=start(folder);
  assert.equal(await second.ended,1);
  assert.match(second.errors(),/Another assistant/);
  const armed=start(path.join(folder,'other'),['--enable-hardware']);
  assert.equal(await armed.ended,1);
  assert.match(armed.errors(),/no physical controller/);
  if((await tool('list_templates',{query:'flower'})).length===0)assert.fail(errors());
  // The client goes: so does the window.
  child.stdin.end();
  assert.equal(await ended,0);
});
