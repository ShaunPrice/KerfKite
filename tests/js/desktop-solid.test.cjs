// The desktop editor's 3D CAD calculations against the web editor's modules: each module runs here with a stand-in for
// the page, worked by its own buttons and fields, and the desktop's answer to the same steps has to be the same.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),path=require('path'),vm=require('vm');
const {ask,near,same,skip}=require('./desktop-functions.cjs');
const source=name=>fs.readFileSync(path.join(__dirname,'../../studio/static',name),'utf8');
const plain=value=>value===undefined?null:JSON.parse(JSON.stringify(value));

function random(seed){
  let a=seed>>>0;
  const next=()=>{a=(a+0x6D2B79F5)|0;let t=Math.imul(a^(a>>>15),1|a);t=(t+Math.imul(t^(t>>>7),61|t))^t;return((t^(t>>>14))>>>0)/4294967296;};
  const whole=n=>Math.floor(next()*n);
  return {next,whole,of:list=>list[whole(list.length)],between:(a,b,d=3)=>Number((a+(b-a)*next()).toFixed(d))};
}

// ---- a page with nothing on it: elements are made when they are first asked for
class Option{constructor(text='',value=text){this.text=this.textContent=String(text);this.value=String(value);}}
class Element{
  constructor(tag=''){Object.assign(this,{tag,children:[],options:[],dataset:{},style:{},hidden:false,disabled:false,checked:false,own:'',at:0,found:{},classList:{add(){},toggle(){},contains:()=>false}});}
  get value(){return this.options.length?this.options[this.at]?.value??'':this.own;}
  set value(v){v=String(v);if(this.options.length)this.at=this.options.findIndex(o=>o.value===v);this.own=v;}
  get valueAsNumber(){return this.value===''?NaN:Number(this.value);}
  get validity(){return {valid:true};}
  get selectedIndex(){return this.at;}
  set selectedIndex(i){this.at=i;}
  add(option){this.options.push(option);}
  append(...more){this.children.push(...more);}
  replaceChildren(...more){this.children=more;if(!more.length||more[0] instanceof Option){this.options=more;this.at=0;}}
  querySelector(key){return this.found[key]??=new Element();}
  querySelectorAll(){return [];}
  getContext(){return new Proxy({},{get:()=>()=>{},set:()=>true});}
  getBoundingClientRect(){return {width:0,height:0};}
  setAttribute(key,value){this[key]=value;}
  addEventListener(type,run){this['on'+type]??=run;}
  getScreenCTM(){return {inverse(){return {};}};}
  setPointerCapture(){} before(){} after(){} focus(){} remove(){} close(){this.open=false;} showModal(){this.open=true;} click(){return this.onclick?.();}
}
function page(more={}){
  const byId={},timers=[],listeners={};
  const context={Option,console,structuredClone,TextEncoder,Uint8Array,Map,Set,Blob,offline:false,
    $:id=>byId[id]??=new Element(),
    document:{getElementById:id=>byId[id]??=new Element(),createElement:tag=>new Element(tag),createElementNS:(_,tag)=>new Element(tag),createDocumentFragment:()=>new Element(),
      createTextNode:text=>text,querySelector:()=>new Element(),querySelectorAll:()=>[],body:new Element(),addEventListener(){}},
    setTimeout:run=>timers.push(run),clearTimeout:id=>{if(id)timers[id-1]=null;},
    ResizeObserver:class{observe(){}},Event:class{constructor(type){this.type=type;}},CustomEvent:class{constructor(type){this.type=type;}},
    DOMPoint:class{constructor(x,y){this.x=x;this.y=y;}matrixTransform(){return this;}},
    addEventListener:(type,run)=>(listeners[type]??=[]).push(run),dispatchEvent:()=>true,confirm:()=>true,...more};
  context.window=context;
  // Runs what the page put off, and waits for what that started.
  context.settle=async()=>{for(let i=0;i<30;i++){await new Promise(setImmediate);for(const [k,run] of timers.entries())if(run){timers[k]=null;await run();}}};
  context.fire=type=>(listeners[type]||[]).forEach(run=>run({type}));
  return vm.createContext(context);
}
const run=(context,text,name)=>vm.runInContext(text,context,{filename:name});
const route=(name,data)=>{const [answer]=ask([[name,[plain(data)]]]);if(answer.error)throw Error(answer.error);return answer.value;};

