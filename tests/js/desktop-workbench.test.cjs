// The desktop editor's command line, macros, tool finder and lessons against the web editor's modules.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),path=require('path'),vm=require('vm');
const {ask,near,same,skip}=require('./desktop-functions.cjs');
const root=path.join(__dirname,'..','..'),read=name=>fs.readFileSync(path.join(root,'studio/static',name),'utf8');
const cut=(source,from,to)=>{
  const a=source.indexOf(from),b=source.indexOf(to,a);
  assert.ok(a>=0&&b>a,`${from} … ${to} is not in the module`);
  return source.slice(a,b);
};
// Numbers from a fixed seed, so that a failure can be seen again.
let seed=20261223;
const random=()=>{seed=(Math.imul(seed,1103515245)+12345)>>>0;return (seed>>>8)/2**24;};
const between=(low,high,digits=3)=>Number((low+(high-low)*random()).toFixed(digits));
const pick=list=>list[Math.floor(random()*list.length)];
// The same answer, or the same words of refusal.
function agree(name,cases,run,slack){
  const answers=ask(cases.map(args=>[name,args]));
  answers.forEach((answer,i)=>{
    let want,refused=null;
    try{want=JSON.parse(JSON.stringify(run(...structuredClone(cases[i]))??null));}catch(e){refused=e.message;}
    const at=`${name} ${i} ${JSON.stringify(cases[i]).slice(0,200)}`;
    assert.ok(!('missing' in answer),at+' is missing');
    if(refused!==null)assert.equal(answer.error,refused,at);
    else{assert.equal(answer.error,undefined,at);near(answer.value??null,want,slack,at);}
  });
}

const commands=read('cad-commands.js'),app=read('app.js');
const size={width:300,height:180};
const cad=vm.runInNewContext(`(()=>{
  const $=id=>({value:size[id]});
  ${cut(app,'function bounds(paths){',"\n$('move')")}
  ${cut(commands,'  function numeric(tokens){','  function applyCommandMacro(')}
  ${cut(commands,'  function drawingMap(old,placed){','  async function commit(')}
  ${cut(commands,'  function sizes(result) {','  async function compile(')}
  ${cut(commands,'  const examples={','  let epoch=0')}
  return {numeric,drawingInstruction,viewInstruction,macroCommands,drawingMap,sizes,examples,bounds};
})()`,{size,Math,Number,Error,Object,Array,String});
const on=(width,height,run)=>{Object.assign(size,{width,height});return run();};

test('coordinates, shapes and views typed at the command line',{skip},()=>{
  const words=['5','-5','+5','.5','5.','-.25','1e2','1E-3','1e+2','007','0','-0','','.','e5','1e','1e999','0x10','1,5','NaN','Infinity','5mm','--5','1.2.3','$w','٥'];
  agree('cad-commands.numeric',[[[]],...words.map(w=>[[w]]),[['1','x']],[['12.5','-3','7e-2']]],cad.numeric);
  const shapes=[];
  for(const action of ['rect','rectangle','circle','line'])for(let count=0;count<6;++count)for(let i=0;i<12;++i)
    shapes.push([action,Array.from({length:count},()=>String(between(-20,320,pick([0,1,4])))),pick([300,80,2000]),pick([180,60,2000])]);
  shapes.push(['rect',['300','180'],300,180],['rect',['300.0000000001','180'],300,180],['rect',['300.1','180'],300,180],['line',['1','2','1','2'],300,180],
    ['circle',['0'],300,180],['circle',['4','4','3.9'],300,180],['rect',['a','b'],300,180],['circle',['40'],80,80]);
  agree('cad-commands.drawingInstruction',shapes,(action,tokens,w,h)=>on(w,h,()=>cad.drawingInstruction(action,tokens)));
  const names=['iso','isometric','top','bottom','front','back','left','right','fit','zoom','pan','orbit','FIT','Top','spin','rect',''];
  const views=[];
  for(const name of names)for(const args of [[],['2'],['0'],['-1'],['3','4'],['bed'],['Drawing'],['drawing','2'],['x'],['2000000'],['1','2','3']])views.push([name,args],['view',[name,...args]]);
  views.push(['view',[]]);
  agree('cad-commands.viewInstruction',views,cad.viewInstruction);
});

