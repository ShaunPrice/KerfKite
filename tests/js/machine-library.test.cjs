const test=require('node:test'),assert=require('node:assert/strict');
require('../../studio/static/protocols.js');
const {validate}=require('../../studio/static/machine-library.js');
const profile={name:' Bench router ',width:420,height:297,zTravel:60,protocol:'grbl'};
test('a profile keeps its measured work area and dialect',()=>assert.deepEqual(validate(profile),{name:'Bench router',width:420,height:297,zTravel:60,protocol:'grbl'}));
test('a profile made from a controller report remembers its machine',()=>{
  assert.equal(validate({...profile,source:'grbl|Grbl 1.1h|420|297|60'}).source,'grbl|Grbl 1.1h|420|297|60');
  for(const source of ['',42,null,'x'.repeat(121)])assert.equal('source' in validate({...profile,source}),false);
});
test('travel outside what a workspace allows is refused',()=>{
  assert.throws(()=>validate({...profile,width:2500}),/between 1 and 2,000/);
  assert.throws(()=>validate({...profile,zTravel:0}),/Z travel/);
  assert.equal(validate({...profile,zTravel:null}).zTravel,null);
});
test('settings taken from the controller show their panel and withdraw the preview',async()=>{
  const page=new (require('./web-page.cjs').Page)({files:['machine-library.js'],server:path=>path==='machine'?{available:true,identity:'x',name:'Mill',environment:{width:300,height:200,protocol:'grbl',power_max:800,laser_mode:true},reported:[],missing:[],warnings:[]}:undefined});
  page.context.projectExtras={};page.$('profile').options=[];page.context.Option=function(label,value){return {label,value,dataset:{},remove(){}};};await page.settle();page.set({mode:'router',power:1000});page.get('modeUI();invalidate();preview={};');page.$('confirmed').checked=true;
  await page.press('machine-read');
  assert.deepEqual([page.$('mode').value,Number(page.$('power').value)],['laser',800]);
  assert.equal(page.$('laserSettings').hidden,false);assert.equal(page.$('routerSettings').hidden,true);
  assert.equal(page.json('preview'),null);assert.equal(page.$('confirmed').checked,false);
  // A report that changes nothing, as from a machine the project is set up for, leaves the job as it is.
  page.get('preview={}');page.$('confirmed').checked=true;await page.press('machine-read');
  assert.deepEqual(page.json('preview'),{});assert.equal(page.$('confirmed').checked,true);
});
