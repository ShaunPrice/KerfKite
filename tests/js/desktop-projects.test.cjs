// Projects the web editor saved (native/tests/data/web-editor.json, made by validation/record_web_editor.py) opened and
// saved by the desktop editor: nothing lost, nothing changed, and the job in the file the one the web editor writes.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),path=require('path');
const {ask,skip}=require('./desktop-functions.cjs');
const {assemble,layerFor,catalog}=require('../../studio/static/design-layers.js'),{plan}=require('../../studio/static/laser-order.js');
const file=path.join(__dirname,'..','..','native','tests','data','web-editor.json');
const plain=value=>JSON.parse(JSON.stringify(value));

function job(project){
  const rows=catalog(project.extras.designLayers),made=assemble(project.settings,project.objects,rows),order=project.extras.laserOrder;
  if(!order?.enabled||made.mode!=='laser')return made;
  const ids=[];
  for(const row of rows)if(row.output)for(const o of project.objects)if(o.output!==false&&layerFor(o,rows).id===row.id)ids.push(row.id);
  return plan(made,ids,{nearest:true,inside:true,dedupe:false,...order}).job;
}

test('a project the web editor saved comes back from the desktop editor member for member',{skip},()=>{
  const entries=JSON.parse(fs.readFileSync(file,'utf8'));
  assert.ok(entries.length>60);
  const kept=new Set(entries.flatMap(({project})=>Object.keys(project.extras)));
  for(const key of ['designLayers','placementSnap','solidCAD','solidRevision','laserOrder','fixtureSetup','rotary','business','pcbBoards'])assert.ok(kept.has(key),key);
  const saved=ask(entries.map(({project})=>['document.save',[project]]));
  entries.forEach(({name,project},i)=>{
    assert.ok(saved[i].value,`${name}: ${saved[i].error}`);
    assert.deepEqual(saved[i].value,plain({...project,settings:job(project)}),name);
  });
});