test('command macros are checked line by line before they run',{skip},()=>{
  const p={width:18,h_1:7.25,_x:-3,small:1e-7,big:100000,constructor2:4};
  const texts=['# Border\nrect {width} 6 1 2\nline 1 5 $width 5\nfit drawing','rect 5 6\npan 35 0\ncircle -1','','# only\n// notes\n','rect {nope} 5','rect $width $h_1 // size\r\n\r\nzoom 1.5',
    'rect {width } 5','rect {width}5 5','rect $1a 5','fly 1','RECT 4 5\nVIEW Top\nFit Bed','circle $h_1\ncircle {small}\nrect $big 4','line {_x} 1 2 3','rect 1 1#x','view','toString 1','rect $toString 4',
    Array.from({length:256},()=>'fit').join('\n'),Array.from({length:257},()=>'fit').join('\n'),'\n\n  rect\t4\u00a05  '];
  agree('cad-commands.macroCommands',texts.map(t=>[t,p,300,180]),(text,parameters,w,h)=>on(w,h,()=>cad.macroCommands(text,parameters)));
  agree('cad-commands.examples',[[]],()=>cad.examples);
  // `macro name width=20`, as execute() reads it.
  const call=vm.runInNewContext(`(numeric=>line=>{const args=line.trim().split(/\\s+/);${cut(commands,'const parameters=Object.create(null);','return window.KerfKiteMacros.run(')}
    return {name:args.join(' '),parameters};})`,{Object,Error})(cad.numeric);
  agree('cad-commands.macroCall',['Border width=32','Drilled spacer outer=24 bore=8 height=12','Two  words','a=1','x a=1 a=2','x a=','x =1','x a=1=2','x a=b','x 1a=2','x a=1 y','x a=-.5e1'].map(v=>[v]),call);
});

test('a scripted drawing keeps its place when it is rebuilt',{skip},()=>{
  const cases=[];
  for(let i=0;i<60;++i){
    const rings=Array.from({length:1+Math.floor(random()*3)},()=>Array.from({length:3+Math.floor(random()*6)},()=>[between(0,60),between(0,40)]));
    const turn=between(0,6.28,6),scale=between(.2,3),sx=between(-20,90),sy=between(-20,90),skew=i%3?0:between(-.5,.5);
    const place=([x,y])=>[sx+scale*(x*Math.cos(turn)-y*Math.sin(turn))+skew*y,sy+scale*(x*Math.sin(turn)+y*Math.cos(turn))];
    const placed=rings.map(r=>r.map(place));
    if(i%10===7)placed[0][1][0]+=.5;
    if(i%10===8)placed.pop();
    if(i%10===9)placed[0].pop();
    cases.push([rings,placed,[[[0,0],[10,0],[10,20]],[[between(0,50),3],[4,5]]]]);
  }
  cases.push([[[[0,0],[5,0],[9,0]]],[[[1,1],[6,1],[10,1]]],[[[0,0],[1,1]]]]);
  agree('cad-commands.drawingMap',cases,(old,placed,rings)=>{const map=cad.drawingMap(old,placed);return rings.map(r=>r.map(map));},1e-8);
  const source=cut(commands,"const [l,b,r,t]=result.bounds,w=Number($('width').value)",'\n    }\n    const [l,b,r,t]=bounds(paths);');
  const place=vm.runInNewContext(`(size,result,paths)=>{const $=id=>({value:size[id]});let placement='';${source}return {paths,dx:dx||0,dy:dy||0};}`,{Math,Number});
  const beds=Array.from({length:60},()=>[[[[between(-50,250),between(-50,250)],[between(-50,250),between(-50,250)],[between(-50,250),between(-50,250)]]],pick([300,100]),pick([180,60])]);
  agree('cad-commands.placeOnBed',beds,(paths,width,height)=>place({width,height},{bounds:cad.bounds(paths)},paths));
  agree('cad-commands.sizes',Array.from({length:80},(_,i)=>[{dimension:i%2?2:3,bounds:i%2?[0,0,i/16,between(0,900,5)]:[0,0,0,i/16,between(0,90,5),1e3]}]),cad.sizes);
});