test('numbers and fields read and write as the web editor does',{skip},()=>{
  const r=random(7),numbers=[0,-0,1,-1,.1,1e-7,1.5e-7,123456789012,1e21,1.25e22,0.015625,2.5,-0.015625,1/3,100,1e-6,5e-324,-49.99999];
  for(let i=0;i<300;i++)numbers.push((r.next()-.5)*10**(r.whole(30)-12));
  same('solid-values.text',numbers.map(n=>[n]),n=>String(n));
  same('solid-values.fixed',numbers.filter(n=>Math.abs(n)<1e9).flatMap(n=>[2,4,5,6,8].map(d=>[n,d])),(n,d)=>Number(n.toFixed(d)),0);
  const numeric=/^[+-]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/;
  same('solid-values.typed',['1','+2.','.5','-.5e2','1e','a','width / 2',' 12 ','1.2.3','','-','0x10','1e-3'].map(t=>[t]),t=>numeric.test(t.trim())?Number(t):t.trim());
  same('solid-values.base64',['','a','ab','abc','abcd','STEP; file'].map(t=>[t]),t=>Buffer.from(t).toString('base64'));
});

test('new features and pasted scripts take the web editor\'s names and first values',{skip},()=>{
  const text=source('solid-cad.js'),from=text.indexOf('function makeFeature'),make=text.slice(from,text.indexOf("$('solid-add').onclick",from));
  const makeFeature=(kind,features)=>{const context=vm.createContext({model:{features}});return vm.runInContext(make+`makeFeature(${JSON.stringify(kind)})`,context);};
  const cases=[];
  for(const kind of ['box','cylinder','sphere','extrude','revolve','loft'])for(const taken of [[],[1],[1,2,4],[2]])cases.push([kind,taken.map(n=>({id:kind+n,kind}))]);
  same('solid-cad.makeFeature',cases,makeFeature);
});

const orders=(r,n)=>{
  let order=Array.from({length:n},(_,i)=>i);
  if(r.next()<.5)order.splice(r.whole(n),1);
  if(r.next()<.5)order.splice(r.whole(order.length+1),0,null);
  if(r.next()<.2)order=[null,...order.slice(1,1+Math.max(2,r.whole(n)))];
  return order;
};
const relationsFor=(r,n,count)=>Array.from({length:count},()=>{
  const kind=r.of(['fixed','distance','parallel','perpendicular','equal','angle']),a=r.whole(n),b=(a+1+r.whole(n-1))%n;
  return kind==='fixed'?{kind,point:a,value:[1,2]}:kind==='distance'?{kind,points:[a,b],value:'w'}:{kind,edges:[a,b],...(kind==='angle'?{value:90}:{})};
});

test('relations and curves follow their points, or refuse',{skip},()=>{
  const context=page();run(context,source('solid-sketch.js'),'solid-sketch.js');
  const r=random(11),relations=[],curves=[],features=[];
  for(let i=0;i<400;i++){
    const n=3+r.whole(6),order=orders(r,n);
    relations.push([relationsFor(r,n,r.whole(3)),n,order]);
    curves.push([Array.from({length:n},(_,k)=>r.next()<.3?{controls:[[k,1],['a',2]]}:null),order,r.next()<.4]);
    features.push([{kind:'extrude',points:Array.from({length:n},(_,k)=>[k,'p'+k]),fillets:Array.from({length:n},(_,k)=>k),constraints:relations.at(-1)[0],
      ...(r.next()<.5?{curves:curves.at(-1)[0]}:{})},r.whole(n)]);
  }
  same('solid-sketch.remapSketchRelations',relations,(...a)=>context.remapSketchRelations(...a));
  same('solid-sketch.remapSketchCurves',curves,(...a)=>context.remapSketchCurves(...a));
  const change=(f,indices,then)=>{
    const c=f.curves&&context.remapSketchCurves(f.curves,indices),k=context.remapSketchRelations(f.constraints||[],f.points.length,indices);
    then(f);if(f.constraints)f.constraints=k;if(c)f.curves=c;return f;
  };
  same('solid-cad.removePoint',features.filter(([f])=>f.points.length>3),(f,i)=>change(f,f.points.map((_,k)=>k).filter(k=>k!==i),f=>{f.points.splice(i,1);f.fillets.splice(i,1);}));
  same('solid-cad.addPoint',features.map(([f])=>[f]),f=>change(f,[...f.points.map((_,k)=>k),null],f=>{f.points.push([0,10]);f.fillets.push(0);}));
});

