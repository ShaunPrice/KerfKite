// A relief that is cut with another cutter than it was worked out for: the web editor's own CAM says what the core says.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),os=require('os'),path=require('path'),{spawnSync}=require('child_process');
const {generate}=require('../../studio/static/offline-cam.js');
const root=path.join(__dirname,'..','..'),build=process.env.KERFKITE_BUILD||path.join(root,'build','native');
const cam=['','.exe'].flatMap(end=>[path.join(build,'kerfkite-cam'+end),path.join(build,'Release','kerfkite-cam'+end)]).find(fs.existsSync);
const base={mode:'router',protocol:'grbl',operation:'line',width:100,height:100,stock_thickness:10,depth:3,step:3,feed:600,plunge:200,power:1000,safe:5,passes:1};
const relief={paths:[[[10,10],[30,10]]],path_depths:[[-1,-2]]};
function core(projects){
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),'kk-relief-')),file=path.join(folder,'jobs.jsonl');
  try{
    fs.writeFileSync(file,projects.map(project=>JSON.stringify({project})).join('\n')+'\n');
    const run=spawnSync(cam,['batch','--own',file],{encoding:'utf8',maxBuffer:1<<28});assert.equal(run.status,0,run.stderr);
    return run.stdout.trim().split('\n').map(line=>JSON.parse(line).ok);
  }finally{fs.rmSync(folder,{recursive:true});}
}
const told=job=>({cutter_warnings:job.cutter_warnings,cuts_too_deep:job.cuts_too_deep,warnings:job.warnings.filter(line=>line.startsWith('This relief'))});

test('a wider cutter is too deep, a smaller one leaves stock, and the right one is not mentioned',()=>{
  const cut=(tool_diameter,tool_shape,made={diameter:3,shape:'ball'})=>generate({...base,...relief,relief_cutter:made,tool_diameter,...(tool_shape?{tool_shape}:{})});
  assert.ok(!('cutter_warnings' in cut(3,'ball'))&&!('cuts_too_deep' in cut(3)));
  for(const [d,shape] of [[6,'ball'],[6],[3,'flat'],[1,'flat']]){const job=cut(d,shape);assert.equal(job.cuts_too_deep,true,`${d} ${shape}`);assert.match(job.cutter_warnings[0],/too deep: make the relief again/);assert.ok(job.warnings.includes(job.cutter_warnings[0]));}
  for(const [d,shape] of [[1,'ball'],[2],[3,'v']]){const job=cut(d,shape);assert.equal(job.cuts_too_deep,false,`${d} ${shape}`);assert.match(job.cutter_warnings[0],/stock standing/);}
  assert.equal(cut(6,'ball',{diameter:6,shape:'flat'}).cuts_too_deep,false);
  assert.ok(!('cutter_warnings' in generate({...base,paths:relief.paths,relief_cutter:{diameter:3,shape:'ball'},tool_diameter:6})));  // no depths of its own
});
test('the web editor and the core say the same of every cutter',{skip:cam?false:'kerfkite-cam is not built'},()=>{
  const projects=[];
  for(const made of [{diameter:3.175,shape:'ball'},{diameter:6,shape:'flat'},{diameter:6,shape:'ball'},{diameter:6,shape:'v'},{diameter:'6',shape:'ball'},{shape:'ball'},{diameter:0,shape:'ball'},null,5,[]])
    for(const tool_diameter of [undefined,.5,3.17,3.175,3.18,3.19,6,6.35])for(const tool_shape of [undefined,'ball','flat','v'])for(const v_angle of tool_shape==='v'?[undefined,20,90,150]:[undefined])
      projects.push({...base,...relief,relief_cutter:made,tool_diameter,tool_shape,v_angle});
  const [a,b]=[projects[45],projects[60]].map(p=>({...relief,relief_cutter:p.relief_cutter,feed:300}));
  projects.push({...base,tool_diameter:8,tool_shape:'ball',operations:[a,a,b]},{...base,tool_diameter:3.175,operations:[a,{paths:relief.paths}]});
  const said=core(projects);let warned=0;
  projects.forEach((p,i)=>{const own=told(generate(p));warned+=own.cutter_warnings?1:0;assert.deepEqual(own,told(said[i]),JSON.stringify(p));});
  assert.ok(warned>100,`${warned}`);
});