const macros=(()=>{
  const source=read('cad-macros.js');
  return vm.runInNewContext(`(()=>{
    ${cut(source,"const format = 'kerfkite-cad-macros';",'const get = suffix')}
    ${cut(source,'const starters = [','const packageEntries')}
    const find = (entries, name) => entries.find(entry => key(entry.name) === key(name));
    ${cut(source,'function uniqueName(','let library = []')}
    function merge(entries,incoming){const added=[];
      ${cut(source,'for (const entry of incoming) {',"if (!added.length)")}
      return {macros:entries,added};}
    function withValues(entry,values){
      ${cut(source,'const overrides = validateParameters(values);','return execute(')}
      return {...entry, parameters: {...entry.parameters, ...overrides}};}
    return {starters,validateMacro,parseLibrary,uniqueName,merge,withValues};
  })()`,{Object,Error,Number,Math,Set,Array,JSON,TextEncoder});
})();

test('macro definitions and libraries',{skip},()=>{
  agree('cad-macros.starters',[[]],()=>macros.starters);
  const good={name:'Strip',kind:'scad',source:'cube([width,6,3]);',parameters:{width:12}};
  const others=[{name:' Strip '},{name:''},{name:'a=b'},{name:'x'.repeat(64)},{name:'x'.repeat(65)},{name:'𝄞'.repeat(32)},{name:'𝄞'.repeat(33)},{name:'tab\there'},{name:5},{kind:'other'},{kind:undefined},
    {source:'  \n'},{source:'x'.repeat(65536)},{source:'é'.repeat(32769)},{source:null},{parameters:[]},{parameters:undefined},{parameters:{}},{parameters:{'1a':1}},{parameters:{for:1}},{parameters:{constructor:1}},
    {parameters:{hasOwnProperty:1}},{parameters:{children:1}},{parameters:{a:'1'}},{parameters:{a:100000}},{parameters:{a:-100000.1}},{parameters:{a:null}},{parameters:{['a'.repeat(40)]:1}},{parameters:{['a'.repeat(41)]:1}},
    {parameters:Object.fromEntries(Array.from({length:32},(_,i)=>['p'+i,i]))},{parameters:Object.fromEntries(Array.from({length:33},(_,i)=>['p'+i,i]))}];
  agree('cad-macros.validateMacro',[[good],[null],[[]],['x'],...others.map(o=>[JSON.parse(JSON.stringify({...good,...o}))])],macros.validateMacro);
  const file=list=>JSON.stringify({format:'kerfkite-cad-macros',version:1,macros:list}),named=(name,more={})=>({...good,...more,name});
  agree('cad-macros.parseLibrary',['{','[]','null',file([]),file([good]),file([good,named('strip')]),file([good,named('Ström'),named('STRÖM')]),file([good,named('Other')]),file([{...good,kind:'x'}]),
    '{"format":"kerfkite-cad-macros","version":2,"macros":[]}','{"format":"other","version":1,"macros":[]}','{"format":"kerfkite-cad-macros","version":1}',
    file(Array.from({length:100},(_,i)=>named('m'+i))),file(Array.from({length:101},(_,i)=>named('m'+i))),file([good]).padEnd(1024*1024+1)].map(t=>[t]),macros.parseLibrary);
  const list=[good,named('Strip (2)'),named('x'.repeat(64)),named('Ends (9)')];
  agree('cad-macros.uniqueName',['Strip','STRIP','New','x'.repeat(64),'Ends (9)','Strip (2)'].map(name=>[name,list]),macros.uniqueName);
  const changed=named('Strip',{source:'cube([width,9,2]);'}),long=named('x'.repeat(64),{source:'sphere(4);'});
  for(const incoming of [[good],[changed],[changed,long],[named('new')],[named('Strip',{parameters:{width:13}})],[named('Strip',{kind:'commands'})],[]]){
    agree('cad-macros.merge',[[list,incoming]],macros.merge);
    // What an earlier import brought in under a number is known again.
    const once=macros.merge(structuredClone(list),incoming).macros;
    agree('cad-macros.merge',[[once,incoming],[once,[...incoming,good]]],macros.merge);
  }
  agree('cad-macros.withValues',[[good,{}],[good,{width:3}],[good,{offset:1}],[good,{width:1e6}],[good,{'a b':1}]],macros.withValues);
});