// One session of the web editor's sketch dialog. Its state and scale are read from inside it.
async function webSketch(feature,parameters,steps){
  const context=page({api:async(_,data)=>route('solid-sketch.points',data)});
  run(context,source('corner-geometry.js'),'corner-geometry.js');
  const text=source('solid-sketch.js').replace('fit();return completion;',
    'fit();window.inside={get:get,screen:p=>screen(p),surface,state:()=>({points:values,fillets,curves,parameters,constraints,coords,handles:handleCoords}),select(i){active=i;draw();}};return completion;');
  assert.ok(text.includes('window.inside'));
  // The fields of the dialog have their first values from its HTML.
  const create=context.document.createElement;
  context.document.createElement=tag=>{const made=create(tag);if(tag==='dialog')for(const [k,v] of [['step','1'],['retain','0'],['relation-kind','fixed']])made.querySelector(`[data-${k}]`).value=v;return made;};
  run(context,text,'solid-sketch.js');
  context.editSolidSketch({feature:structuredClone(feature),parameters:structuredClone(parameters)});
  await context.settle();
  const {get,surface,state,select,screen}=context.inside,said=[],status=get('status');
  const say=()=>said.push(`${status.textContent||''} | ${get('dof').textContent} | ${get('position').textContent}`);
  said.push(status.textContent||'');
  const pointer=(target,at)=>({button:0,pointerId:1,target:{dataset:target},clientX:screen(at)[0],clientY:screen(at)[1]});
  for(const [action,...a] of steps){
    status.textContent='';
    const active=state().coords.length?Number(get('vertex').value):-1;
    if(action==='select')select(a[0]);
    else if(action==='insert'){get('step').value=a[1];get('snap').checked=a[2];surface.onpointerdown(pointer({},a[0]));get('step').value=1;}
    else if(action==='drag'||action==='handle'){
      get('snap').checked=false;
      if(action==='handle'&&!state().curves[active]){say();continue;}
      const to=action==='drag'?a[0]:a[1],from=[to[0]+50,to[1]];  // far enough away to be a drag
      surface.onpointerdown(pointer(action==='drag'?{index:String(active)}:{handle:String(a[0])},from));
      surface.onpointermove(pointer({},to));surface.onlostpointercapture();
    }
    else if(action==='link'){get('axis').value=a[0];get('link').value=a[1];get('assign').onclick();}
    else if(action==='release'){get('axis').value=a[0];if(typeof state().points[active][a[0]]==='string'&&Number.isNaN(Number(state().points[active][a[0]])))get('release').onclick();}
    else if(action==='align')get(a[0]?'horizontal':'vertical').onclick();
    else if(action==='remove'||action==='straighten'||action==='sharpen')get({remove:'remove',straighten:'straight',sharpen:'unround'}[action]).onclick();
    else if(action==='fillet'){get('radius').value=a[0];await get('round').onclick();}
    else if(action==='curve'){
      const fields=get('control-fields').children.map(label=>label.children[0]);
      a[0].forEach((v,i)=>{fields[i].value=v;});get('tangent-start').checked=a[1];get('tangent-end').checked=a[2];
      await get('save-curve').onclick();
    }
    else if(action==='trim'){
      if(state().coords.length<4){say();continue;}
      get('trim').onclick();get('first').value=a[0];get('second').value=a[1];get('retain').value=a[2]?1:0;status.textContent='';get('cut').onclick();
      const told=status.textContent;if(get('trim')['aria-expanded']==='true'){get('quit').onclick();status.textContent=told;}
    }
    else if(action==='relation'){
      const [what,at,kind,i,j,value,y]=a;
      if(what!=='add'&&!state().constraints.length){say();continue;}
      get('rel-list').selectedIndex=at;get('relation-kind').value=kind;get('ref-a').value=i;get('ref-b').value=j;get('val').value=value;get('fixed-y').value=y;
      await get({add:'add-rel',replace:'change-rel',remove:'remove-rel'}[what]).onclick();
    }
    await context.settle();say();
  }
  const {coords,...rest}=state();
  return plain({...rest,coords,said});
}

