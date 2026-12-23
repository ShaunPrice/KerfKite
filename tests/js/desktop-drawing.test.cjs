// The desktop editor's drawing calculations against the web editor's modules, over generated cases.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),path=require('path'),vm=require('vm');
const {ask,near,same,skip}=require('./desktop-functions.cjs');
const folder=path.join(__dirname,'..','..','studio','static'),source=name=>fs.readFileSync(path.join(folder,name),'utf8');
const shapes=require('../../studio/static/shapes.js'),editing=require('../../studio/static/shape-editing.js'),ornaments=require('../../studio/static/ornaments.js');
const layout=require('../../studio/static/layout-tools.js'),rotation=require('../../studio/static/rotation-handles.js'),corner=require('../../studio/static/corner-geometry.js');
const placement=require('../../studio/static/placement.js'),layers=require('../../studio/static/design-layers.js');

let seed=20261223;
const random=()=>{seed=(Math.imul(seed^seed>>>15,seed|1)+0x6d2b79f5)|0;let t=seed^seed>>>7;t=Math.imul(t,61|t)^t;return((t^t>>>14)>>>0)/4294967296;};
const from=(low,high)=>low+(high-low)*random(),pick=list=>list[Math.floor(random()*list.length)],whole=(low,high)=>Math.floor(from(low,high+1));
const many=(count,make)=>Array.from({length:count},(_,i)=>make(i));
const points=(n,size=200)=>many(n,()=>[from(0,size),from(0,size)]);
const rect=(x,y,w,h,extra={})=>({name:'Rectangle',paths:[[[x,y],[x+w,y],[x+w,y+h],[x,y+h],[x,y]]],...extra});
const check=(name,body)=>test(name,{skip},body);
// A module's own function, cut out of the page script that holds it.
function cut(file,start,end,context,result){
  const text=source(file),a=text.indexOf(start),b=text.indexOf(end,a);
  assert.ok(a>=0&&b>a,`${file}: ${start}`);
  return vm.runInNewContext(`${text.slice(a,b)};${result}`,context);
}
const plain=value=>JSON.parse(JSON.stringify(value));

check('simple shapes',()=>{
  const added=[],insert=cut('app.js','function insertPrimitive','for(const [id,kind]',{add:(name,paths)=>added.push(paths),Math,Array,Error},'insertPrimitive');
  same('app.insertPrimitive',many(30,i=>[pick(['rectangle','ellipse','line']),from(0,500),from(0,300),from(.1,200),from(.1,200)]),(...a)=>{insert(...a);return plain(added.pop());});
});
check('polygons and their refusals',()=>same('shapes.polygon',[
  ...many(150,()=>[{x:from(0,400),y:from(0,400),width:from(.1,300),height:from(.1,300),sides:whole(3,128),rotation:from(-360,360),bore:random()<.5?0:from(0,40)}]),
  ...[{sides:2},{sides:129},{sides:5.5},{sides:'7'},{width:0},{x:-1},{x:2001},{rotation:400},{bore:60},{bore:51.97},{bore:51.95},{sides:null},{height:'abc'},{rotation:undefined}].map(change=>[{x:20,y:20,width:60,height:60,sides:6,...change}])],
  shapes.polygon));
