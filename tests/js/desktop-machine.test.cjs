// The desktop editor's machine calculations against the web editor's modules.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),path=require('path');
const {ask,same,skip}=require('./desktop-functions.cjs');
const folder=path.join(__dirname,'..','..','studio','static'),source=name=>fs.readFileSync(path.join(folder,name),'utf8');
require('../../studio/static/protocols.js');
const tools=require('../../studio/static/setup-tools.js'),library=require('../../studio/static/machine-library.js');
const pendant=require('../../studio/static/pendant.js'),camera=require('../../studio/static/camera-register.js');
// The same numbers on every run.
let seed=1;
const random=(low=0,high=1)=>{seed=seed*48271%2147483647;return low+(high-low)*seed/2147483647;};
const round=(v,places)=>Number(v.toFixed(places)),pick=list=>list[Math.floor(random(0,list.length))];
const many=(count,make)=>Array.from({length:count},make);
// What the web editor says when it refuses, the desktop editor says too.
const words=(name,cases,run)=>ask(cases.map(args=>[name,args])).forEach((answer,i)=>{
  let want;
  try{run(...structuredClone(cases[i]));}catch(e){want=e.message;}
  assert.equal(answer.error,want,`${name} ${i}`);
});

test('calibration of an axis',{skip},()=>{
  const cases=[[80,100,100],[80,100,99.2],[400,50,50.4],[80,100,50],[80,100,125.1],[0,100,100],[80,0,100],[80,100,'far'],['80','100','99.2'],[80,100,120],[80,100,83.34],[.001,1,1],[.0625,1,1],
    [81.0625,1,1],[1.0005,1,1],[2.6875,8,8],...many(400,()=>[round(random(.5,900),3),round(random(1,500),1),round(random(1,500),2)]),...many(400,()=>{const c=round(random(5,500),1);return [round(random(.5,900),3),c,round(c*random(.82,1.22),2)];})];
  same('setup-tools.calibrate',cases,tools.calibrate);
  words('setup-tools.calibrate',cases,tools.calibrate);
});
test('surfacing passes',{skip},()=>{
  const cases=[[300,200,25.4,15],[200,300,25.4,15],[100,100,20,20],[25.4,25.4,25.4,5],[300,200,25.4,30],[20,200,25.4,10],[300,200,0,10],[300,200,25.4,0],[5001,20,1,1],
    ...many(300,()=>{const d=round(random(1,60),2);return [round(random(1,900),1),round(random(1,900),1),d,round(random(.1,d*1.1),2)];})];
  same('setup-tools.surfacing',cases,tools.surfacing);
  words('setup-tools.surfacing',cases,tools.surfacing);
});
test('macros and the names of the settings',{skip},()=>{
  const lines=[['g90 ; absolute\n\n  G0 x12.5 Y-3  \r\nM5'],['$100=5'],['G1 X#1'],['G0 X1 (note)'],['12 G0'],['; nothing'],[''],['G0 X'+'1'.repeat(80)],[Array(101).fill('G4 P0').join('\n')],
    [Array(100).fill('G4 P0').join('\n')],['G0\tX1'],['G0 é'],['G0 X1;é'],['\r\n\r\n'],...many(200,()=>[many(4,()=>pick(['G0 X1','m5','  g4 p.2 ;x',';','','G1 X-1.5+2','$H','.5','G2 I1 J2 '])).join(pick(['\n','\r\n']))])];
  same('setup-tools.macroLines',lines,tools.macroLines);words('setup-tools.macroLines',lines,tools.macroLines);
  const format=tools.MACRO_FORMAT,one=(name,text='M5')=>({name,text});
  const libraries=[[tools.starterMacros()],[{format:'x',macros:[]}],[{format,macros:[]}],[{format}],[null],[{format,macros:[one('a'),one('A')]}],[{format,macros:[one('')]}],[{format,macros:[one('  spaced  ')]}],[{format,macros:[one('x','$X')]}],
    [{format,macros:[one('a\u0001b')]}],[{format,macros:[one('é'.repeat(60))]}],[{format,macros:[one('é'.repeat(61))]}],[{format,macros:[5]}],[{format,macros:[{name:'x'}]}],[{format,macros:[one('x',';'.repeat(8001))]}],[{format,macros:many(101,(_,i)=>one('m'+i))}],[{format,macros:[{...one('extra'),more:1}]}]];
  same('setup-tools.macroLibrary',libraries,tools.macroLibrary);words('setup-tools.macroLibrary',libraries,tools.macroLibrary);
  same('setup-tools.starterMacros',[[]],tools.starterMacros);
  same('setup-tools.settingName',many(140,(_,i)=>[i]),i=>tools.SETTING_NAMES[i]||'');
});
test('machine profiles',{skip},()=>{
  const good={name:' Bench router ',width:420,height:297,zTravel:60,protocol:'grbl'};
  const cases=[good,{...good,source:'grbl|Grbl 1.1h|420|297|60'},{...good,source:''},{...good,source:42},{...good,source:'x'.repeat(121)},{...good,width:2500},{...good,width:.5},{...good,height:'5'},{...good,zTravel:0},{...good,zTravel:null},
    {...good,zTravel:undefined},{...good,name:'  '},{...good,name:'é'.repeat(80)},{...good,name:'é'.repeat(81)},{...good,name:'😀'.repeat(41)},{...good,protocol:'other'},{...good,protocol:undefined},{...good,extra:1,id:'user-1'},null,[],...CNCProtocols.profiles.map(p=>({...good,protocol:p.id})),
    ...many(100,()=>({...good,width:round(random(-10,2100),2),height:round(random(-10,2100),2),zTravel:pick([null,round(random(-1,2100),2)])}))].map(p=>[JSON.parse(JSON.stringify(p??null))]);
  same('machine-library.validate',cases,library.validate);words('machine-library.validate',cases,library.validate);
});
test('the keyboard pendant',{skip},()=>{
  same('pendant.keyboard',['ArrowLeft','ArrowRight','ArrowUp','ArrowDown','PageUp','PageDown','Home','a',''].map(k=>[k]),pendant.keyboard);
  const cases=[[['X',1],1,300],[['A',1],1,300],[['X',2],1,300],[['X',0],1,300],[null,1,300],[['X',1],100,300],[['X',1],1,1001],[['X',1],1,.5],[['X',1],1,1],[['Z',-1],.01,50.5],...many(100,()=>[[pick(['X','Y','Z']),pick([-1,1])],pick([.01,.1,1,10,5]),round(random(-10,1100),1)])];
  same('pendant.command',cases,pendant.command);words('pendant.command',cases,pendant.command);
});
test('the gamepad pendant',{skip},()=>{
  const value=()=>pick([0,0,.2,-.59,.6,-.6,.61,-.61,.9,-.9,1,-1]);
  const pad=(held=[],axes=[value(),value(),value(),value()])=>({connected:true,mapping:'standard',axes,buttons:many(17,(_,i)=>({pressed:held.includes(i)}))});
  const cases=[[pad([4],[.9]),'xyz',4],[pad([4],[null,.9,0,.95]),'xyz',4],[pad([4],[.9,0]),'other',4],[pad([1],[.9,0]),'xy',1],[{...pad([4]),connected:false},'xy',4],[{...pad([4]),mapping:''},'xy',4],[null,'xy',4],
    [pad([4],[.9,.9,0,-.9]),'xyz',4],...many(500,()=>[pad(pick([[0],[4],[5],[4,5],[]])),pick(['xy','xyz']),pick([0,4,5])])];
  same('pendant.gamepad',cases,pendant.gamepad);
});
// The panel's own loop, run in a stand-in for the page, against the desktop editor's rules: the same looks, the same jogs.
test('a gamepad from one look to the next',{skip},async()=>{
  const vm=require('node:vm'),text=source('pendant.js');
  async function web(looks,mapping,button){
    const fields={},sent=[],later=[];let pad=null,frame=null;
    const element=()=>({value:'',checked:false,append(){},replaceChildren(){},offsetParent:{}});
    const $=id=>fields[id]??=element();
    const document={createElement:element,querySelector:q=>q==='main aside'?element():null,addEventListener(){},hidden:false,hasFocus:()=>true,activeElement:null};
    const window={addEventListener(){},studioReady:Promise.resolve({})};
    vm.runInNewContext(text,{window,document,$,navigator:{getGamepads:()=>[pad]},requestAnimationFrame:f=>{frame=f;return 1;},cancelAnimationFrame(){},Option:function(){},Number,Math,Error,Promise,
      message(){},task:f=>f,confirm:()=>true,api:async(route,payload)=>route==='status'?{connected:true,active:false,state:'Idle'}:void later.push(payload)});
    const settle=()=>new Promise(setImmediate);
    await settle();
    Object.assign($('pendantDevice'),{value:'0'});$('pendantMapping').value=mapping;$('pendantDeadman').value=String(button);
    for(const look of looks){
      if(look.on){$('pendantEnabled').checked=true;$('pendantEnabled').onchange();}
      pad={...look.pad,id:'pad',index:0};
      if(look.again)$('pendantRefresh').onclick();
      $('pendantDevice').value='0';$('pendantStep').value=String(look.step);$('pendantFeed').value=String(look.feed);
      later.length=0;frame(look.now);await settle();
      assert.ok(later.length<2);sent.push(later[0]??null);
    }
    return JSON.parse(JSON.stringify(sent));
  }
  let jogs=0;
  const cases=many(60,()=>{
    let now=0,held=false,x=0,y=0,z=0,step=1,feed=300;
    const button=pick([0,4,5]);
    return [many(120,(_,i)=>{
      now+=pick([16,17,33,120,400]);
      if(random()<.25)held=!held;
      if(random()<.4)[x,y,z]=pick([[0,0,0],[0,0,0],[.9,0,0],[-1,.2,0],[.1,-.8,0],[0,0,-1],[.61,.62,.63]]);
      if(random()<.05)step=pick([.01,.1,1,10]);
      if(random()<.05)feed=pick([5,60,300,1000]);
      const look={now,step,feed,pad:{connected:true,mapping:'standard',axes:[x,y,0,z],buttons:many(17,(_,b)=>({pressed:held&&b===button}))}};
      if(i===0||random()<.02)look.on=true;
      if(random()<.02)look.again=true;
      return look;
    }),pick(['xy','xyz']),button];
  });
  const answers=ask(cases.map(args=>['pendant.cycle',args]));
  for(const [i,answer] of answers.entries()){
    const want=await web(...cases[i]);
    assert.deepEqual(answer.value,want,`looks ${i}`);
    jogs+=want.filter(Boolean).length;
  }
  assert.ok(jogs>200,`${jogs} jogs`);
});
test('the phone pairing link',{skip},()=>{
  const text=source('phone-pairing.js'),from=text.indexOf("let link='';"),to=text.indexOf("el('link').value=link;");
  assert.ok(from>0&&to>from);
  const link=new Function('state','host',`host=host.trim();const enabled=!!state?.enabled;${text.slice(from,to)}return link;`);
  const pinned={enabled:true,scheme:'https',port:8766,token:'kT3vYw0Qm1x_Zr8N-5sHc2LbJ7dUeGfPaVo4iWq9XyA'};
  pinned.fragment='token='+pinned.token+'&fp='+'ab'.repeat(32);
  const plain={...pinned,scheme:'http',fragment:'token='+pinned.token};
  const hosts=['192.168.1.20',' 192.168.1.20 ','Workshop-Pi.local','workshop_pi','','192.168.1.256','192.168.1','bad host','x/y','a@b','fe80::1','[fe80::1]','::1','[::1','10.0.0.1:80','1.2.3.4.5','pi.local.','a..b'];
  // Shorthand addresses such as 192.168.1 become others in a browser (192.168.0.1): the desktop editor gives no link.
  const cases=[];
  for(const state of [pinned,plain,{...plain,port:80},{...pinned,port:443},{enabled:false,port:8766},{...plain,fragment:null}])for(const host of hosts)if(!['192.168.1','[::1','a..b'].includes(host))cases.push([state,host]);
  same('phone-pairing.link',cases,link);
  for(const host of ['192.168.1','a..b'])assert.equal(ask([['phone-pairing.link',[pinned,host]]])[0].value,'');
});
test('the pairing code carries pairing links only',{skip},()=>{
  const token='kT3vYw0Qm1x_Zr8N-5sHc2LbJ7dUeGfPaVo4iWq9XyA',plain='http://192.168.1.20:8766/#token='+token,pinned='https://192.168.1.20:8766/#token='+token+'&fp='+'ab'.repeat(32);
  const [small,large]=ask([['pairing-qr.modules',[plain]],['pairing-qr.modules',[pinned]]]).map(a=>a.value);
  for(const rows of [small,large]){
    const n=rows.length;
    assert.ok(n>=21&&(n-17)%4===0&&rows.every(row=>row.length===n));
    for(const [x0,y0] of [[0,0],[n-7,0],[0,n-7]])for(let y=0;y<7;y++)for(let x=0;x<7;x++)
      assert.equal(rows[y0+y][x0+x],x===0||y===0||x===6||y===6||x>1&&x<5&&y>1&&y<5);
  }
  assert.ok(large.length>small.length);
  for(const bad of ['','https://192.168.1.20:8766/','ftp://host/#token=x','https://host/#token=','https://ho st/#token=x','x'.repeat(401),null,'https://host/#token=a b'])
    assert.equal(ask([['pairing-qr.modules',[bad]]])[0].error,'Not a pairing link.');
});