test('a sketch edited step by step comes out the same, with the same words',{skip},async()=>{
  const r=random(23),cases=[];
  for(let n=0;n<70;n++){
    const parameters={w:30,h:'w / 2',tiny:.5},corners=[[0,0],[r.between(20,40,1),0],[r.between(20,40,1),r.between(15,30,1)],[0,r.between(15,30,1)]];
    if(n%3===0)[corners[1],corners[2]]=[corners[2],corners[1]];
    if(n%4===0)corners[1][0]='w';
    const feature={kind:n%5===0?'revolve':'extrude',points:corners},steps=[];
    let count=4,relations=0;
    for(let k=0;k<9;k++){
      const at=()=>[r.between(1,45,2),r.between(1,30,2)],pick=r.whole(15);
      steps.push(['select',r.whole(Math.min(count,3))]);
      if(pick===0){steps.push(['insert',at(),r.of([1,.5,2.5]),r.next()<.6]);count++;}
      else if(pick===1&&count>4){steps.push(['remove']);count--;}
      else if(pick<=3)steps.push(['drag',at()]);
      else if(pick===4)steps.push(['handle',r.whole(2),at()]);
      else if(pick===5)steps.push(['link',r.whole(2),r.of(['w','h','tiny'])]);
      else if(pick===6)steps.push(['release',r.whole(2)]);
      else if(pick===7)steps.push(['align',r.whole(2)]);
      else if(pick===8)steps.push(['fillet',r.of(['2','tiny','h/4','','900','nothing'])]);
      else if(pick===9)steps.push(['sharpen']);
      else if(pick===10)steps.push(['curve',[r.between(0,40),r.between(0,30),'h',r.between(0,30)].map(String),r.next()<.3,r.next()<.3]);
      else if(pick===11)steps.push(['straighten']);
      else if(pick===12&&n%3===0){steps.push(['trim',0,2,r.next()<.5]);k=9;}
      else{
        const kind=r.of(['fixed','distance','parallel','perpendicular','equal','angle']),a=r.whole(3),b=(a+1)%3;
        const what=relations&&r.next()<.3?r.of(['replace','remove']):'add';
        steps.push(['relation',what,0,kind,a,b,kind==='angle'?'90':r.of(['12','h','0']),'0']);
        if(what==='add')relations++;
      }
    }
    cases.push([feature,parameters,steps]);
  }
  const answers=ask(cases.map(args=>['solid-sketch.edit',args]));
  for(const [i,args] of cases.entries()){
    assert.ok(!answers[i].error,`${i}: ${answers[i].error}`);
    const want=await webSketch(...args),got=answers[i].value;
    assert.deepEqual(got.said,want.said,`${i} ${JSON.stringify(args)}`);
    near(got,want,1e-7,`sketch ${i}`);
  }
});

