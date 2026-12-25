'use strict';
const $=id=>document.getElementById(id), NS='http://www.w3.org/2000/svg';
const offline=location.protocol==='file:';
let webMode=false;
let objects=[], selected=-1, preview=null, previewProject=null, token='', latest={};
let previewEpoch=0;
let projectsOpened=0;  // what the server works out for one project is not added to the next
window.addEventListener('cnc-project-loaded',()=>{projectsOpened++;});
const fields=['stock_thickness','operation','tool_diameter','stepover','kerf','interval','hatch_angle','crosshatch','v_angle','v_resolution','knife_offset','knife_lead','dwell_units','protocol','width','height','mode','feed','power','depth','step','safe','plunge','passes','lead_in','lead_out','start_power','end_power','ramp_in','ramp_out','lead_shape','laser_pattern','laser_dash','laser_gap','laser_bridge_count','drill_peck','drill_point_angle','router_entry','entry_angle','entry_radius','pen_lift','pen_dwell','pen_up_power','pen_nib','pen_nib_angle','pen_tip'];
function message(text,error=false){$('message').textContent=text;$('message').className=error?'error':'';}
/* api.stops: how many stops the server had counted when it last answered. Whatever is sent carries it, so that the server can refuse
 * what was asked for before a stop and reaches it after. Something that asks the server first passes on the count from
 * when the operator asked. */
async function api(path,data,stops=api.stops){const tabProject=data?.project||data;const needsEntry=op=>op?.mode==='router'&&op.router_entry&&op.router_entry!=='plunge';if(!offline&&['generate','arm','run','rotary','tool-changes'].includes(path)&&(needsEntry(tabProject)||tabProject?.operations?.some(op=>needsEntry({...tabProject,...op})))&&!window.studioSession?.router_entries)throw Error('Restart Studio before posting ramp or helical entries with this editor.');const patterned=op=>op?.mode==='laser'&&(op.laser_pattern&&op.laser_pattern!=='continuous'||op.lead_shape&&op.lead_shape!=='straight'&&(op.lead_in||op.lead_out));if(!offline&&['generate','arm','run','rotary','tool-changes'].includes(path)&&(patterned(tabProject)||tabProject?.operations?.some(op=>patterned({...tabProject,...op})))&&!window.studioSession?.laser_patterns)throw Error('Restart Studio and reload before using laser cut patterns and curved leads.');const needsTabs=tabProject?.tabs||tabProject?.operations?.some(op=>op?.tabs);if(!offline&&needsTabs&&['generate','rotary','tool-changes'].includes(path)&&!window.studioSession?.holding_tabs)throw Error('Restart CNC Studio and reload to enable holding tabs; this server cannot preserve them.');if(path==='generate'&&!offline&&(data?.operation&&data.operation!=='line'||data?.operations||data?.path_powers)&&!window.studioSession?.advanced_cam)throw Error('Restart CNC Studio and reload to enable the new CAM operations');if(path==='generate'&&data?.path_depths&&!offline&&!window.studioSession?.depth_paths)throw Error('Restart CNC Studio and reload the editor to enable the new varying-depth CAM');if(offline){if(path==='simulate')return CNCOffline.simulate(data);if(path==='rotary')return CNCRotary.generate(data.project,data.options);if(path==='generate')return CNCOffline.generate(data);if(path==='session')return {token:'',offline:true,depth_paths:true};if(path==='profiles')return [{id:'offline',name:'Local file editor',width:750,height:400,firmware:'Offline design'}];if(path==='ports')return [];throw Error('This advanced design operation requires the app server; basic CAM and G-code work offline.');}
const packedStock=path==='simulate' && window.studioSession?.stock_wire_v1;
const body=packedStock?KerfKiteStockWire.encode(data):(data===undefined?undefined:JSON.stringify(data));
const r=await fetch('/api/'+path,{method:data===undefined?'GET':'POST',headers:{'Content-Type':packedStock?KerfKiteStockWire.mime:'application/json','X-Studio-Token':token,...(data===undefined||stops===undefined?{}:{'X-KerfKite-Stops':String(stops)})},body,
  // What the page asks all the time and is answered at once: without an end to the wait, one lost answer would leave the last status on show.
  ...(['status','arm/check'].includes(path)?{signal:AbortSignal.timeout(4000)}:{})});const result=await r.json();
// The next request is for the machine as it is after the stop, whether or not the controller took it.
if(path==='command'&&data?.action==='reset')await api('status').catch(()=>{});
if(path==='status'&&Number.isInteger(result.stops))api.stops=Math.max(result.stops,api.stops??0);
if(!r.ok)throw Error(result.error||'Request failed');return result;}
function task(fn){return async()=>{try{await fn();}catch(e){message(e.message,true);}};}
// An emptied field of another mode has its first value: it cannot be seen, and must not get in the way of a job that has no use for it.
function editorSettings(){const p={};for(const k of fields){const field=$(k);p[k]=['mode','protocol','operation','dwell_units','lead_shape','laser_pattern','router_entry','pen_lift'].includes(k)?field.value:isEmpty(field)&&unused(field)?fieldDefaults[k]:Number(field.value);}return p;}
const isEmpty=field=>field.type==='number'&&field.value==='',unused=field=>!!field.closest('.tool-panel [hidden]');  // a field of another mode is not in use
// The emptied fields, for undo and a saved project: they come back empty, and are asked for there too.
function emptiedSettings(){return Object.fromEntries(fields.filter(k=>isEmpty($(k))).map(k=>[k,'']));}
// An emptied field reads as 0, which is a setting of its own: no peck, no kerf, no pause. A job is made only of what was entered.
function requireEntered(ids=fields){
 for(const k of ids){
  const field=$(k);if(!isEmpty(field)||unused(field))continue;
  throw Error(`Enter a number for "${field.closest('label')?.firstChild.textContent.trim()||k}"`);
 }
}
function enteredSettings(){requireEntered();return editorSettings();}
function project(){const p=editorSettings();p.paths=objects.flatMap(o=>o.paths);if(p.mode==='laser'&&objects.some(o=>o.powers))p.path_powers=objects.flatMap(o=>o.paths.map((path,i)=>o.powers?.[i]?.map(v=>v*p.power)||path.map(()=>p.power)));if(p.mode==='router'&&objects.some(o=>o.depths))p.path_depths=objects.flatMap(o=>o.paths.map((path,i)=>o.depths?.[i]||path.map(()=>-p.depth)));return p;}
function machiningProject(){window.CNCSolidLinks?.requireCurrent();requireEntered();return project();}
/* Another panel's field that takes a setting's value until something else is typed there: run() sets it whenever the setting has
 * changed, by a project, undo, a preset or the tool library as well, which set the value without an event. */