test('the drawing is framed with a little room',{skip},()=>{
  const views=read('cad-views.js'),bedHeight=180;
  const fit=vm.runInNewContext(`list=>{let box=null;const bedHeight=${bedHeight},objects=list.map(b=>({paths:[b]})),bounds=p=>p[0],CNCDesignLayers={layerFor:()=>({visible:true})},window={CNCDesignLayers:{layers:()=>[]}};
    ${cut(views,'function fitDrawing() {','function zoomDrawing')} return fitDrawing()?[box[0],bedHeight-box[1]-box[3],box[0]+box[2],bedHeight-box[1]]:null;}`,{Infinity,Math,Number});
  agree('cad-views.fitDrawing',[[[]],...Array.from({length:40},(_,i)=>[Array.from({length:1+i%4},()=>{const x=between(0,200),y=between(0,150);return [x,y,x+(i%5?between(0,80):0),y+between(0,60)];})])],fit);
});

test('tools are ranked by their names',{skip},()=>{
  const source=read('tool-finder.js');
  const web=vm.runInNewContext(`(()=>{${cut(source,'function rank(item,query,parts){','function highlight(')}
    ${cut(source,'const words=str=>','const compact=')}
    return {rank,words};})()`,{});
  const names=['Insert labels','Production labels','Rectangle','Trim & join','Design','CAM','Connect','Feed','Laser power','Power','Export G-code','Work area width','Font','Fönt size','Run job'];
  const items=names.map((name,i)=>({label:web.words(name),scope:web.words(['Design › Shapes','Text › Production labels','CAM'][i%3]),keywords:web.words(['','numbered serial label series','trim intersect crossing lines join'][i%3]),isTab:i%5===4}));
  const queries=['','label','labels','insert labels','crossing lines join','power','font','po','xyz','design','d','run job','job run','width work','g code'].map(q=>web.words(q));
  agree('tool-finder.search',queries.map(q=>[items,q]),(list,query)=>list.map((item,i)=>({i,score:web.rank(item,query,query.split(' '))})).filter(h=>h.score>=0).sort((a,b)=>b.score-a.score).slice(0,32).map(h=>h.i));
});