const hexDigest=async(_,bytes)=>bytes;  // the text itself, so that a difference shows
function webLinks(objects,revision,answers={},bed=[300,180]){
  const context=page({objects:plain(objects),selected:-1,projectExtras:{solidRevision:revision},crypto:{subtle:{digest:hexDigest},randomUUID:()=>'new'},draw(){},invalidate(){},message(){},btoa,
    bounds:paths=>{const p=paths.flat(),x=p.map(v=>v[0]),y=p.map(v=>v[1]);return [Math.min(...x),Math.min(...y),Math.max(...x),Math.max(...y)];},
    api:async(name,data)=>{const found=answers['/api/'+name];if(!found)throw Error('Refused: /api/'+name);return name==='relief'?{...plain(found),surface:plain(data)}:plain(found);}});
  context.$('width').value=bed[0];context.$('height').value=bed[1];
  run(context,source('solid-links.js'),'solid-links.js');
  return context;
}
const ring=(r,n=4)=>{const p=Array.from({length:n},()=>[r.between(-20,40,6),r.between(-20,30,6)]);return [...p,[...p[0]]];};
const mesh=r=>({bounds:[-20,-20,0,r.between(20,60),r.between(10,40),r.between(1,9)],profiles:[ring(r),ring(r,3)]});

test('what is made from the solid is linked, found stale and made again as in the web editor',{skip},async()=>{
  const r=random(31),keys=[],places=[],links=[];
  for(let i=0;i<120;i++){
    const paths=[ring(r),ring(r,3)],depths=r.next()<.4?paths.map(p=>p.map(()=>-r.next()*r.of([1,1e-5,50]))):null;
    keys.push([paths,depths]);
    places.push([r.next()<.1?[]:paths,mesh(r),[r.between(-5,260),r.between(0,170)],[300,180]]);
    links.push([{name:'a',paths,solidLink:r.of([undefined,{version:1,revision:'now'},{version:1,revision:'old'},{version:2,revision:'now'}])},r.of(['now',null])]);
  }
  const page=webLinks([],'now'),L=page.CNCSolidLinks,texts=ask(keys.map(a=>['solid-links.geometry',a]));
  for(const [i,[paths,depths]] of keys.entries()){
    // linkFor gives the key of an outline; one with depths is reached through a relief's link.
    const link=depths?await (async()=>{const file={},m=mesh(r);L.stageRelief(file,m);return L.reliefLink(file,{width:1,height:1,depth:1,x:0,y:0},{paths,path_depths:depths});})():await L.linkFor(paths,[0,0],null);
    assert.equal(Buffer.from(texts[i].value).toString('hex'),link.key,`key ${i}`);
  }
  same('solid-links.place',places,(rings,m,at,bed)=>{page.$('width').value=bed[0];page.$('height').value=bed[1];return L.place(rings,m,at);});
  same('solid-links.stale',links,(o,revision)=>{page.projectExtras.solidRevision=revision;return Boolean(L.stale(o));});

  const cases=[];
  for(let n=0;n<60;n++){
    const m=mesh(r),objects=[],old=webLinks([],'old');
    for(let i=0;i<4;i++){
      const at=[r.between(0,40),r.between(0,40)],section=r.of([null,2,5]),relief=i===3;
      let o;
      if(relief){
        const paths=[ring(r)],depths=paths.map(p=>p.map(()=>-1)),file={};
        old.CNCSolidLinks.stageRelief(file,m);
        o={name:'relief',paths,depths,solidLink:await old.CNCSolidLinks.reliefLink(file,{width:30,height:20,depth:3,x:at[0],y:at[1],tool_diameter:2,tool_shape:'ball',stepover:1,allowance:0,resolution:32},{paths,path_depths:depths})};
      }else{
        const paths=old.CNCSolidLinks.place(m.profiles,m,at);
        o={name:'part '+i,paths:plain(paths),solidLink:await old.CNCSolidLinks.linkFor(paths,at,section)};
      }
      const what=r.whole(9);
      if(what===0)o.paths=o.paths.map(p=>p.map(([x,y])=>[x+12.5,y+3]));                    // moved
      else if(what===1)o.paths[0][1][0]+=1;                                                // edited
      else if(what===2)o.solidLink.version=3;
      else if(what===3)o.powers=[];
      else if(what===4)o.solidLink.placement=[1];
      else if(what===5)delete o.solidLink;
      else if(what===6)o.solidLink.placement=[290,1];
      objects.push(plain(o));
    }
    const next=mesh(r),answers={'/api/solid-cad/section':{profiles:r.next()<.2?[]:[ring(r)]},'/api/solid-cad/stl':{file:'solid'},'/api/relief':{paths:[ring(r)],path_depths:[[-1,-2,-1,-1,-1]]}};
    if(r.next()<.2)delete answers['/api/solid-cad/section'];
    cases.push([objects,'now',{features:[]},next,[300,180],answers]);
  }
  const answers=ask(cases.map(args=>['solid-links.refresh',args]));
  for(const [i,[objects,revision,model,m,bed,canned]] of cases.entries()){
    const context=webLinks(objects,revision,canned,bed);
    const errors=await context.CNCSolidLinks.refresh(model,m,()=>true,async()=>new Blob(['solid']));
    near(answers[i].value,{objects:plain(context.objects),errors:plain(errors)},1e-9,`refresh ${i}`);
  }
});