const followed=[];
function follow(id,run){let last;const look=()=>{if($(id).value!==last){last=$(id).value;run();}};followed.push(look);look();}
function invalidate(){for(const look of followed)look();previewEpoch++;window.stockPreview=null;window.recordHistory?.();preview=null;previewProject=null;$('confirmed').checked=false;$('gcode').textContent='Generate a new preview after editing.';$('summary').textContent=`${objects.length} objects · preview needs generating`;$('playhead').replaceChildren();$('toolpaths').replaceChildren();window.render3D?.();cancelPhoneArm();}
function drawingPath(paths,height){
 return paths.map(path=>'M'+path.map(([x,y])=>`${x},${height-y}`).join(' L')).join(' ');
}
let objectFrame=0;
function repaintActiveObject(){
 if(objectFrame)return;
 objectFrame=requestAnimationFrame(()=>{
   objectFrame=0;
   const o=objects[selected],node=$('drawing').children[selected];
   if(!node||!o)return;
   node.setAttribute('d',drawingPath(o.paths,Number($('height').value)));
   renderSelection();
 });
}
function draw(){if(objectFrame){cancelAnimationFrame(objectFrame);objectFrame=0;}const w=Number($('width').value)||300,h=Number($('height').value)||180;$('canvas').setAttribute('viewBox',window.KerfKiteViews?.drawingBox(w,h) || `-12 -12 ${w+24} ${h+24}`);$('stock').setAttribute('width',w);$('stock').setAttribute('height',h);$('dimensions').textContent=`${w} × ${h} mm`;$('drawing').replaceChildren();$('objects').replaceChildren();objects.forEach((o,i)=>{const g=document.createElementNS(NS,'path');g.setAttribute('d',drawingPath(o.paths,h));g.setAttribute('fill','none');g.setAttribute('stroke',i===selected?'#c77829':'#176a9a');g.setAttribute('stroke-width',i===selected?'2.5':'1.5');g.dataset.object=i;g.style.pointerEvents='bounding-box';$('drawing').append(g);const b=document.createElement('button');b.className='object'+(i===selected?' selected':'');b.textContent=`${i+1}. ${o.output===false?'[OFF] ':''}${o.name}${o.operationSettings?' · '+o.operationSettings.operation:''}`;b.onclick=()=>{selected=i;draw();};$('objects').append(b);});renderSelection();}
function add(name,paths,properties={}){objects.push({designLayerId:window.CNCDesignLayers?.activeId?.()||'default',...properties,name,paths});selected=objects.length-1;invalidate();draw();}
function shape(){const a=['shapeX','shapeY','shapeW','shapeH'].map(k=>Number($(k).value));if(a.some(x=>!Number.isFinite(x))||a[2]<=0||a[3]<=0)throw Error('Enter a positive shape width and height');return a;}
function insertPrimitive(kind,x,y,w,h){
 if(kind==='rectangle')add('Rectangle',[[[x,y],[x+w,y],[x+w,y+h],[x,y+h],[x,y]]]);
 else if(kind==='ellipse')add('Ellipse',[Array.from({length:129},(_,i)=>[x+w/2+Math.cos(i*Math.PI/64)*w/2,y+h/2+Math.sin(i*Math.PI/64)*h/2])]);
 else if(kind==='line')add('Line',[[[x,y],[x+w,y+h]]]);
 else throw Error('Unknown shape');
}
for(const [id,kind] of [['rect','rectangle'],['ellipse','ellipse'],['line','line']])$(id).onclick=task(()=>insertPrimitive(kind,...shape()));
function bounds(paths){
 let x=Infinity,y=Infinity,right=-Infinity,top=-Infinity;
 for(const path of paths)for(const [px,py] of path){
   x=Math.min(x,px);y=Math.min(y,py);right=Math.max(right,px);top=Math.max(top,py);
 }
 return [x,y,right,top];
}
$('move').onclick=task(()=>{if(selected<0)throw Error('Select an object');const[x,y]=shape(),[bx,by]=bounds(objects[selected].paths);objects=CNCLayout.apply(objects,[{index:selected,dx:x-bx,dy:y-by}]);invalidate();draw();});
// A gear is drawn from its module, and depths are right only at the size they were worked out for: stretched, a relief is gouged.
// Lettering has depths too, but the same one everywhere unless it is tilted.
function hasDepthsForItsSize(o){const level=o.depths?.[0]?.[0];return !!o.surface||!!o.depths&&!(o.textOptions&&o.depths.every(path=>path.every(z=>z===level)));}
function checkResize(o){if(o.gear)throw Error('Change the selected gear module in Properties to resize it');if(hasDepthsForItsSize(o))throw Error('This object has depths for its size. Make it again at the size you want.');}
$('scale').onclick=task(()=>{if(selected<0)throw Error('Select an object');const[,,w,h]=shape(),o=objects[selected];checkResize(o);const[x,y,mx,my]=bounds(o.paths);o.paths=o.paths.map(p=>p.map(([px,py])=>[x+(px-x)*w/(mx-x||1),y+(py-y)*h/(my-y||1)]));invalidate();draw();});
$('remove').onclick=()=>{if(selected>=0)objects.splice(selected,1);selected=-1;invalidate();draw();};
function download(name,text,type='text/plain'){const u=URL.createObjectURL(new Blob([text],{type})),a=document.createElement('a');a.href=u;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(u),1000);}
$('saveProject').onclick=()=>download('design.cncstudio.json',JSON.stringify({format:'pi-cnc-studio/1',settings:project(),objects},null,2),'application/json');
let fileMode='svg';$('svgImport').onclick=()=>{fileMode='svg';$('file').accept='.svg';$('file').click();};$('loadProject').onclick=()=>{fileMode='project';$('file').accept='.json';$('file').click();};
// wanted() is asked once the server has looked at a project, which takes a while for a large one: false leaves the drawing as it is.
async function loadFile(file,kind,wanted=()=>true){if(!file)return;if(file.size>4000000)throw Error('File exceeds 4 MB');const text=await file.text();if(kind==='project'){const d=JSON.parse(text);if(d?.format!=='pi-cnc-studio/1'||!Array.isArray(d.objects)||d.objects.some(o=>!Array.isArray(o?.paths)||typeof o.name!=='string'))throw Error('Invalid project file');const own=d.settings??{};if(typeof own!=='object'||Array.isArray(own))throw Error('Invalid project settings');const settings={...fieldDefaults,...Object.fromEntries(Object.entries(own).filter(([,value])=>value!==null))};const ps=d.objects.flatMap(o=>o.paths);if(ps.length>3000||ps.flat().length>100000||ps.some(p=>!Array.isArray(p)||p.length<2||p.some(pt=>!Array.isArray(pt)||pt.length!==2||pt.some(n=>typeof n!=='number'||!Number.isFinite(n)||Math.abs(n)>2000))))throw Error('Invalid project geometry');for(const o of d.objects)for(const[key,lo,hi]of[['depths',-50,0],['powers',0,1]])if(o[key]!==undefined&&(!Array.isArray(o[key])||o[key].length!==o.paths.length||o[key].some((values,i)=>!Array.isArray(values)||values.length!==o.paths[i].length||values.some(v=>typeof v!=='number'||!Number.isFinite(v)||v<lo||v>hi))))throw Error('Invalid vertex '+key);const hasMachining=ps.length>0 && (!Array.isArray(settings.operations)||settings.operations.length>0);let camProblem='';if(!offline&&hasMachining)try{await api('generate',{...settings,paths:d.objects.flatMap(o=>o.paths),path_depths:settings.mode==='router'&&d.objects.some(o=>o.depths)?d.objects.flatMap(o=>o.paths.map((path,i)=>o.depths?.[i]||path.map(()=>-settings.depth))):undefined});}catch(e){
// The drawing is sound and is opened: a pocket without its closed contour, or a cutter too large for a shape, is
// for the operator to put right, and could not be from a file that will not open.
camProblem=e.message;}if(!wanted())return false;for(const k of fields)$(k).value=settings[k];objects=d.objects;selected=-1;modeUI();invalidate();draw();if(camProblem)message(`Project opened. Its machining settings need attention before a preview: ${camProblem}`,true);else message('Project opened');}else{importSVG(text,file.name);}}
$('file').onchange=task(async()=>{const file=$('file').files[0];$('file').value='';await loadFile(file,fileMode);});
function importSVG(text,name){
  const paths=KerfKiteSvg.parse(text,{box:shape(),physical:$('svgSizing').value==='physical',
    bed:[Number($('width').value),Number($('height').value)]});
  add(name,paths);
  message('SVG imported with '+paths.length+' separate '+(paths.length===1?'path':'paths')+'.');
}
// The first values of index.html. A project that does not name a setting gets these, not what the project open before it had.
const fieldDefaults={stock_thickness:10,operation:'line',tool_diameter:3.175,stepover:1,kerf:.1,interval:.2,hatch_angle:0,crosshatch:0,v_angle:60,v_resolution:.5,knife_offset:.25,knife_lead:1,dwell_units:'',protocol:'grbl',width:750,height:400,mode:'router',feed:600,power:1000,depth:1,step:.5,safe:5,plunge:100,passes:1,lead_in:0,lead_out:0,start_power:100,end_power:100,ramp_in:0,ramp_out:0,lead_shape:'straight',laser_pattern:'continuous',laser_dash:3,laser_gap:1,laser_bridge_count:4,drill_peck:0,drill_point_angle:118,router_entry:'plunge',entry_angle:3,entry_radius:1,pen_lift:'z',pen_dwell:.2,pen_up_power:0,pen_nib:0,pen_nib_angle:45,pen_tip:.4};
const laserFieldDefaults={lead_shape:'straight',laser_pattern:'continuous',laser_dash:3,laser_gap:1,laser_bridge_count:4};
function showLaserPattern(){
  const pattern=$('laser_pattern').value;
  $('laserDashLabel').hidden=pattern!=='perforate';
  $('laserBridgeLabel').hidden=pattern!=='bridges';
  $('laserGapLabel').hidden=pattern==='continuous';
  $('laserPatternHint').hidden=pattern==='continuous';
  $('laserPatternHint').textContent=pattern==='bridges'?'Equal beam-off gaps are centred around each closed contour. Check holes and neighbouring paths in the preview.':'Cut and beam-off lengths repeat from the start of each contour. Leads remain continuous.';
}
function showRouterEntry(){
  const entry=$('router_entry').value;
  $('routerEntryPanel').hidden=$('mode').value!=='router';
  $('entryAngleLabel').hidden=entry==='plunge';
  $('entryRadiusLabel').hidden=entry!=='helix';
  $('entryHint').hidden=entry==='plunge';
  $('entryHint').textContent=entry==='helix'?'Pocket only. Enter a centreline radius up to half the cutter diameter. Studio checks the spiral and the feed to each contour against pocket boundaries and islands.':'Use a flat end mill. Ramp over complete laps of each closed contour, then finish one lap at the pass depth.';
}
function modeUI(){showRouterEntry();showLaserPattern();$('drillPanel').hidden=$('mode').value!=='router';const laser=$('mode').value==='laser',pen=$('mode').value==='pen',servo=pen&&$('pen_lift').value==='servo';$('routerSettings').hidden=laser||servo;$('laserSettings').hidden=!laser;$('penSettings').hidden=!pen;$('penDwellLabel').hidden=$('penUpLabel').hidden=!servo;$('depthLabel').firstChild.textContent=pen?'Pen pressed below Z zero · mm':'Depth · mm';$('safeLabel').firstChild.textContent=pen?'Pen lift · mm':'Clearance Z · mm';$('powerLabel').firstChild.textContent=laser?'Laser S value':servo?'Pen-down S value':pen?'Spindle RPM · not used':'Spindle RPM';$('modeHint').textContent=laser?'Requires laser mode on the controller. S value must match your configured maximum; it is not a percentage.':servo?'The pen is lifted from the spindle or laser output and Z is not moved. Check which S values lift and lower the holder before putting a pen in.':pen?'The spindle stays off. Z zero is where the pen touches the paper; the depth is how far the spring is pressed.':'Z zero is the stock surface. Paths follow the cutter centre; this is not variable-depth V-carving.';}
for(const k of fields)$(k).oninput=()=>{modeUI();invalidate();draw();};
// What a job says of a relief that it cuts with another cutter than it was worked out for. One that would go below the relief is asked about before it is sent.
function cutterWarning(job){return (job?.cutter_warnings||[]).map(line=>' '+line).join('');}
function agreedCutter(job){if(!job?.cuts_too_deep)return {};if(!confirm(cutterWarning(job).trim()+'\n\nCut it with this cutter all the same?'))throw Error('Nothing was sent.'+cutterWarning(job));return {cutter_confirmed:true};}
async function generateDesignPreview(){invalidate();const epoch=previewEpoch,p=machiningProject();const r=await api('generate',p);if(epoch!==previewEpoch||JSON.stringify(p)!==JSON.stringify(machiningProject()))throw Error('Design changed during generation; preview again');preview=r;previewProject=JSON.stringify(p);$('gcode').textContent=r.lines.join('\n');$('summary').textContent=`${r.lines.length} lines · ${r.cut_length} mm cutting · ${r.cut_minutes} min cutting only. ${r.warnings.join(' ')}`;message((CNCProtocols.get(p.protocol).live_transport?'Preview ready. Confirm setup before running.':'Preview ready. Export G-code and load it in the selected controller software.')+cutterWarning(r),!!r.cuts_too_deep);renderToolpaths();scrub();window.render3D?.();}
$('preview').onclick=task(generateDesignPreview);
$('export').onclick=task(()=>{if(!preview||previewProject!==JSON.stringify(machiningProject()))throw Error('Generate a current preview first');download('engraving.nc',preview.lines.join('\n')+'\n');if(preview.cutter_warnings)message('Exported.'+cutterWarning(preview),!!preview.cuts_too_deep);});
function scrub(){if(!preview)return;const n=Math.max(1,Math.ceil(preview.segments.length*Number($('scrub').value)/100));const s=preview.segments[n-1],circle=document.createElementNS(NS,'circle');circle.setAttribute('cx',s[2]);circle.setAttribute('cy',Number($('height').value)-s[3]);circle.setAttribute('r','1.7');circle.setAttribute('fill','#c77829');$('playhead').replaceChildren(circle);}$('scrub').oninput=scrub;
// All of these ticks are the operator's word for the machine as it stands: another controller, a lost position or a job makes it
// untrue. The rotary panel's names its work zero as well.
function withdrawConfirmation(){for(const id of ['confirmed','setupProbeConfirmed','levelConfirmed'])if($(id))$(id).checked=false;window.KerfKiteRotary?.withdraw();}
function heard(status){const before=latest;latest=status;if(KerfKiteMachineStatus.withdrawn(before,latest))withdrawConfirmation();}
$('connect').onclick=task(async()=>{withdrawConfirmation();await api('connect',{port:$('port').value,protocol:$('protocol').value});message('Connection requested');});$('disconnect').onclick=task(()=>{withdrawConfirmation();return api('disconnect',{});});
// The tick is the operator's word for one job: it is taken with the press, whatever comes of it, so that a second press sends nothing.
let runInFlight=false;
$('run').onclick=task(async()=>{if(runInFlight)throw Error('The job is already being submitted.');if(!preview||previewProject!==JSON.stringify(machiningProject()))throw Error('Generate a current preview first');if(!$('confirmed').checked)throw Error('Confirm machine setup first');const p=machiningProject(),request={project:p,...reviewedRunOptions(p),...(window.KerfKiteLeveling?.runOptions()||{}),...agreedCutter(preview),confirmed:true};withdrawConfirmation();runInFlight=true;try{await api('run',request);}finally{runInFlight=false;}message('Job submitted; monitor the controller status');});
for(const b of document.querySelectorAll('[data-command]'))b.onclick=task(async()=>{const action=b.dataset.command;const question={home:'Home the machine? The axes will move to their switches.',zero:KerfKiteMachineStatus.zeroQuestion(latest),unlock:'Unlock the controller? Check first that the machine is clear and safe to move. Its position may have been lost: set work zero again, or home it.'}[action];if(question&&!confirm(question))return;await api('command',{action});});
for(const b of document.querySelectorAll('[data-jog]'))b.onclick=task(()=>{const[axis,sign]=b.dataset.jog.split(','),distance=Number($('jogDistance').value);if(!(distance>0))throw Error('Enter a jog distance above 0 mm. The button gives the direction.');return api('command',{action:'jog',axis,distance:Number(sign)*distance,feed:Number($('jogFeed').value)});});
$('demo').onclick=()=>{objects=[{name:'Workshop badge',paths:[[[30,30],[130,30],[130,90],[30,90],[30,30]],[[40,40],[120,40],[120,80],[40,80],[40,40]]]},{name:'Diamond',paths:[[[80,48],[105,60],[80,72],[55,60],[80,48]]]}];selected=0;invalidate();draw();};
/* What stands in the way stays beside the machine's controls. The message line says it once, when it changes, so
 * that the answers to what the operator does next can be read there. */
