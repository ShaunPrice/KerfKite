// Asks the desktop editor's calculations (kerfkite_functions) and holds their answers against the web editor's
// modules. ask([['module.function', [arguments...]], ...]) gives [{value}|{error}|{missing}, ...].
const assert=require('node:assert/strict'),fs=require('fs'),path=require('path'),{spawnSync}=require('child_process');
const root=path.join(__dirname,'..','..'),build=process.env.KERFKITE_BUILD||path.join(root,'build','native');
const program=['','.exe'].flatMap(end=>[path.join(build,'kerfkite_functions'+end),path.join(build,'Release','kerfkite_functions'+end)]).find(fs.existsSync);
function ask(calls){
  const run=spawnSync(program,[],{input:calls.map(([call,args])=>JSON.stringify({call,with:args})).join('\n')+'\n',encoding:'utf8',maxBuffer:1<<30});
  assert.equal(run.status,0,run.stderr);
  return run.stdout.trim().split('\n').map(line=>JSON.parse(line));
}
// Numbers within `slack` of one another, everything else the same.
function near(got,want,slack=1e-9,at='$'){
  if(typeof want==='number'&&typeof got==='number'){assert.ok(Math.abs(got-want)<=slack*Math.max(1,Math.abs(want)),`${at}: ${got} for ${want}`);return;}
  if(want===null||typeof want!=='object'){assert.equal(got,want,at);return;}
  assert.equal(Array.isArray(got),Array.isArray(want),at);
  const keys=o=>Object.keys(o).filter(k=>o[k]!==undefined).sort();
  assert.deepEqual(keys(got),keys(want),at);
  for(const k of keys(want))near(got[k],want[k],slack,`${at}.${k}`);
}
// The same answer, or a refusal from both. `run` is the web editor's function for the arguments.
function same(name,cases,run,slack=1e-9){
  const answers=ask(cases.map(args=>[name,args]));
  answers.forEach((answer,i)=>{
    let want,refused=null;
    try{want=JSON.parse(JSON.stringify(run(...structuredClone(cases[i]))??null));}catch(e){refused=e.message;}
    assert.ok(!('missing' in answer),`${name} is missing`);
    if(refused!==null)assert.ok('error' in answer,`${name} ${i}: the web editor refuses (${refused}), the desktop editor does not`);
    else{assert.ok(!('error' in answer),`${name} ${i}: ${answer.error}`);near(answer.value??null,want,slack,`${name} ${i}`);}
  });
}
module.exports={ask,near,same,skip:program?false:'kerfkite_functions is not built'};