test('surface patches are changed as in the web editor',{skip},async()=>{
  const r=random(41);
  async function web(surface,steps){
    const context=page({projectExtras:{cadExchange:{version:1,surface:plain(surface),reference:null}},
      api:async(_,data)=>({bounds:[0,0,0,1,1,1],vertices:[],triangles:[],faces:1,resolvedPatches:data.surface.patches})});
    context.$('exchange-kind').value='surface';
    run(context,source('cad-exchange.js'),'cad-exchange.js');
    const $=context.$,surfaceNow=()=>context.projectExtras.cadExchange.surface;
    context.$('exchange-kind').value='surface';
    $('cad-exchange-open').onclick?.();
    for(const [action,...a] of steps){
      const patch=action==='pole'||action==='extend'||action==='continuity'?a[0]:0;
      if(patch!==Number($('exchange-patch').value||0)){$('exchange-patch').value=patch;$('exchange-patch').onchange();await context.settle();}
      if(action==='pole'){
        const [,row,column,at,basis,degrees,weight]=a,columns=(surfaceNow().patches?.[patch]||surfaceNow()).poles[0].length;
        $('exchange-point').value=row*columns+column;$('exchange-point').onchange();
        ['X','Y','Z'].forEach((k,i)=>{$('exchange-'+k).value=at[i];});
        $('exchange-basis').value=basis;$('exchange-du').value=degrees[0];$('exchange-dv').value=degrees[1];$('exchange-weight').value=weight;
        await $('exchange-apply').onclick();
      }else if(action==='extend')await $(a[1]==='u'?'exchange-row':'exchange-column').onclick();
      else if(action==='join'){if(!surfaceNow().axis)$('exchange-axis').value=a[0];await $('exchange-append').onclick();}
      else if(action==='drop')await $('exchange-remove').onclick();
      else if(action==='continuity'){$('exchange-continuity').value=a[1];await $('exchange-continuity').onchange();}
      else if(action==='trim'){if(a[0]){['u0','u1','v0','v1'].forEach((k,i)=>{$('exchange-'+k).value=a[0][i];});await $('exchange-trim').onclick();}else await $('exchange-untrim').onclick();}
      else if(action==='boundary'){
        if(a[0]){
          await $('exchange-outline').onclick();
          while(Number($('outline-loop').options.length)>1){$('outline-loop').value=1;$('outline-loop').onchange();$('outline-drop').onclick();}
          a[0].forEach((loop,i)=>{if(i)$('outline-hole').onclick();$('outline-points').value=loop.map(p=>p.join(', ')).join('\n');$('outline-points').oninput();});
          await $('outline-apply').onclick();
        }else await $('outline-clear').onclick();
      }
      await context.settle();
    }
    return plain(surfaceNow());
  }
  const saddle={poles:Array.from({length:4},(_,i)=>Array.from({length:4},(_,j)=>[20*i,12*j,3*(i-1.5)*(j-1.5)]))},cases=[];
  for(let n=0;n<60;n++){
    const steps=[];
    let patches=1;
    for(let k=0;k<8;k++){
      const patch=r.whole(patches),pick=r.whole(9);
      if(pick<=2)steps.push(['pole',patch,r.whole(4),r.whole(4),[r.between(-90,90),r.between(-90,90),r.between(-9,9)],r.of(['bezier','bspline']),[2,3],r.of([1,2.5,.5])]);
      else if(pick===3)steps.push(['extend',patch,r.of(['u','v'])]);
      else if(pick===4&&patches<5){steps.push(['join',r.of(['u','v'])]);patches++;}
      else if(pick===5&&patches>1){steps.push(['drop']);patches--;}
      else if(pick===6&&patch)steps.push(['continuity',patch,r.of(['position','tangent'])]);
      else if(pick===7)steps.push(['trim',r.next()<.3?null:[.1,.9,0,r.between(.5,1)]]);
      else if(pick===8)steps.push(['boundary',r.next()<.3?null:[[[0,0],[1,0],[1,1],[0,1]],[[.2,.2],[.6,.2],[.4,r.between(.4,.8)]]]]);
    }
    cases.push([saddle,steps]);
  }
  const answers=ask(cases.map(args=>['cad-exchange.edit',args]));
  for(const [i,args] of cases.entries()){assert.ok(!answers[i].error,answers[i].error);near(answers[i].value,await web(...args),1e-9,`surface ${i} ${JSON.stringify(args[1])}`);}

  const text=source('cad-exchange.js'),from=text.indexOf('function validNet'),valid=vm.runInNewContext(text.slice(from,text.indexOf('function store()',from))+';validSurface');
  const net=saddle.poles,surfaces=[saddle,{poles:net.slice(0,1)},{poles:[[...net[0]],net[1].slice(1)]},{poles:'x'},null,{kind:'sheet',axis:'u',patches:[saddle,saddle]},{kind:'sheet',axis:'w',patches:[saddle,saddle]},
    {kind:'sheet',axis:'v',patches:[saddle]},{poles:[[[1,2,3],[1,2]],[[1,2,3],[1,2,3]]]},{poles:[[[1,2,1e6],[1,2,3]],[[1,2,3],[1,2,3]]]}];
  same('cad-exchange.valid',surfaces.map(surface=>[{version:1,surface}]),({surface})=>Boolean(valid(surface)));
  same('cad-exchange.loop',['','0,0\n1,0\n1 1','0,0\n2,0','0','0,0,0','a,b','.5,.5\n\n1,1',Array(65).fill('0,0').join('\n'),' 0 , 1 \n0.25,0.75'].map(t=>[t]),t=>{
    const lines=t.trim(),points=lines?lines.split(/\n/).map(line=>line.trim().split(/[\s,]+/)):[];
    if(points.length>64||points.some(p=>p.length!==2||p.some(x=>x===''||!Number.isFinite(Number(x))||+x<0||+x>1)))throw Error('refused');
    return points.map(p=>p.map(Number));
  });
});