let shownError=null,shownNotices=0;
function showMachineNotice(){
  const {text,level}=KerfKiteMachineStatus.notice(latest),box=$('machineNotice');
  box.hidden=!text;box.textContent=text;box.className=level==='error'?'error':'';
  if(latest.error&&latest.error!==shownError&&!$('message').textContent.includes(latest.error))message(latest.error,true);  // an answer that names it says more
  shownError=latest.error||null;
  const notices=latest.notices||0;
  if(notices>shownNotices&&latest.notice)message(`The controller refused the command: ${latest.notice}`,true);
  shownNotices=notices;
}
function showMachineControls(){
  const can=KerfKiteMachineStatus.allowed(latest),live=CNCProtocols.get($('protocol').value).live_transport;
  $('position').textContent=KerfKiteMachineStatus.position(latest);
  $('run').disabled=!live||!can.run||latest.protocol!==$('protocol').value;
  for(const button of document.querySelectorAll('[data-command]'))button.disabled=!live||!can[button.dataset.command];
  for(const button of document.querySelectorAll('[data-jog]'))button.disabled=!live||!can.jog;
}
async function poll(){
  try {
    heard(await api('status'));
    $('state').textContent=(latest.simulated?'SIMULATOR · ':'')+(latest.state||'Disconnected')+' · '+(latest.protocol||'grbl');
    $('progress').value=latest.progress||0;
    $('log').textContent=(latest.log||[]).join('\n');
    showMachineControls();
    showMachineNotice();
    await checkPhoneArm();
  } catch(e) {
    // Where the machine is and what it does is not known now. A machine that was connected keeps Feed hold and Reset.
    latest={...latest,...KerfKiteMachineStatus.UNKNOWN};
    $('state').textContent='Server unavailable';
    showMachineControls();
    cancelPhoneArm();
  }
  setTimeout(poll,700);
}
window.studioReady=(async()=>{try{const session=await api('session');token=session.token;webMode=!!session.web_mode;window.studioSession=session;if(session.version){$('studioVersion').textContent=' / '+session.version;$('studioVersion').hidden=false;}const profiles=await api('profiles');for(const p of profiles){const o=document.createElement('option');o.value=p.id;o.textContent=p.name;$('profile').append(o);}$('profile').onchange=()=>{const p=profiles.find(p=>p.id===$('profile').value);$('width').value=p.width;$('height').value=p.height;$('profileHint').textContent=p.firmware+(session.hardware_enabled?' · physical ports enabled; commissioning required':' · simulator only; hardware commissioning pending')+(p.travel_conflict?' · '+p.travel_conflict:'');invalidate();draw();};$('profile').onchange();for(const p of (webMode?[]:await api('ports'))){const option=document.createElement('option');option.value=p.device;option.textContent=p.device+' · '+p.description;$('port').append(option);}draw();if(!offline&&!webMode)poll();else{ $('machinePanel').hidden=true;for(const id of ['connect','disconnect','port'])$(id).hidden=true;$('state').textContent=offline?'LOCAL FILE EDITOR':'HTTPS EDITOR · '+session.username;$('profileHint').textContent='Design and file preparation; machine inbox uploads do not start motion';}return session;}catch(e){message(e.message,true);throw e;}})();

