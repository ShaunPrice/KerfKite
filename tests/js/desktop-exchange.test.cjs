// Project files between the two editors: what either writes, the other opens as the same drawing and the same job. The
// projects are as varied as a workshop's: every head and controller, layers and objects with settings of their own,
// tabs, tools, reliefs, laser power by the point, the cut order and a rotary set-up.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),path=require('path');
const {ask,near,skip}=require('./desktop-functions.cjs'),{Page}=require('./web-page.cjs');
const root=path.join(__dirname,'..','..'),clone=value=>JSON.parse(JSON.stringify(value));
let seed=20261224;
const random=()=>{seed=seed+0x6D2B79F5|0;let t=Math.imul(seed^seed>>>15,1|seed);t=t+Math.imul(t^t>>>7,61|t)^t;return((t^t>>>14)>>>0)/4294967296;};
const pick=list=>list[Math.floor(random()*list.length)],whole=(a,b)=>a+Math.floor(random()*(b-a+1)),chance=p=>random()<p,places=(v,n)=>Number(v.toFixed(n));
const box=(x,y,w,h)=>[[x,y],[x+w,y],[x+w,y+h],[x,y+h],[x,y]];

function cam(mode){return {
  operation:pick({router:['line','outside','inside','pocket','vcarve','drill'],laser:['line','inside','outside','fill'],pen:['line','fill'],knife:['line']}[mode]),tool_diameter:pick([1,3.175,4]),stepover:pick([.5,1]),kerf:pick([0,.1]),interval:pick([.5,1]),
  hatch_angle:pick([0,30]),crosshatch:pick([0,1]),v_angle:pick([60,90]),v_resolution:pick([.5,1]),v_start_depth:pick([0,.5]),knife_offset:pick([.25,.4]),knife_lead:pick([.5,1]),feed:whole(100,4000)+pick([0,.5]),power:whole(10,1000),depth:pick([.5,2,9.999]),step:pick([.5,2]),
  safe:pick([2,5]),plunge:whole(60,400),passes:whole(1,3),drill_peck:pick([0,.5]),drill_point_angle:pick([118,135]),router_entry:pick(['plunge','ramp','helix']),entry_angle:pick([3,8]),entry_radius:pick([.5,1]),laser_pattern:pick(['continuous','perforate','bridges']),laser_dash:pick([2,5]),
  laser_gap:pick([.5,1]),laser_bridge_count:whole(2,6),lead_shape:pick(['straight','arc-left','arc-right']),lead_in:pick([0,2]),lead_out:pick([0,1.5]),ramp_in:pick([0,3]),ramp_out:pick([0,2]),start_power:pick([100,40]),end_power:pick([100,30]),pen_lift:pick(['z','servo']),pen_nib:pick([0,1.2]),
  pen_nib_angle:pick([0,45]),pen_up_power:pick([0,200]),pen_dwell:pick([.2,.35]),pen_tip:pick([.4,.6])};}