test('the machining lessons say and draw the same',{skip},()=>{
  const source=read('machining-lessons.js');
  const lessons=vm.runInNewContext(`(${cut(source,'const lessons = ','const outline =').replace('const lessons = ','').trim().replace(/;$/,'')})`);
  agree('machining-lessons.lessons',[[]],()=>lessons);
  let posted;
  const page=(ids,window={})=>{
    const made={};
    const element=id=>made[id]??={value:ids[id]??'',valueAsNumber:Number(ids[id]),validity:{valid:ids[id+':valid']??true},style:{},replaceChildren(){},setAttribute(k,v){this[k]=v;},removeAttribute(k){delete this[k];},append(){}};
    vm.runInNewContext(source.replace(/changeLesson\(\);\s*\}\)\(\);\s*$/,'run();})();').replace("'use strict';\n(() => {","(() => {"),{Number,Math,Error,Object,window,
      document:{getElementById:element,querySelector:()=>made.form??={},createElementNS:()=>({setAttribute(){}})},CNCOffline:{generate(p){posted=p;return made.result={lines:[],segments:Array.from({length:7},(_,i)=>[i,0,i+1,0,-i*.335,100]),cut_length:145.25};}},run(){}});
    return made;
  };
  const window={KerfCornerGeometry:require(path.join(root,'studio/static/corner-geometry.js'))};
  for(const side of ['','left','right'])for(const end of ['','upper','lower']){
    const made=page({'trim-horizontal':side,'trim-vertical':end,'loft-diameter':18,'loft-offset':4,'loft-level':10},window);
    made['trim-horizontal'].onchange();
    const [{value}]=ask([['machining-lessons.trim',[side,end]]]);
    assert.equal(value.feedback,made['trim-feedback'].textContent);
    assert.equal(value.path&&'M'+value.path.map(p=>p.join(' ')).join(' L'),made['trim-result'].d);
  }
  const cases=[];
  for(const d of [8,18,18.5,22,36,7.5,36.5,18.3])for(const o of [-12,-8,0,4,12,12.5])for(const z of [0,2.5,10,10.5,17,20])cases.push([d,o,z]);
  ask(cases.map(c=>['machining-lessons.loft',c])).forEach(({value},i)=>{
    const [d,o,z]=cases[i],valid=d>=8&&d<=36&&d*2%1===0&&Math.abs(o)<=12&&o*2%1===0;
    const made=page({'loft-diameter':d,'loft-offset':o,'loft-level':z,'loft-diameter:valid':valid});
    assert.equal(value.valid,valid);
    assert.equal(value.size,made['loft-size'].textContent,String(cases[i]));
    assert.equal(value.feedback,made['loft-feedback'].textContent,String(cases[i]));
    if(!valid)return;
    // M x y, then A rx ry 0 0 1 x y four times: every point of ours lies on its arc.
    const n=made['loft-outline'].d.match(/-?[\d.]+(?:e-?\d+)?/g).map(Number),sides=[];
    for(let k=0;k<4;++k){const at=2+k*7;sides.push({rx:n[at],ry:n[at+1],from:k?[n[at-2],n[at-1]]:[n[0],n[1]],to:[n[at+5],n[at+6]]});}
    const xs=value.outline.map(p=>p[0]),ys=value.outline.map(p=>p[1]);
    const w=2*(n[2+7]+(1-z/20)*20),h=2*(sides[0].ry+(1-z/20)*12);
    near([Math.max(...xs)-Math.min(...xs),Math.max(...ys)-Math.min(...ys)],[w,h],1e-9);
    for(const {rx,ry,from,to} of sides){
      const middle=[(from[0]+to[0])/2,(from[1]+to[1])/2];  // the arc's middle is a point of ours
      const flat=Math.abs(from[1]-to[1])<1e-9,half=(flat?to[0]-from[0]:to[1]-from[1])/2;
      const bulge=flat?ry-ry*Math.sqrt(Math.max(0,1-(half/rx)**2)):rx-rx*Math.sqrt(Math.max(0,1-(half/ry)**2));
      const want=flat?[middle[0],middle[1]+Math.sign(middle[1])*bulge]:[middle[0]+Math.sign(middle[0]-z/20*o)*bulge,middle[1]];
      assert.ok(value.outline.some(p=>Math.hypot(p[0]-want[0],p[1]-want[1])<1e-6),JSON.stringify([cases[i],want]));
    }
  });
  for(const mode of ['router','laser','knife'])for(const setting of [.25,.5,1,3,5]){
    const made=page({lesson:mode,setting,'loft-diameter':18,'loft-offset':4,'loft-level':10});
    made.form.onsubmit({preventDefault(){}});
    const answers=ask([['machining-lessons.project',[mode,setting]],['machining-lessons.feedback',[mode,setting]]]);
    near(answers[0].value,JSON.parse(JSON.stringify(posted)));
    assert.equal(answers[1].value,made.feedback.textContent);
    for(const percent of [0,7,8,50,64,100]){
      made.step.value=percent;made.step.oninput();
      assert.equal(ask([['machining-lessons.metrics',[made.result,percent]]])[0].value,made.metrics.textContent);
    }
  }
});

test('every heading of the guides has its place',{skip},()=>{
  const files=['README.md',...fs.readdirSync(path.join(root,'docs')).filter(n=>n.endsWith('.md')).map(n=>'docs/'+n)];
  const texts=files.map(name=>fs.readFileSync(path.join(root,name),'utf8'));
  const found=ask(texts.map(text=>['guides.headings',[text]])).map(a=>a.value);
  const places=Object.fromEntries(files.map((name,i)=>[path.basename(name),new Set(found[i].map(h=>h.anchor))]));
  texts.forEach((text,i)=>{
    assert.equal(found[i].length,text.replace(/^```[\s\S]*?^```/gm,'').match(/^#{1,6} /gm)?.length??0,files[i]);
    for(const [,file,anchor] of text.matchAll(/\]\(([\w.-]*\.md)?#([\w-]+)\)/g))
      assert.ok(places[file||path.basename(files[i])]?.has(anchor),`${files[i]} links to ${file||''}#${anchor}`);
  });
});