function svgNode(tag,attrs){const n=document.createElementNS(NS,tag);for(const[k,v]of Object.entries(attrs))n.setAttribute(k,v);return n;}
function renderSelection(){const layer=$('selection');layer.replaceChildren();if(selected<0||!objects[selected])return;const[x,y,mx,my]=bounds(objects[selected].paths),h=Number($('height').value),matrix=$('canvas').getScreenCTM(),size=matrix?10/Math.abs(matrix.a):4;layer.append(svgNode('rect',{x,y:h-my,width:mx-x,height:my-y,class:'outline'}));for(const[handle,hx,hy,cursor]of[['sw',x,y,'nesw-resize'],['s',(x+mx)/2,y,'ns-resize'],['se',mx,y,'nwse-resize'],['e',mx,(y+my)/2,'ew-resize'],['ne',mx,my,'nesw-resize'],['n',(x+mx)/2,my,'ns-resize'],['nw',x,my,'nwse-resize'],['w',x,(y+my)/2,'ew-resize']]){const node=svgNode('rect',{x:hx-size/2,y:h-hy-size/2,width:size,height:size,class:'handle','data-handle':handle});node.style.cursor=cursor;layer.append(node);}}
function canvasPoint(event){const p=new DOMPoint(event.clientX,event.clientY).matrixTransform($('canvas').getScreenCTM().inverse());return[p.x,Number($('height').value)-p.y];}
let gesture=null;
$('canvas').addEventListener('pointerdown',e=>{
 if(e.button!==0||gesture)return;
 const handle=e.target.dataset.handle,index=e.target.dataset.object;
 if(!handle&&index===undefined){selected=-1;draw();return;}
 if(index!==undefined)selected=Number(index);
 const o=objects[selected];if(!o)return;
 if(handle)try{checkResize(o);}catch(error){message(error.message,true);return;}
 const placement=window.KerfPlacement,indices=!handle&&placement?placement.members(objects,selected):[selected];
 const box=placement?placement.extent(objects,indices):bounds(o.paths), start=canvasPoint(e);
 const candidates=placement&&$('placement-vertices').checked?placement.candidates(indices):[];
 const ctm=$('canvas').getScreenCTM();
 const anchor=placement?placement.nearest(start,o.paths.flat(),8/Math.max(.001,Math.hypot(ctm.a,ctm.b))):start;
 gesture={id:e.pointerId,start,anchor,original:o.paths,originals:objects.slice(),indices,box,candidates,handle,index:selected,moved:false};
 $('canvas').setPointerCapture(e.pointerId);draw();
 if(handle){
   gesture.handles=Array.from($('selection').querySelectorAll('rect.handle,circle'),node=>{
     const circle=node.localName==='circle';
     return {node,x:circle?node.cx.baseVal.value:node.x.baseVal.value+node.width.baseVal.value/2,
       y:circle?node.cy.baseVal.value:node.y.baseVal.value+node.height.baseVal.value/2};
   });
 }
 e.preventDefault();
});
$('canvas').addEventListener('pointermove',e=>{
 if(!gesture||e.pointerId!==gesture.id)return;
 const p=canvasPoint(e),g=gesture,[x,y,mx,my]=g.box,w=Number($('width').value),h=Number($('height').value);
 const snap=(point)=>window.KerfPlacement?.snap(point,g.candidates,e.altKey)||point;
 if(!g.moved&&Math.hypot(p[0]-g.start[0],p[1]-g.start[1])<1e-6)return;
 if(!g.moved){invalidate();g.moved=true;}
 if(!g.handle){
   const target=snap(p.map((v,i)=>g.anchor[i]+v-g.start[i]));
   g.dx=Math.max(-x,Math.min(w-mx,target[0]-g.anchor[0]));
   g.dy=Math.max(-y,Math.min(h-my,target[1]-g.anchor[1]));
   g.transform=`translate(${g.dx} ${-g.dy})`;
 }else{
   const [px,py]=snap(p);let nx=x,ny=y,nmx=mx,nmy=my;
   if(g.handle.includes('w'))nx=Math.max(0,Math.min(mx-.1,px));
   if(g.handle.includes('e'))nmx=Math.min(w,Math.max(x+.1,px));
   if(g.handle.includes('s'))ny=Math.max(0,Math.min(my-.1,py));
   if(g.handle.includes('n'))nmy=Math.min(h,Math.max(y+.1,py));
   g.sx=mx===x?1:(nmx-nx)/(mx-x);g.sy=my===y?1:(nmy-ny)/(my-y);
   g.tx=mx===x?0:nx-x*g.sx;g.ty=my===y?0:ny-y*g.sy;
   g.transform=`matrix(${g.sx} 0 0 ${g.sy} ${g.tx} ${h*(1-g.sy)-g.ty})`;
 }
 // Keep the original vertices and group metadata until release. A drag frame
 // touches only the selected SVG paths and overlay, regardless of drawing size.
 if(!g.frame)g.frame=requestAnimationFrame(()=>{
   g.frame=0;
   if(gesture!==g)return;
   for(const index of g.indices)$('drawing').children[index]?.setAttribute('transform',g.transform);
   $('selection').setAttribute('transform',g.transform);
   if(g.handle)for(const {node,x,y} of g.handles){
     // The overlay follows the scaled geometry, while handles retain their screen size.
     node.setAttribute('transform',`translate(${x} ${y}) scale(${1/g.sx} ${1/g.sy}) translate(${-x} ${-y})`);
   }
 });
 e.preventDefault();
});
function endGesture(cancel=false){
 if(!gesture)return;const g=gesture;gesture=null;
 if(g.frame)cancelAnimationFrame(g.frame);
 $('selection').removeAttribute('transform');
 if($('canvas').hasPointerCapture(g.id))$('canvas').releasePointerCapture(g.id);
 if(!cancel&&g.moved&&objects.length===g.originals.length&&g.indices.every(i=>objects[i]===g.originals[i])){
   if(g.handle){
     const paths=g.original.map(path=>path.map(([x,y])=>[x*g.sx+g.tx,y*g.sy+g.ty]));
     objects[g.index]={...objects[g.index],paths};
   }else objects=CNCLayout.apply(objects,g.indices.map(index=>({index,dx:g.dx,dy:g.dy})));
   const[x,y,mx,my]=bounds(objects[g.index].paths);
   for(const[id,value]of [['shapeX',x],['shapeY',y],['shapeW',mx-x],['shapeH',my-y]])$(id).value=value.toFixed(2);
   invalidate();
 }
 draw();
}
$('canvas').addEventListener('pointerup',e=>{if(e.pointerId===gesture?.id)endGesture();});
for(const type of ['pointercancel','lostpointercapture'])$('canvas').addEventListener(type,e=>{if(e.pointerId===gesture?.id)endGesture(true);});
window.addEventListener('keydown',e=>{if(e.key==='Escape')endGesture(true);});
window.addEventListener('blur',()=>endGesture(true));window.addEventListener('resize',renderSelection);
for(const id of ['rect','ellipse','line','polygon','gear'])$(id).addEventListener('dragstart',e=>{e.dataTransfer.setData('application/x-cnc-shape',id);e.dataTransfer.effectAllowed='copy';});
const bed=document.querySelector('.bed');bed.addEventListener('dragover',e=>{e.preventDefault();bed.classList.add('drop-target');e.dataTransfer.dropEffect='copy';});bed.addEventListener('dragleave',e=>{if(!bed.contains(e.relatedTarget))bed.classList.remove('drop-target');});bed.addEventListener('drop',async e=>{e.preventDefault();bed.classList.remove('drop-target');try{const id=e.dataTransfer.getData('application/x-cnc-shape');if(['rect','ellipse','line','polygon','gear'].includes(id)){const[x,y]=canvasPoint(e);$('shapeX').value=Math.max(0,Math.min(Number($('width').value)-Number($(id==='gear'?'gearDiameter':'shapeW').value),x)).toFixed(2);$('shapeY').value=Math.max(0,Math.min(Number($('height').value)-Number($(id==='gear'?'gearDiameter':'shapeH').value),y)).toFixed(2);$(id).click();}else{const files=[...e.dataTransfer.files];if(files.length!==1)throw Error('Drop one SVG or project file at a time');const file=files[0];if(window.CNCInterchange?.recognises(file)){await CNCInterchange.open(file);return;}if(!/\.(svg|json)$/i.test(file.name))throw Error('Drop an SVG or .cncstudio.json project');await loadFile(file,/\.json$/i.test(file.name)?'project':'svg');}}catch(error){message(error.message,true);}});
function renderToolpaths(){const layer=$('toolpaths');layer.replaceChildren();if(!preview)return;const h=Number($('height').value);if(preview.drill_holes){for(const [x,y,diameter] of preview.drill_holes)layer.append(svgNode('circle',{cx:x,cy:h-y,r:diameter/2,fill:'none',stroke:'#116d80','stroke-width':2,'vector-effect':'non-scaling-stroke'}));}const groups=new Map();for(const s of preview.segments){if(preview.mode==='laser'&&s[5]===0)continue;const ratio=s[5]===null?1:s[5]/Number($('power').value),bin=Math.max(0,Math.min(10,Math.round(ratio*10)));groups.set(bin,(groups.get(bin)||'')+`M${s[0]},${h-s[1]}L${s[2]},${h-s[3]} `);}for(const[bin,d]of groups){layer.append(svgNode('path',{d,fill:'none',stroke:`hsl(${210-bin*16} 75% 45%)`,'stroke-width':6,'stroke-opacity':.55,'vector-effect':'non-scaling-stroke'}));}}
// Only this live document receives the handle for the preview that it armed.
let phoneArm=null, armInFlight=false, pageGeneration=0;
const disarms=new Set(), sendingDisarms=new Set();
const armNotice=document.createElement('p');
armNotice.className='hint';
armNotice.setAttribute('role','status');
$('armPhone').after(armNotice);

