// The desktop editor's job request against the web editor's, for the same projects.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),os=require('os'),path=require('path');
const {execFileSync}=require('child_process');
const {assemble}=require('../../studio/static/design-layers.js');
const root=path.join(__dirname,'..','..'),build=process.env.KERFKITE_BUILD||path.join(root,'build','native');
const program=['','.exe'].flatMap(end=>[path.join(build,'kerfkite_document_selftest'+end),path.join(build,'Release','kerfkite_document_selftest'+end)]).find(fs.existsSync);

const layer=(id,change={})=>({id,name:id,color:'#176a9a',visible:true,output:true,settings:{},...change});
const line=(name,y,change={})=>({name,paths:[[[0,y],[20,y]],[[0,y+1],[20,y+1]]],...change});
const base={mode:'router',protocol:'grbl',feed:600,power:1000,depth:1,operation:'line',width:300,height:200,stock_thickness:10,dwell_units:''};
const projects={
  plain:{settings:base,objects:[line('a',0),line('b',5)]},
  overrides:{settings:base,objects:[line('a',0,{operationSettings:{feed:90,tool_id:'t1',mode:'laser',unknown:1},powers:[[.5,1],[0,.25]]}),line('b',5,{output:false}),line('c',9,{depths:[[-1,-2],[-.5,0]]})]},
  layers:{settings:{...base,mode:'laser'},extras:{designLayers:[layer('last',{settings:{feed:200,tabs:null,power:300,mode:'router'}}),layer('default'),layer('off',{output:false}),layer('hidden',{visible:false})]},
    objects:[line('a',0),line('b',5,{designLayerId:'last',powers:[[1,1],[.1,.2]]}),line('c',9,{designLayerId:'off'}),line('d',12,{designLayerId:'hidden'}),line('e',15,{designLayerId:'gone'})]},
  lettering:{settings:{...base,operation:'vcarve'},objects:[line('text',0,{textOptions:{},depths:[[-2,-2],[-2,-2]]}),line('tilted',5,{textOptions:{},depths:[[-2,-3],[-2,-2]]}),line('outline',9,{textOptions:{},depths:[[-2,-2],[-2,-2]],operationSettings:{operation:'line'}}),line('roughing',12,{depths:[[-2,-2],[-2,-2]]})]},
  empty:{settings:base,objects:[]},
};
test('the desktop editor asks for the same job as the web editor',{skip:program?false:'kerfkite_document_selftest is not built'},()=>{
  const folder=fs.mkdtempSync(path.join(os.tmpdir(),'kk-document-'));
  try{
    for(const [name,p] of Object.entries(projects)){
      const file=path.join(folder,name+'.json');
      fs.writeFileSync(file,JSON.stringify({format:'pi-cnc-studio/1',...p}));
      const got=JSON.parse(execFileSync(program,[file],{encoding:'utf8'})),want=assemble(p.settings,p.objects,p.extras?.designLayers);
      // The desktop editor adds its first value for a setting the file does not give.
      const known=(g,w)=>Object.fromEntries(Object.keys(g).filter(k=>Object.hasOwn(w,k)).map(k=>[k,g[k]]));
      assert.equal(got.operations.length,want.operations.length,name);
      want.operations.forEach((op,i)=>assert.deepEqual(known(got.operations[i],op),JSON.parse(JSON.stringify(op)),`${name} ${i}`));
      assert.deepEqual(got.paths,want.paths,name);
    }
  }finally{fs.rmSync(folder,{recursive:true,force:true});}
});