const some=(values,p)=>Object.fromEntries(Object.entries(values).filter(()=>chance(p)));
function project(base){
  const mode=pick(['router','router','laser','knife','pen']),settings={...base,...cam(mode),mode,protocol:pick(['grbl','xpro-v5','marlin','fluidnc','grblhal','linuxcnc','mach3','uccnc','mach4']),dwell_units:pick(['seconds','milliseconds','']),width:pick([300,260.5]),height:200,stock_thickness:pick([4,10,3.5])};
  const layers=chance(.6)&&[{id:'default',name:'Default',color:'#176a9a',visible:true,output:chance(.9),settings:chance(.4)?some(cam(mode),.2):{}},{id:'cut',name:'Cut · 2',color:'#aa0000',visible:chance(.8),output:chance(.85),settings:some(cam(mode),.2)}];
  if(layers&&chance(.5))layers.reverse();
  const objects=Array.from({length:whole(1,5)},(_,i)=>{
    const x=whole(4,20)*10+places(random(),4),y=whole(3,12)*10,size=whole(3,5)*8,paths=[box(x,y,size,places(size*.75,3)),...(chance(.4)?[box(x+4,y+4,size/3,size/4)]:[])],o={name:`Part ${i} “é”`,paths};
    if(layers&&chance(.7))o.designLayerId=pick(['cut','default']);
    if(chance(.15))o.output=chance(.3);
    if(chance(.5))o.operationSettings={...some(cam(mode),.3),...(chance(.4)?{tool_id:whole(1,9),tool_name:'Cutter',tool_shape:pick(['flat','ball','v'])}:{}),...(chance(.3)?{tabs:pick([{width:4,height:1,count:3},{width:3,height:1.5,positions:[.1,.4]},null])}:{}),...(chance(.1)?{mode:pick(['router','laser'])}:{})};
    if(chance(.3))o.powers=paths.map(p=>p.map(()=>places(random(),4)));
    if(chance(.3)){o.depths=paths.map(p=>p.map(()=>-places(random()*2,3)));if(chance(.5))o.surface={kind:'relief',tool:pick(['ball','flat'])};if(chance(.4))Object.assign(o.surface??={},{tool_shape:pick(['ball','flat',null]),tool_diameter:pick([3,3.175,6,'3'])});else if(chance(.4))o.reliefCutter=pick([{diameter:6,shape:'flat'},{diameter:3},5,null]);}
    if(chance(.2))o.reliefSource={name:'a.stl',kept:[1,{b:null}]};
    return o;
  });
  return {format:'pi-cnc-studio/1',settings,objects,metadata:{name:'Tray',notes:'Müller, 3½'},extras:{...(layers?{designLayers:layers}:{}),...(chance(.4)?{laserOrder:{enabled:true,nearest:chance(.8),inside:chance(.8),dedupe:chance(.5)}}:{}),
    ...(chance(.5)?{rotary:{diameter:pick([50,63.661977]),wrap_axis:pick(['Y','X']),angle_offset:pick([0,33.3]),direction:pick([1,-1]),postprocessor:'grblhal',output_axis:'A',feed_reference:'cut'}}:{}),somebody:{else:[1.5,'x']}}};
}
test('a project goes from either editor to the other and back with nothing lost, and is the same job in both',{skip},async()=>{
  const page=new Page();await page.get('studioReady');
  // The web editor's file, by its own function.
  const written=fs.readFileSync(path.join(root,'studio','static','projects.js'),'utf8').match(/^ function documentData\(\)\{.*\}$/m)[0];
  page.get(`const FORMAT='pi-cnc-studio/1',clone=v=>JSON.parse(JSON.stringify(v));let metadata={name:'Tray',notes:'Müller, 3½'};const name=()=>metadata.name;${written}`);
  const base=page.json('editorSettings()'),given=Array.from({length:160},()=>project(base));
  const web=p=>{page.open(p);return {file:page.json('documentData()'),job:page.json('project()')};};
  const from=given.map(web),saved=ask(given.map(p=>['document.saved',[p]])).map((a,i)=>{assert.ok(a.value,`${i}: ${a.error}`);return a.value;});
  saved.forEach((file,i)=>{
    near(file.objects,given[i].objects,1e-12,`${i} objects`);near(file.extras,given[i].extras,1e-12,`${i} extras`);near(file.metadata,given[i].metadata,0,`${i} metadata`);
    near(from[i].file.objects,given[i].objects,1e-12,`${i} the web editor's objects`);near(from[i].file.extras,given[i].extras,1e-12,`${i} the web editor's extras`);
    near(web(file).job,from[i].job,1e-12,`${i} the desktop editor's file in the web editor`);
  });
  ask(from.flatMap(({file})=>[['machining.request',[file]],['document.saved',[file]]])).forEach((a,k)=>{
    const i=k>>1;assert.ok(a.value,`${i}: ${a.error}`);
    if(k%2)near(a.value.objects,given[i].objects,1e-12,`${i} back again`);
    else near(a.value.request,from[i].job,1e-12,`${i} the web editor's file in the desktop editor`);
  });
});