function setArmNotice(text,error=false){
  armNotice.textContent=text;
  if(error)message(text,true);
}
async function sendDisarm(id){
  if(sendingDisarms.has(id))return;
  sendingDisarms.add(id);
  try {
    await api('disarm',{arm_id:id});
    disarms.delete(id);
    if(!phoneArm&&!disarms.size)setArmNotice('Phone Start is disarmed.');
  } catch(error) {
    if(!phoneArm)setArmNotice('Preview invalidated. Waiting to confirm disarm with the workstation server.',true);
  } finally {
    sendingDisarms.delete(id);
  }
}
function cancelPhoneArm(){
  if(!phoneArm)return;
  const id=phoneArm.id;
  phoneArm=null;
  disarms.add(id);
  setArmNotice('Preview invalidated. Confirming disarm…');
  void sendDisarm(id);
}
function reviewedRunOptions(project){
  if(!preview?.rotary)return {};
  if(!window.KerfKiteRotary)throw Error('Reload the rotary editor and generate a new wrapped preview.');
  return KerfKiteRotary.request(project,preview);
}
function sameArmedPreview(arm, checkDocument=true){
  return phoneArm===arm && arm.generation===pageGeneration && preview===arm.preview && previewProject===arm.document
    && (!checkDocument||JSON.stringify(machiningProject())===arm.document && (!preview.rotary||KerfKiteRotary.current(machiningProject(),preview)));
}
async function checkPhoneArm(){
  for(const id of disarms)void sendDisarm(id);
  const arm=phoneArm;
  if(!arm)return;
  try {
    if(!sameArmedPreview(arm,false)){cancelPhoneArm();return;}
    const result=await api('arm/check',{arm_id:arm.id});
    if(phoneArm!==arm)return;
    if(!result.armed){
      phoneArm=null;
      setArmNotice('This preview is no longer armed. Check controller status before arming again.');
      return;
    }
    if(result.challenge){
      if(!sameArmedPreview(arm)){cancelPhoneArm();return;}
      setArmNotice('Phone Start requested. Confirming the current preview…');
      await api('arm/confirm',{arm_id:arm.id,challenge:result.challenge});
      if(phoneArm===arm)setArmNotice('Preview confirmed for this Start request. Check controller status.');
    }
  } catch(error) {
    if(phoneArm===arm){cancelPhoneArm();setArmNotice('Phone Start confirmation failed. Check controller status and rearm the preview.',true);}
  }
}
window.addEventListener('pagehide',()=>{
  pageGeneration++;
  if(!phoneArm)return;
  const id=phoneArm.id;
  phoneArm=null;
  fetch('/api/disarm',{method:'POST',keepalive:true,
    headers:{'Content-Type':'application/json','X-Studio-Token':token},body:JSON.stringify({arm_id:id})}).catch(()=>{});
});
$('armPhone').onclick=task(async()=>{
  if(!window.studioSession?.phone_arm_challenge)throw Error('Update the workstation server and reload this editor before arming phone Start.');
  if(armInFlight)throw Error('An arm request is already in progress.');
  if(!preview||previewProject!==JSON.stringify(machiningProject()))throw Error('Generate a current preview first');
  if(!$('confirmed').checked)throw Error('Confirm setup first');
  window.KerfKiteLeveling?.requireWorkstationStart();
  const project=machiningProject(),snapshot=preview,document=previewProject,generation=pageGeneration,cutter=agreedCutter(preview);
  armInFlight=true;
  cancelPhoneArm();
  try {
    const result=await api('arm',{project,...reviewedRunOptions(project),...cutter,confirmed:true,phone_arm_challenge:true});
    if(typeof result.arm_id!=='string'||!result.arm_id)throw Error('The server did not supply an arm handle. Update the server before using phone Start.');
    phoneArm={id:result.arm_id,preview:snapshot,document,generation};
    if(!sameArmedPreview(phoneArm)){
      cancelPhoneArm();
      throw Error('Design changed. Generate and arm a fresh preview.');
    }
    withdrawConfirmation();
    setArmNotice('Preview armed. Keep this workstation tab open and connected for phone Start.');
    message(armNotice.textContent);
  } finally {armInFlight=false;}
});