test('an assembly is edited and reported as in the web editor',{skip},async()=>{
  const r=random(53),reports=[],model={version:1,parameters:{},features:[{id:'a',kind:'box'}]};
  let solved={parts:{},interferences:[],contacts:[]};
  async function web(assembly,steps){
    const context=page({projectExtras:{assembly:plain(assembly),solidCAD:plain(model)},message(){},api:async()=>solved});
    run(context,source('assembly.js').replace('let doc, active,','window.assembled=()=>doc;let doc, active,'),'assembly.js');
    const field=key=>context.$('assembly-'+key),status=field('status'),said=[];
    // The button that opens it was made by the module, not found by its name.
    for(const button of context.$('design-panel-solid').children)if(button.id==='assembly-open')await button.onclick();
    await context.settle();
    const select=async id=>{field('part').value=id;await field('part').onchange();};
    for(const [action,...a] of steps){
      if(action!=='add'&&action!=='unrelate'&&field('part').value!==a[0])await select(a[0]);
      status.textContent='';let told='';
      if(action==='add')await field('add').onclick();
      else if(action==='place'){
        for(const [key,value] of Object.entries(a[1]))field(key).value=value;
        await field('solve').onclick();
        if(/numbers/.test(status.textContent)){told=status.textContent;const part=field('part').value;for(const key of Object.keys(a[1]))if(!['parent','kind'].includes(key))field(key).value='0,0,0';field('parent').value='';field('part').value=part;}
      }
      else if(action==='rename'){field('name').value=a[1];await field('rename').onclick();told=/unique/.test(status.textContent)?status.textContent:'';}
      else if(action==='remove'){await field('remove').onclick();told=/before removing/.test(status.textContent)?status.textContent:'';}
      else if(action==='relate'){
        field('target').value=a[1];field('relation').value=a[2];field('extra-parent').value=a[3];field('extra-parent-turn').value=a[4];field('extra-child').value=a[5];field('extra-child-turn').value=a[6];
        await field('add-relation').onclick();told=/numbers/.test(status.textContent)?status.textContent:'';
      }else if(action==='unrelate')await field('relations').children[a[0]].children[1].onclick();
      await context.settle();said.push(told);
    }
    return plain({assembly:context.assembled(),said});
  }
  const v=()=>[r.between(-9,9,1),r.between(-9,9,1),r.between(-9,9,1)].join(r.of([', ',' ',',']));
  for(let n=0;n<40;n++){
    const names=['Part 1','Part 2','Part 3'],steps=names.map(()=>['add',model]),mates={},relations=[];
    for(const child of names)steps.push(['place',child,{parent:'',kind:'fixed',origin:v(),rotation:v(),'parent-origin':'0,0,0','parent-rotation':'0,0,0','child-origin':'0,0,0','child-rotation':'0,0,0',offset:'0,0,0',turn:'0,0,0'}]);
    for(let k=0;k<6;k++){
      const child=r.of(names),other=r.of(names.filter(x=>x!==child)),pick=r.whole(5);
      if(!child||!other)break;
      if(pick<=1&&mates[other]!==child){steps.push(['place',child,{parent:other,kind:r.of(['fixed','planar','concentric','point']),origin:'0,0,0',rotation:'0,0,0','parent-origin':v(),'parent-rotation':v(),'child-origin':v(),'child-rotation':v(),offset:v(),turn:v()}]);mates[child]=other;}
      else if(pick===2){steps.push(['rename',child,r.of(['Part 1','  ',child])]);}
      else if(pick===3){steps.push(['relate',child,other,r.of(['planar','point']),v(),v(),r.next()<.2?'1,2':v(),v()]);if(steps.at(-1)[6]!=='1,2')relations.push(child);}
      else if(pick===4&&relations.length){steps.push(['unrelate',0]);relations.shift();}
    }
    if(names.length)steps.push(['remove',names.at(-1)]);
    const [answer]=ask([['assembly.edit',[{version:1,parts:[],mates:[]},steps]]]);
    assert.ok(!answer.error,answer.error);
    const want=await web({version:1,parts:[],mates:[]},steps);
    assert.deepEqual(answer.value.said,want.said,JSON.stringify(steps));
    // A part's mate is written again, last, whenever its fields are read: the order says nothing.
    for(const {mates} of [answer.value.assembly,want.assembly])mates.sort((a,b)=>a.child<b.child?-1:1);
    near(answer.value.assembly,want.assembly,1e-9,`assembly ${n} ${JSON.stringify(steps)}`);
  }
  for(let i=0;i<80;i++)reports.push({interferences:Array.from({length:r.whole(3)},()=>({parts:['a','b'],volume:r.next()*10**(r.whole(10)-3)})),contacts:r.next()<.4?[{parts:['c','d']}]:[]});
  const told=ask(reports.map(one=>['assembly.report',[one]]));
  for(const [i,one] of reports.entries()){
    const overlaps=one.interferences.map(p=>p.parts.join(' × ')+' ('+p.volume.toLocaleString('en',{maximumSignificantDigits:6})+' mm³)');
    assert.equal(told[i].value,[overlaps.length?'Interference: '+overlaps.join(', '):'No interference detected.',...one.contacts.map(p=>'Contact: '+p.parts.join(' / '))].join(' '));
  }
});