const gear=()=>({x:from(0,100),y:from(0,100),teeth:whole(12,60),module:from(.3,4),pressureAngle:pick([14.5,20,22.5,25]),backlash:pick([0,.05,from(0,.3)]),bore:pick([0,0,from(0,12)]),rotation:from(-180,180)});
check('involute gears and their refusals',()=>{
  const cases=[...many(120,()=>[gear()]),...[{teeth:3},{teeth:12},{teeth:12.5},{module:60},{module:.05},{backlash:4},{bore:200},{pressureAngle:10},{pressureAngle:undefined},{rotation:null},{teeth:200,module:20},
    {x:'20',y:'20',teeth:'24',module:'2',bore:'8'},{teeth:' 24 '},{teeth:''}].map(change=>[{x:20,y:20,teeth:20,module:2,pressureAngle:20,backlash:0,bore:8,rotation:0,...change}])];
  same('shapes.gear',cases,shapes.gear);
  same('shapes.gearDimensions',cases,shapes.gearDimensions);
});
check('changing a polygon or gear that has been moved, turned and stretched',()=>{
  const moved=(o,stretch)=>{const a=from(-3,3),sx=stretch?from(.5,2):1,sy=stretch?from(.5,2):1,dx=from(100,400),dy=from(100,400),turn=p=>[dx+(p[0]*Math.cos(a)-p[1]*Math.sin(a))*sx,dy+(p[0]*Math.sin(a)+p[1]*Math.cos(a))*sy];
    return {...o,paths:o.paths.map(p=>p.map(turn))};};
  const objects=many(80,i=>{
    if(i%2){const options={...gear(),x:from(0,40),y:from(0,40)};
      try{return moved({name:pick([`Involute gear · ${options.teeth} teeth`,'Drive']),paths:shapes.gear(options),gear:options,output:false},false);}catch{return rect(1,1,5,5);}}
    const options={x:20,y:20,width:from(10,80),height:from(10,80),sides:whole(3,20),rotation:from(-90,90),bore:pick([0,2])},o={name:pick([`${options.sides}-sided polygon`,'Plate']),paths:shapes.polygon(options),polygon:options};
    if(i%4===0){o.name=`${options.sides}-sided polygon`;delete o.polygon;}
    return moved(o,true);
  });
  const odd=[{name:'6-sided polygon',paths:[[[0,0],[1,0],[1,1]]]},{name:'x6-sided polygon',paths:shapes.polygon({x:0,y:0,width:10,height:10,sides:6})},{...objects[1],depths:[]},{...objects[1],surface:{}}];
  const edited=structuredClone(objects[2]);edited.paths.at(-1)[1][0]+=.01;const holed=structuredClone(objects[1]);holed.paths.unshift(holed.paths[0]);odd.push(edited,holed);
  same('shape-editing.definition',[...objects,...odd].map(o=>[o]),editing.definition,1e-7);
  const changes=()=>pick([{teeth:whole(6,60)},{module:from(.3,5)},{bore:from(0,10)},{rotation:from(-90,90)},{pressureAngle:20},{sides:whole(2,30)},{backlash:.1}]);
  same('shape-editing.regenerate',[...objects.flatMap(o=>many(4,()=>[o,changes(),1000,1000])),...odd.map(o=>[o,{sides:7},1000,1000]),[objects[2],{sides:9},150,150]],editing.regenerate,1e-7);
});
check('drilling patterns and their refusals',()=>{
  const run=fields=>{let click,made;const context={window:{},Math,Array,Number,Error,task:f=>f,message:()=>{},addGenerated:(name,paths,more)=>{made={name,paths,...more};},
    $:id=>id==='addDrillHoles'?{set onclick(f){click=f;}}:{value:fields[id],valueAsNumber:typeof fields[id]==='number'?fields[id]:NaN}};
    vm.runInNewContext(source('drill-editor.js'),context);click();return plain(made);};
  const base={mode:'router',drillX:25,drillY:30,drillCols:2,drillRows:2,drillDX:12,drillDY:10,tool_diameter:4,depth:2.5,safe:3,plunge:80,power:9000,drill_peck:1,drill_point_angle:118};
  same('drill-editor.pattern',[[base],...many(20,()=>[{...base,drillX:from(0,90),drillCols:whole(1,6),drillRows:whole(1,6),tool_diameter:from(.1,9)}]),
    ...[{mode:'laser'},{drillX:null},{tool_diameter:0},{tool_diameter:101},{drillCols:0},{drillCols:31},{drillRows:1.5},{drillDX:3},{drillDX:3,drillCols:1},{drillDY:null},{drillDY:null,drillRows:1},{depth:null}].map(c=>[{...base,...c}])],run);
});
check('mirroring, arrays and the Bézier curve',()=>{
  const act=(id,object,answers)=>{const objects=[object];let click;
    const context={structuredClone,Math,Number,Error,Array,CNCOrnaments:{},task:f=>f,objects,selected:0,selectedObject:()=>objects[0],invalidate(){},draw(){},shape:()=>answers,addGenerated:(n,p)=>objects.push({name:n,paths:p}),prompt:()=>String(answers.shift()),
      bounds:p=>{const f=p.flat();return[Math.min(...f.map(q=>q[0])),Math.min(...f.map(q=>q[1])),Math.max(...f.map(q=>q[0])),Math.max(...f.map(q=>q[1]))];},$:()=>({set onclick(f){click=f;}})};
    const text=source('advanced-editor.js'),line=start=>{const a=text.indexOf(start);return text.slice(a,text.indexOf('\n',a));};
    vm.runInNewContext(line('function askNumber')+line(`$('${id}').onclick`),context);click();return plain(objects);};
  const object=()=>({name:'a',paths:[points(4),points(3)],depths:[[0,0,0,0],[0,0,0]],layoutGroup:'g'});
  same('advanced-editor.mirror',many(10,()=>[object()]),o=>act('mirrorObject',o)[0]);
  same('advanced-editor.array',[...many(10,()=>[object(),whole(1,5),whole(1,5),from(0,20)]),[object(),31,1,1],[object(),20,20,1],[object(),1.5,2,1],[object(),2,2,-1]],(o,...a)=>act('arrayObject',o,a).slice(1));
  same('advanced-editor.bezier',many(10,()=>[from(0,50),from(0,50),from(1,90),from(1,90)]),(...a)=>act('bezierObject',object(),a)[1].paths);
});
check('the built-in ornaments',()=>{
  const got=ask([['ornaments.designs',[]]])[0].value,want=ornaments.designs;
  near(got,plain(want),1e-7);
  same('ornaments.clip',many(60,()=>[many(3,()=>points(whole(2,8))),(p=>[...p,p[0]])(points(whole(3,9)))]),ornaments.clip);
  same('ornaments.inside',many(200,()=>[[from(0,200),from(0,200)],points(7)]),ornaments.inside);
});
check('aligning and equal gaps',()=>{
  const modes=['left','right','top','bottom','centre-x','centre-y','centre','distribute-x','distribute-y'],object=()=>rect(from(0,150),from(0,150),from(1,40),from(1,40));
  const order=n=>many(n,i=>i).sort(()=>random()-.5);
  const cases=many(400,i=>{const n=whole(1,6);return[many(n,object),order(n).slice(0,whole(1,n)),modes[i%9],200,200,pick(['selection','bed'])];});
  cases.push([[object()],[0,0],'left',200,200,'bed'],[[object()],[3],'left',200,200,'bed'],[[object()],[],'left',200,200,'bed'],[[object()],[0],'up',200,200,'bed'],[[object()],[0],'left',0,200,'bed'],
    [[object()],[0],'left',200,2001,'bed'],[[{paths:[]}],[0],'left',200,200,'bed'],[[{paths:[[[0,0]]]}],[0],'left',200,200,'bed'],[[{paths:[[[0,0],[1,'2']]]}],[0],'left',200,200,'bed']);
  same('layout-tools.plan',cases,layout.plan);
  same('layout-tools.apply',many(40,()=>[[object(),{...object(),gear:{x:'10',y:4,teeth:20},surface:{x:null,y:3,depth:2},textOptions:{x:1}},object()],[{index:1,dx:from(-9,9),dy:from(-9,9)},{index:2,dx:1,dy:0}]]),layout.apply);
});
check('layout groups and snapping',()=>{
  const objects=many(12,i=>rect(i,i,5,5,{layoutGroup:pick(['a','b','',undefined,3])}));
  same('placement.members',[...many(12,i=>[objects,i]),[objects,40]],placement.members);
  same('placement.nearest',many(200,()=>[[from(0,20),from(0,20)],points(30,20),from(.1,4)]),placement.nearest);
  const value={'placement-vertices':'vertices','placement-grid':'grid'};
  const run=(point,paths,reach,saved)=>{
    const bins=new Map();
    for(const p of paths.flat()){const key=Math.floor(p[0]/reach)+','+Math.floor(p[1]/reach);bins.set(key,[...bins.get(key)||[],p]);}
    const pitch=saved.pitch>=.01&&saved.pitch<=100?saved.pitch:1;
    globalThis.$=id=>({checked:saved[value[id]]===true,valueAsNumber:pitch});
    try{return placement.snap(point,{bins,cell:reach});}finally{delete globalThis.$;}
  };
  same('placement.snap',many(600,()=>[[from(-5,20),from(-5,20)],[points(20,20),points(9,20)],from(.2,3),{grid:random()<.6,vertices:random()<.6,pitch:pick([1,.5,2.5,.1,0,500])}]),run);
});
check('pivots and turning',()=>{
  const object=()=>({name:'a',paths:[points(6).map(p=>p.map(v=>v+300)),points(4).map(p=>p.map(v=>v+300))],...random()<.5?{rotationPivot:{u:from(-.5,1.5),v:from(-.5,1.5)}}:{},depths:[[0]]});
  const cases=many(150,()=>[object(),from(-7,7),800,800]);
  cases.push([{...object(),surface:{}},1,800,800],[object(),1,300,300],[object(),1e6,800,800],[{paths:[]},1,800,800],[{paths:[[]]},1,800,800],[{paths:[[[5,5],[5,9]]]},.4,800,800],[{...object(),rotationPivot:{u:'1',v:1}},.4,800,800]);
  same('rotation-handles.rotate',cases,rotation.rotate);
  same('rotation-handles.pivot',cases.map(c=>[c[0]]),rotation.pivot);
  same('rotation-handles.relative',many(20,()=>[object().paths,[from(0,900),from(0,900)]]),rotation.relative);
  same('rotation-handles.delta',many(200,()=>[...points(3),random()<.5]),rotation.delta);
});
check('trimming two lines into a corner',()=>{
  same('corner-geometry.intersection',[...many(300,()=>points(4,20)),[[0,0],[10,0],[0,1],[10,1]],[[0,0],[10,0],[10,0],[10,5]],[[0,0],[0,0],[1,1],[2,2]]],corner.intersection);
  same('corner-geometry.nearest',[...many(200,()=>[points(whole(2,9),20),[from(0,20),from(0,20)]]),[[[1,1],[1,1]],[0,0]]],corner.nearest);
  const straight=(a,b,n)=>many(n+1,i=>[a[0]+(b[0]-a[0])*i/n,a[1]+(b[1]-a[1])*i/n]);
  const line=()=>random()<.4?points(whole(2,5),60):straight(...points(2,60),whole(1,12));
  const at=p=>{const target=[from(0,60),from(0,60)],hit=corner.nearest(p,target);return{edge:hit.edge,t:hit.t,point:hit.point};};
  const cases=many(500,()=>{const a=line(),b=line();return[a,at(a),b,at(b)];});
  const box=[[0,0],[9,0],[9,9],[0,0]];cases.push([box,at(box),...cases[0].slice(2)]);
  // T and end junctions, and picks on the crossing itself.
  for(const point of [[0,0],[5,0],[10,0]])cases.push([[[0,0],[10,0]],{edge:0,t:point[0]/10,point},[[5,-5],[5,5]],{edge:0,t:1,point:[5,5]}],[[[0,0],[10,0]],{edge:0,t:.3,point:[3,0]},[point,[5,8]],{edge:0,t:.9,point:[4.5+point[0]*.1,7.2]}]);
  same('corner-geometry.joinPaths',cases,corner.joinPaths,1e-7);
  const joins=cases.flatMap(([a,pa,b,pb])=>{try{return[[a,b,corner.joinPaths(a,pa,b,pb)]];}catch{return[];}});
  assert.ok(joins.length>40,`${joins.length} joins`);
  same('corner-geometry.channel',joins.map(([a,b,join],i)=>[a.map(()=>i%5?-2:-Math.abs(from(0,3))),b.map(()=>-2),join]),corner.channel);

  // The whole edit: what may be joined, and what the objects are afterwards.
  const run=(objects,a,b)=>{
    const context={window:{CNCDesignLayers:null},geometry:corner,CNCRotation:rotation,Error,Object,Array,JSON,Set,Boolean,Math,objects,selected:-1,invalidate(){},draw(){},message(){},stop(){},
      hint:text=>{throw Error(text);},picks:[a,b].map(p=>({object:objects[p.object],pathIndex:p.pathIndex,edge:p.edge,t:p.t,point:p.point})),proposal:true};
    return plain(vm.runInNewContext(source('corner-join.js').match(/ {2}const editableFields[\s\S]*?\n(?= {2}function pick)/)[0]+source('corner-join.js').match(/ {2}function apply\(\)[\s\S]*?\n {2}}\n/)[0]
      +';checkPath(picks[0]);checkPath(picks[1]);apply();({objects,selected})',context));
  };
  const extras=[{},{},{designLayerId:'default'},{designLayerId:'cut'},{output:false},{operationSettings:{feed:1,depth:2}},{operationSettings:{depth:2,feed:1}},{operationSettings:{}},{gear:{}},{solidLink:{}},{layoutGroup:'a'},{rotationPivot:{u:0,v:.3}},{depths:1},{depths:1},{powers:1}];
  const object=(paths,extra)=>({name:pick(['a','b']),paths,...extra,...extra.depths?{depths:paths.map(p=>p.map(()=>-1))}:{},...extra.powers?{powers:paths.map(p=>p.map(()=>.5))}:{}});
  const crossing=joins.slice(0,60).map(([a,b])=>cases.find(c=>c[0]===a&&c[2]===b));
  same('corner-join.apply',crossing.flatMap(([a,pa,b,pb])=>many(6,i=>{
    if(i===0)return[[object([points(3),a,b],pick(extras)),object([points(2)],{})],{object:0,pathIndex:1,...pa},{object:0,pathIndex:2,...pb}];
    const one=pick(extras),two=i%2?one:pick(extras);
    return[[object([a],one),object([points(3)],{}),object(i%3?[b]:[points(2),b],two)],{object:0,pathIndex:0,...pa},{object:2,pathIndex:i%3?0:1,...pb}];
  })),run,1e-7);
});
check('design layers',()=>{
  const row=(change={})=>({id:'default',name:'Default',color:'#176a9a',visible:true,output:true,settings:{},...change});
  const cases=[[],[row()],[row({name:'  A \u00a0'})],[row({name:'   '})],[row({name:'x'.repeat(81)})],[row({name:'é'.repeat(80)})],[row({name:'😀'.repeat(41)})],[row({color:'#12345'})],[row({color:'#12345g'})],[row({visible:1})],[row({output:'x'})],
    [row({settings:[]})],[row({settings:null})],[row({settings:{feed:3,width:9,mode:'laser',tabs:null,later:1},later:2})],[row(),row()],[row(),row({id:'a b'})],[row(),row({id:'b_-9'})],[row({id:'other'})],many(65,i=>row({id:i?`l${i}`:'default'})),{},null,[null]];
  same('design-layers.catalog',cases.map(c=>[c]),layers.catalog);
  const rows=[row({id:'a'}),row(),row({id:'b'})];
  same('design-layers.layerFor',['a','b','default','gone',undefined,null].map(designLayerId=>[{designLayerId},rows]),layers.layerFor);
  same('design-layers.capture',[[{feed:1,width:3,mode:'laser',tool_id:4,tabs:{count:3},paths:[]}],[{}]],layers.capture);
});