function checkInBed(paths){const[x,y,mx,my]=bounds(paths);if(x<0||y<0||mx>Number($('width').value)||my>Number($('height').value))throw Error('Shape exceeds the work area; reduce its size or change X/Y');}
function addGenerated(name,paths,properties){checkInBed(paths);add(name,paths,properties);}
$('polygon').onclick=task(()=>{const[x,y,width,height]=shape(),sides=Number($('polygonSides').value),options={x,y,width,height,sides,bore:Number($('polygonBore').value),rotation:Number($('shapeRotation').value)};addGenerated(`${sides}-sided polygon`,CNCShapes.polygon(options),{polygon:options});});
function gearOptions(){return {x:$('shapeX').value,y:$('shapeY').value,teeth:$('gearTeeth').value,module:$('gearModule').value,pressureAngle:$('gearPressure').value,backlash:$('gearBacklash').value,bore:$('gearBore').value,rotation:$('shapeRotation').value};}
function gearSize(){const m=Number($('gearModule').value),z=Number($('gearTeeth').value);$('gearDiameter').value=(m*(z+2)).toFixed(3);}
for(const id of ['gearTeeth','gearModule'])$(id).addEventListener('input',gearSize);gearSize();
$('gear').onclick=task(()=>{const options=gearOptions();addGenerated(`Involute gear · ${options.teeth} teeth`,CNCShapes.gear(options),{gear:options});message('Involute gear added. Use matching module and pressure angle for the mating gear. Cutting requires cutter/kerf compensation in CAM.');});