const bed=[200,150],layout=[[.14,.16],[.84,.18],[.83,.83],[.16,.85],[.51,.25],[.75,.52],[.48,.75],[.24,.53],[.45,.45]];
const view=([u,v])=>[(120*u+15*v+10)/(1+.3*u+.12*v),(-8*u-98*v+120)/(1+.3*u+.12*v)];
const lens=(k,noise=0,aspect=1.5)=>layout.map(uv=>{
  const x=uv[0]-.5,y=uv[1]-.5,r2=4*(x*x*aspect*aspect+y*y)/(aspect*aspect+1),work=view([.5+x/(1+k*r2),.5+y/(1+k*r2)]);
  return {image:uv,work:work.map(v=>v+random(-noise,noise))};
});
const shuffled=list=>list.map(v=>[random(),v]).sort((a,b)=>a[0]-b[0]).map(p=>p[1]);
const four=()=>shuffled([[.1,.1],[.9,.12],[.85,.8],[.15,.88]].map(p=>p.map(v=>v+random(-.08,.08)))).map(image=>({image,work:view(image)}));
test('camera registration from four and from nine targets',{skip},()=>{
  const plain=four();
  const cases=[...many(200,()=>[four(),bed]),...many(40,()=>[lens(random(-.45,.35),.02),bed,{radial:true,aspect:1.5,tolerance:1}]),
    [lens(0),bed,{radial:true,aspect:1.5}],[lens(-.2,3),bed,{radial:true,aspect:1.5,tolerance:.5}],[lens(-.2),bed,{radial:true,aspect:0}],[lens(-.2),bed,{radial:true,aspect:1.5,tolerance:-1}],
    [plain.map((p,i)=>({...p,image:[.1*i,.1*i]})),bed],[[plain[0],plain[0],plain[2],plain[3]],bed],[plain.map((p,i)=>i?p:{...p,work:[210,5]}),bed],[plain.map((p,i)=>i?p:{...p,image:[1.2,.5]}),bed],[plain.slice(0,3),bed],
    [plain,[0,150]],[plain,[2001,150]],[plain.map((p,i)=>i?p:{...p,work:null}),bed],[[...lens(-.2).slice(0,8),lens(-.2)[7]],bed,{radial:true,aspect:1.5}],
    [[...lens(0).slice(0,4),...[[.51,.5],[.49,.5],[.5,.51],[.5,.49],[.5,.5]].map(image=>({image,work:view(image)}))],bed,{radial:true,aspect:1.5}],
    ...many(60,()=>[many(4,()=>({image:[random(),random()],work:[random(0,200),random(0,150)]})),bed])];
  const plainly=(...args)=>camera.calibrate(...args);
  // The refined lens coefficient is found by comparing nearly equal errors: the last digits may differ.
  same('camera-register.calibrate',cases,plainly,2e-6);
  words('camera-register.calibrate',cases.filter(([pairs,,options])=>!options||pairs.length<9||options.aspect===0||options.tolerance===-1),plainly);
  const points=many(12,()=>[random(.3,.7),random(.3,.7)]),maps=cases.slice(0,240).map(c=>[c[0],c[1],c[2]||{},points,points.map(view)]);
  same('camera-register.map',maps,(pairs,size,options,from,to)=>{const cal=camera.calibrate(pairs,size,options);return [...from.map(p=>camera.toWork(cal,p)),...to.map(p=>camera.toImage(cal,p))];},1e-6);
});
test('traced paths placed on the bed',{skip},()=>{
  const box=(x,y,w,h)=>[[x,y],[x+w,y],[x+w,y+h],[x,y+h],[x,y]];
  const cases=[...many(80,()=>[four(),bed,{},many(3,()=>box(random(25,50),random(25,50),random(1,30),random(1,30))),[100,100]]),
    ...many(20,()=>[lens(random(-.45,.35)),bed,{radial:true,aspect:1.5,tolerance:1},many(3,()=>box(random(45,70),random(30,45),random(1,90),random(1,40))),[180,120]]),
    [four(),bed,{},[[[0,0],[20,30]]],[100,100]],[lens(-.2),bed,{radial:true,aspect:1.5},[[[0,0],[100,100]]],[100,100]],[four(),bed,{},[[]],[100,100]]];
  same('camera-register.place',cases,(pairs,size,options,paths,pixels)=>camera.place(paths,pixels,camera.calibrate(pairs,size,options),size),1e-6);
});
