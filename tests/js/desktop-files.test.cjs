// The desktop editor's file readers against the web editor's: SVG, LightBurn, imports, circuit boards and the library.
const test=require('node:test'),assert=require('node:assert/strict'),fs=require('fs'),path=require('path'),vm=require('vm');
const {ask,near,same,skip}=require('./desktop-functions.cjs');
const Pcb=require('../../studio/static/pcb-board.js'),Layers=require('../../studio/static/design-layers.js');
const root=path.join(__dirname,'..','..'),source=name=>fs.readFileSync(path.join(root,'studio/static',name),'utf8');

// ---- stand-ins for the browser: a reader of well-formed XML, and lengths along one curve by many short chords.
function readXml(text){
  const all=[],spaces=[{'':null,xml:'http://www.w3.org/XML/1998/namespace'}];let at=0,top=null;const open=[];
  const bad=()=>{throw Error('not well formed');};
  const decode=s=>s.replace(/&([^;]*;?)/g,(m,n)=>{
    const known={'amp;':'&','lt;':'<','gt;':'>','quot;':'"','apos;':"'"}[n];if(known)return known;
    const code=/^#(?:x([0-9a-fA-F]+)|(\d+));$/.exec(n);if(!code)bad();return String.fromCodePoint(code[1]?parseInt(code[1],16):+code[2]);});
  const split=(name,element)=>{const k=name.indexOf(':'),prefix=k<0?'':name.slice(0,k),scope=spaces.at(-1);
    if(k>=0&&prefix!=='xmlns'&&!(prefix in scope))bad();
    return {localName:name.slice(k+1),namespaceURI:k<0?(element?scope['']:null):prefix==='xmlns'?'http://www.w3.org/2000/xmlns/':scope[prefix]};};
  const make=(tagName,given)=>{
    const scope={...spaces.at(-1)};for(const [k,v] of given)if(k==='xmlns')scope['']=v||null;else if(k.startsWith('xmlns:'))scope[k.slice(6)]=v;
    spaces.push(scope);
    const node={tagName,...split(tagName,true),children:[],textContent:'',attributes:given.map(([name,value])=>({name,value,...split(name,false)})),
      hasAttribute(k){return this.attributes.some(a=>a.name===k);},getAttribute(k){return this.attributes.find(a=>a.name===k)?.value??null;},
      getAttributeNS(ns,k){return this.attributes.find(a=>a.namespaceURI===ns&&a.localName===k)?.value??null;},
      get id(){return this.getAttribute('id')||'';},querySelector(k){const find=n=>n.children.some(c=>c.localName===k||find(c));return find(this)?{}:null;}};
    if(new Set(given.map(a=>a[0])).size!==given.length)bad();
    all.push(node);if(open.length)open.at(-1).children.push(node);else if(top)bad();else top=node;
    return node;};
  const part=/<\?[^]*?\?>|<!--(?:[^-]|-[^-])*-->|<!\[CDATA\[([^]*?)\]\]>|<\/([^\s>]+)\s*>|<([A-Za-z_:][\w:.-]*)((?:\s+[A-Za-z_:][\w:.-]*\s*=\s*(?:"[^"<]*"|'[^'<]*'))*)\s*(\/?)>|[^<]+/y;
  text=text.replace(/^\uFEFF/,'');
  while(at<text.length){
    part.lastIndex=at;const m=part.exec(text);if(!m)bad();at=part.lastIndex;
    if(m[3]){
      const given=[...m[4].matchAll(/([A-Za-z_:][\w:.-]*)\s*=\s*(?:"([^"]*)"|'([^']*)')/g)].map(a=>[a[1],decode((a[2]??a[3]).replace(/\s/g,' '))]);
      open.push(make(m[3],given));if(m[5]){open.pop();spaces.pop();}
    }else if(m[2]){if(open.pop()?.tagName!==m[2])bad();spaces.pop();}
    else if(m[1]!==undefined)open.at(-1).textContent+=m[1];
    else if(m[0][0]!=='<'){if(open.length)open.at(-1).textContent+=decode(m[0]);else if(m[0].trim())bad();}
  }
  if(open.length||!top)bad();
  return {documentElement:top,querySelector:()=>null,getElementsByTagName:()=>all};
}
class DOMParser{parseFromString(text){try{return readXml(text);}catch{return {documentElement:{localName:'x',tagName:'x'},querySelector:()=>({}),getElementsByTagName:()=>[]};}}}
function chords(d){
  const v=d.match(/[A-Za-z]|[+-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?/gi),kind=v[3],n=v.filter((_,i)=>i!==0&&i!==3).map(Number),[x,y]=n,p=n.slice(2);let at;
  if(kind==='C')at=t=>[0,1].map(i=>(1-t)**3*n[i]+3*(1-t)**2*t*p[i]+3*(1-t)*t*t*p[2+i]+t**3*p[4+i]);
  else if(kind==='Q')at=t=>[0,1].map(i=>(1-t)**2*n[i]+2*(1-t)*t*p[i]+t*t*p[2+i]);
  else{
    let [rx,ry,turn,large,sweep,X,Y]=p;if(x===X&&y===Y)return [[x,y,0]];
    const c=Math.cos(turn*Math.PI/180),s=Math.sin(turn*Math.PI/180),u=(c*(x-X)+s*(y-Y))/2,w=(c*(y-Y)-s*(x-X))/2,grow=Math.max(1,Math.hypot(u/rx,w/ry));rx*=grow;ry*=grow;
    const k=Math.sqrt(Math.max(0,(rx*rx*ry*ry-rx*rx*w*w-ry*ry*u*u)/(rx*rx*w*w+ry*ry*u*u)))*(large===sweep?-1:1),cx=k*rx*w/ry,cy=-k*ry*u/rx;
    const a=Math.atan2((w-cy)/ry,(u-cx)/rx);let b=Math.atan2((-w-cy)/ry,(-u-cx)/rx)-a;if(sweep&&b<0)b+=2*Math.PI;if(!sweep&&b>0)b-=2*Math.PI;
    at=t=>{const q=a+b*t,e=cx+rx*Math.cos(q),f=cy+ry*Math.sin(q);return [c*e-s*f+(x+X)/2,s*e+c*f+(y+Y)/2];};
  }
  const out=[[...at(0),0]];for(let i=1;i<=4000;i++){const q=at(i/4000),b=out.at(-1);out.push([...q,b[2]+Math.hypot(q[0]-b[0],q[1]-b[1])]);}
  return out;
}
const measure=()=>({setAttribute(_,d){if(d!==this.d){this.d=d;this.points=chords(d);}},getTotalLength(){return this.points.at(-1)[2];},
  getPointAtLength(s){const p=this.points;let a=0,b=p.length-1;while(b-a>1){const m=a+b>>1;if(p[m][2]<=s)a=m;else b=m;}
    const t=(s-p[a][2])/(p[b][2]-p[a][2]||1);return {x:p[a][0]+(p[b][0]-p[a][0])*t,y:p[a][1]+(p[b][1]-p[a][1])*t};}});
const page={DOMParser,document:{createElementNS:measure},console};page.window=page;vm.createContext(page);
vm.runInContext(source('svg-import.js'),page);vm.runInContext(source('lightburn-import.js'),page);
const plain=v=>JSON.parse(JSON.stringify(v));
const random=seed=>()=>(seed=Math.imul(seed^seed>>>15,2246822519)+0x9e3779b9|0,((seed^=seed>>>13)>>>0)/4294967296);

// Every point of either lies on the other's outline: how many points a curve has may differ by one where the browser's
// own length does.
function sameOutline(got,want,slack,at){
  assert.equal(got.length,want.length,at+': paths');
  const off=(p,line)=>{let best=Infinity;for(let i=0;i+1<line.length;i++){const [a,b]=[line[i],line[i+1]],dx=b[0]-a[0],dy=b[1]-a[1],n=dx*dx+dy*dy,t=n?Math.max(0,Math.min(1,((p[0]-a[0])*dx+(p[1]-a[1])*dy)/n)):0;
    best=Math.min(best,Math.hypot(p[0]-a[0]-t*dx,p[1]-a[1]-t*dy));}return best;};
  got.forEach((line,i)=>{
    assert.ok(Math.abs(line.length-want[i].length)<=1+want[i].length*.002,`${at} path ${i}: ${line.length} points for ${want[i].length}`);
    for(const k of [0,-1])near(line.at(k),want[i].at(k),slack,`${at} path ${i} end`);
    if(line.length===want[i].length)near(line,want[i],slack,`${at} path ${i}`);
    else for(const [a,b] of [[line,want[i]],[want[i],line]])for(const p of a)assert.ok(off(p,b)<.05,`${at} path ${i}: ${p} is off`);
  });
}
const place=(change={})=>({box:[5,6,84,36],physical:false,bed:[750,400],...change});
function sameSvg(cases,slack=1e-4){
  const answers=ask(cases.map(args=>['svg.parse',args]));let refused=0;
  answers.forEach((answer,i)=>{
    let want=null;try{want=plain(page.KerfKiteSvg.parse(...cases[i]));}catch(e){want=e.message;}
    const at=`svg ${i} ${cases[i][0].slice(0,200)}`;
    if(typeof want==='string'){assert.ok('error' in answer,`${at}: the web editor refuses (${want})`);if(!/invalid SVG document|inline style fil /.test(want))assert.equal(answer.error,want,at);refused++;}
    else{assert.ok(!('error' in answer),`${at}: ${answer.error}`);sameOutline(answer.value,want,slack,at);}
  });
  return refused;
}
const svg=(inner,attributes='width="60mm" height="40mm" viewBox="0 0 60 40"')=>`<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" ${attributes}>${inner}</svg>`;

test('SVG shapes, curves, transforms and page sizes give the web editor\'s outlines',{skip},()=>{
  const inner=['<path d="M5 5 h30 v10 h-30 z m35 0 h10"/>','<path d="M8 16 Q16 8 24 16T40 16 C44 8 48 8 52 16S62 24 54 16 A8 8 0 0142 24Z"/>',
    '<path d="m1 1 2 2 3-1.5.5.5L10-0.0 10 20zl3 3M1e1 20c1 1 4 5 9 1s3 3 5 5q1 1 5 0t3 3"/>','<path d="M10 10A5 3 30 1 0 20 12 5 3 30 0 1 25 20A1 1 0 0 0 40 20A0 4 0 0 0 45 25a3 3 0 1 1 0 0"/>',
    '<rect x="1" y="2" width="20" height="10"/><rect x="30" y="2" width="20" height="10" rx="3"/><rect x="30" y="20" width="20" height="10" rx="30" ry="2"/><rect width="0" height="4"/>',
    '<circle cx="20" cy="20" r="9"/><ellipse cx="45" cy="20" rx="9" ry="4"/><line x1="1" y1="1" x2="59" y2="39"/><polygon points="1,1 5 1,5-5 "/><polyline points="1 1 2 2 3 1"/>',
    '<g transform="translate(12 14) rotate(30)"><rect width="8" height="4"/><g transform="skewX(20),scale(1.5 .5)"><circle r="5"/></g></g><path transform="rotate(45 10 10) matrix(1 .2 .1 1 3 4) skewY(-10)" d="M0 0C0 9 9 9 9 0"/>',
    '<defs><path id="two" d="M0 0 h12 v12 z m24 12 12 0 0 6"/><g id="set"><use xlink:href="#two" x="3"/></g></defs><use href="#two" x="2" y="3"/><use xlink:href="#set" y="9" transform="scale(.5)"/>',
    '<g style="display:none"><path d="M1000 5000 1001 6000"/></g><path visibility="hidden" d="M0 0 1 1"/><path opacity="0" d="M0 0 99 99"/><path fill="none" d="M0 0 99 99"/><path fill="none" stroke="#000" d="M3 3 9 9"/><g visibility="hidden"><path visibility="visible" d="M4 4 8 9"/></g>',
    '<path style="fill:none; stroke : red !important;stroke-width:2" d="M3 3 9 9"/><path fill-opacity="0%" stroke="black" stroke-opacity="50%" d="M4 4 8 9"/><!-- a note --><title>x</title><metadata><a:b xmlns:a="urn:a"/></metadata>',
    '<path d=""/><path d="M5 5"/><path d="M5 5z"/><path d="M5 5L5 5 9 9ZZ"/>','<path d="M4 4 20 4&#10;C 20 4 20 4 30 30"/>'];
  const pages=['width="60mm" height="40mm" viewBox="0 0 60 40"','width="2in" height="25.4mm" viewBox="-10 -20 96 88"','viewBox="0 0 400 300"','width="50mm" height="100mm" viewBox="0 -9 80 80"',
    'width="90mm" height="100mm" viewBox="0 -9 80 80" preserveAspectRatio="none"','width="90mm" height="50mm" viewBox="0 -9 80 80" preserveAspectRatio="xMinYMax slice"','width="9cm" viewBox="-1 -9 80 80" preserveAspectRatio=" xMaxYMin  meet "',
    'height="100Q" viewBox="0 -9 80 80"','','width="50%" height="20" viewBox="0 -9 80 80"','width="30pc" height="300pt"'];
  const cases=[];for(const body of inner)for(const attributes of pages)for(const change of [{},{physical:true},{physical:true,box:[0,0,1,1]},{box:[0,0,300,10]}])cases.push([svg(body,attributes),place(change)]);
  const refused=sameSvg(cases);assert.ok(refused>5&&refused<cases.length*.6,`${refused} of ${cases.length} refused`);
});

test('an SVG shape that is only filled is closed, and a stroke stays as it is drawn',{skip},()=>{
  const ends=body=>{const at=[svg(body),place({physical:true})],lines=plain(page.KerfKiteSvg.parse(...at)),[own]=ask([['svg.parse',at]]);assert.ok(!('error' in own),own.error);
    return [lines,own.value].map(list=>list.map(line=>line.length+(line[0].join()===line.at(-1).join()?' closed':' open')).join());};
  for(const body of ['<path d="M1 1H9V9H1"/>','<polyline points="1,1 9,1 9,9 1,9" fill="red" stroke="none"/>','<path d="M1 1H9V9H1Z" fill="red" stroke="red"/>'])assert.deepEqual(ends(body),['5 closed','5 closed'],body);
  for(const body of ['<path d="M1 1H9V9H1" fill="none" stroke="red"/>','<path d="M1 1H9V9H1" stroke="red"/>'])assert.deepEqual(ends(body),['4 open','4 open'],body);
  assert.deepEqual(ends('<path d="M1 1H9"/>'),['2 open','2 open']);
});

test('SVG paths made at random are followed the same way',{skip},()=>{
  const r=random(7),cases=[],n=(a=0,b=60)=>+(a+(b-a)*r()).toFixed(3),pick=list=>list[Math.floor(r()*list.length)];
  const args={M:2,L:2,H:1,V:1,C:6,S:4,Q:4,T:2,Z:0};
  for(let i=0;i<150;i++){
    let d='M'+n()+' '+n();
    for(let k=0;k<8;k++){
      let c=pick('LHVCSQTAAZM');const low=r()<.5,v=()=>low?n(-15,15):n();
      d+=(low?c.toLowerCase():c)+(c==='A'?[n(0,20),n(0,20),n(-90,90),pick([0,1]),pick([0,1]),v(),v()]:Array.from({length:args[c]},v)).join(' ');
    }
    const move=pick(['',`rotate(${n(-180,180)})`,`scale(${n(.1,4)} ${n(-4,4)})`,`skewX(${n(-60,60)}) translate(${n()},${n()})`]);
    cases.push([svg(`<path transform="${move}" d="${d}"/>`),place({box:[0,0,n(5,200),n(5,200)]})]);
  }
  sameSvg(cases,3e-4);
});

test('SVG files that are not plain geometry are refused in the web editor\'s words',{skip},()=>{
  const bad=['<path clip-path="url(#trim)" d="M0 0 L1 1"/>','<use href="elsewhere.svg#a"/>','<defs><g id="a"><use href="#a"/></g></defs><use href="#a"/>','<path mask="url(#a)" d="M0 0 4 4"/>','<path d="M1 1 C2 3"/>',
    '<script/>','<style/>','<image/>','<path onclick="x" d="M0 0 1 1"/>','<a href="#b"/>','<path id="a"/><path id="a"/>','<text>hi</text>','<svg/>','<b:x xmlns:b="urn:b"/>','<path stroke-dasharray="1 2" d="M0 0 1 1"/>',
    '<path fill="url(#g)" d="M0 0 1 1"/>','<path style="font-size:3" d="M0 0 1 1"/>','<path style="fill" d="M0 0 1 1"/>','<path opacity="x" d="M0 0 1 1"/>','<rect width="-1" height="3"/>','<rect width="3" height="3" rx="-1"/>',
    '<rect width="10%" height="3"/>','<rect width="1em" height="3"/>','<circle r="-1"/>','<polygon points="1 2 3"/>','<path d="L1 1"/>','<path d="M1 1 X 3"/>','<path d="M0 0A1 1 0 2 0 3 3"/>','<path d="M0 0A-1 1 0 1 0 3 3"/>',
    '<path d="M0 0 1e13 1"/>','<path d="M0 0 1 1z 3 3"/>','<path transform="spin(3)" d="M0 0 1 1"/>','<path transform="rotate(1 2)" d="M0 0 1 1"/>','<path transform="scale(2" d="M0 0 1 1"/>','<path transform="scale(2) ," d="M0 0 1 1"/>',
    '<path transform="matrix(1)" d="M0 0 1 1"/>','<path transform="translate(1 2 3)" d="M0 0 1 1"/>','<path transform="skewX()" d="M0 0 1 1"/>','<use href="#none"/>','<use href="#"/>','',`<path d="M0 0${' 1 1'.repeat(111000)}"/>`,
    '<g>'.repeat(120)+'</g>'.repeat(120),'<path d="M0 0 1 1"/>'.repeat(3001),'<g/>'.repeat(20001),'<path d="M0 0C0 1e9 1 1e9 1 0"/>'];
  const whole=['<svg><path></svg>','<!DOCTYPE svg><svg/>','<?xml-stylesheet href="a"?><svg/>','<html/>','<svg xmlns="urn:x"/>','','hello','<svg><path d="M0 0 1 1" d="M0 0"/></svg>','<svg a:b="1"/>','<svg>&nbsp;</svg>','<svg/><svg/>','<svg a=1/>','<svg><![CDATA[x</svg>',
    svg('<path d="M0 0 1 1"/>','viewBox="0 0 0 1"'),svg('<path d="M0 0 1 1"/>','viewBox="0 0 1"'),svg('<path d="M0 0 1 1"/>','width="0"'),svg('<path d="M0 0 1 1"/>','viewBox="0 0 9 9" preserveAspectRatio="xMidYMid slice more"'),
    svg('<path d="M0 0 1 1"/>','viewBox="0 0 9 9" preserveAspectRatio="middle"')];
  const cases=[...bad.map(b=>svg(b)),...whole].map(text=>[text,place({physical:!/1e9/.test(text)})]);
  assert.equal(sameSvg(cases),cases.length);
  sameSvg([[svg('<path d="M0 0 60 40"/>'),place({bed:[80,400]})],[svg('<path d="M0 0 60 40"/>'),place({box:[-1,0,4,4]})],[svg('<path d="M0 0 61 40"/>'),place({physical:true})],['\uFEFF<?xml version="1.0" encoding="UTF-8"?>\n'+svg('<path d="M0 0 60 40"/>'),place()]]);
});

test('a drawing written as SVG is the web editor\'s file',{skip},()=>{
  const objects=[{name:'a',paths:[[[0,0],[10.25,1/3],[1e-7,-3]],[[5,5],[1200,.1+.2]]]},{name:'b',paths:[[[1,2],[3,4]]]}],width=300.5,height=180;
  const c={$:id=>({value:String({width,height}[id]??''),replaceChildren(){}}),NS:'http://www.w3.org/2000/svg',objects,task:f=>f,window:{studioReady:new Promise(()=>{})}};
  vm.createContext(c);vm.runInContext(source('transfer.js'),c);
  const [answer,none]=ask([['svg.write',[objects,width,height]],['svg.write',[[],1,1]]]);
  assert.equal(answer.value,c.artifact('svg').content);assert.equal(none.error,'Add artwork first');
});

test('LightBurn projects, libraries, device files and settings are read alike',{skip},()=>{
  const doc=(inner,attributes='')=>`<?xml version="1.0"?><LightBurnProject ${attributes}>${inner}</LightBurnProject>`;
  const cutting='<CutSetting type="Cut"><index Value="1"/><name Value="Outline"/><speed Value="8"/><maxPower Value="35"/><numPasses Value="2"/><priority Value="1"/></CutSetting><CutSetting type="Scan"><index Value="2"/><speed Value="100"/><maxPower Value="20"/><interval Value="0.1"/><angle Value="45"/><crossHatch Value="True"/><hide Value="1"/><doOutput Value="0"/></CutSetting><CutSetting type="Tool"><index Value="30"/></CutSetting><CutSetting><name Value="x"/></CutSetting>';
  const path=(v,p,more='')=>`<Shape Type="Path" ${more}><VertList>${v}</VertList><PrimList>${p}</PrimList></Shape>`;
  const projects=[
    doc('<CutSetting type="Cut"><index Value="1"/><name Value="Outline"/><speed Value="8"/><maxPower Value="35"/></CutSetting><Shape Type="Rect" CutIndex="1" W="30" H="18" Cr="3"><XForm>1 0 0 1 30 24</XForm></Shape>'),
    doc(cutting+'<Shape Type="Rect" CutIndex="2" W="30" H="18"/><Shape Type="Ellipse" CutIndex="30" Rx="20" Ry="8" Name="Oval"><XForm>.7 .7 -.7 .7 9 9</XForm></Shape><Shape Type="Ellipse" CutIndex="7" Rx="1" Ry="1"/><Shape Type="Bitmap"/><Shape/>','MirrorX="True"'),
    doc('<Shape Type="Group"><XForm>2 0 0 2 10 10</XForm><Children><Shape Type="Path" VertID="1" PrimID="2"><VertList>V0 0c0x0c0y3V4 0c1x4c1y3</VertList><PrimList>B0 1</PrimList></Shape><Shape Type="Path" VertID="1" PrimID="2"><XForm>1 0 0 1 0 1</XForm></Shape></Children></Shape>'),
    doc('<Shape Type="Path"><V vx="1" vy="2"/><V vx="4" vy="6"/><V vx="9" vy="6" c1x="5" c1y="20"/><P T="L" p0="0" p1="1"/><P T="B" p0="1" p1="2"/><P T="L" p0="2" p1="0"/><P T="L" p0="1" p1="2"/></Shape>'),
    doc(path('V0 0V5 0V5 5S','LineClosed')+path('V0 0V5e0 .5','LineOpen')+path('V0 0V5 0V5 5V9 9','L0 1L1 2L2 0L3 1')),
    doc('<Shape Type="Text" Str="Hi there"><XForm>1 0 0 1 5 5</XForm><BackupPath><VertList>V0 0V5 0</VertList><PrimList>L0 1</PrimList></BackupPath></Shape><Shape Type="Text"><BackupPath><XForm>2 0 0 2 1 1</XForm><VertList>V0 0V5 0</VertList><PrimList>L0 1</PrimList></BackupPath></Shape><Shape Type="Text"/><a><SubLayer/></a>'),
    '<LightBurnLibrary><Material name="Wood"><Entry Thickness="3" Desc="Score"><CutSetting type="Cut"><speed Value="10"/><maxPower Value="20"/></CutSetting><CutSetting type="Image"/></Entry></Material></LightBurnLibrary>',
    doc(path('V0 0V5 0','L0 99')),doc(path('V1 2','L0 99')),doc(path('0 0V1 2','L0 1')),doc(path('V0 0V1 2q','L0 1')),doc(path('V0 0V1 2','M0 1')),doc(path('V0 0V1 2','L0 1x')),doc(path('','LineClosed')),doc('<Shape Type="Path" VertID="9"/>'),
    doc('<Shape Type="Rect" W="0" H="2"/>'),doc('<Shape Type="Rect" W="2" H="2" Cr="-1"/>'),doc('<Shape Type="Rect" H="2"/>'),doc('<Shape Type="Rect" W="2" H="2"><XForm>1 2</XForm></Shape>'),doc('<Shape Type="Bitmap"/>'),doc(''),
    '<broken/>','<!DOCTYPE x><LightBurnProject/>','<LightBurnProject>',doc('<Shape Type="Group"><Children>'.repeat(70)+'</Children></Shape>'.repeat(70)),doc('<Shape Type="Ellipse" Rx="1" Ry="1"/>'.repeat(1001))];
  const cases=projects.flatMap(text=>[['a.lbrn2',text],['b.clb',text,{maxPower:255}]]);
  const device={DeviceList:[{Width:400,Height:'300',DisplayName:'Laser A',DefaultCutList:[{type:'Cut',name:'Card',speed:20,maxPower:'15',crossHatch:1},{type:'Image'}]},{Width:9000,Height:1},{Width:10,Height:10,Name:'B'},{Width:10,Height:10}],CutList:[{type:'Scan',speed:1,interval:.1,crossHatch:true,angle:9,extra:1},{name:'n'}]};
  cases.push(['x.LBDEV',JSON.stringify(device)],['x.lbprefs',JSON.stringify({CutList:device.CutList})],['x.lbprefs','{}'],['x.lbprefs','{'],['x.lbdev','{"DeviceList":[{"Width":"a","Height":1}]}'],['x.lbdev','{"CutList":[{"type":"Cut","speed":"fast"}]}'],
    ['a.lbset','$130=400\r\n$131 = 300.5 (mm)\n$30=1000\n $132=x\n$1300=3'],['a.settings','$130=400'],['a.settings','$130=4000\n$131=2'],['a.lbrn',projects[0],{maxPower:0}],['a.lbrn',projects[0],{maxPower:100001}],['a.lbrn',projects[0],{maxPower:null}]);
  // An object's members have no order here, so neither have the warnings about them.
  const sorted=r=>{if(r)r.warnings.sort();return r;};
  const answers=ask(cases.map(args=>['lightburn.read',args]));
  answers.forEach((answer,i)=>{
    let want;try{want=sorted(plain(page.CNCLightBurn.read(...cases[i])));}catch(e){want=e.message;}
    if(typeof want==='string'){assert.ok('error' in answer,`lightburn ${i}: ${want}`);if(!/XML|JSON|Unexpected|undefined|iterable/.test(want))assert.equal(answer.error,want);}
    else{assert.ok(!('error' in answer),`lightburn ${i}: ${answer.error}`);near(sorted(answer.value),want,1e-9,`lightburn ${i}`);}
  });
});

// ---- the project's panels, run without their page.
const element=()=>{const node={value:'',style:{},dataset:{},childNodes:[],files:[],options:[],hidden:false,checked:false,append(...v){this.childNodes.push(...v);},prepend(){},before(){},after(){},replaceChildren(...v){this.childNodes=v;},setAttribute(){},removeAttribute(){},addEventListener(){},querySelector:()=>null,querySelectorAll:()=>[],click(){}};
  Object.defineProperty(node,'selectedIndex',{get:()=>0});Object.defineProperty(node,'valueAsNumber',{get(){return Number(this.value);}});return node;};
function panel(file,project,more){
  const elements=new Map(),$=id=>{if(!elements.has(id))elements.set(id,element());return elements.get(id);};let made=0;
  $('mode').value=project.settings.mode;
  const c={$,offline:false,NS:'',console,structuredClone,TextEncoder,TextDecoder,File:class{constructor(parts,name){this.name=name;this.size=1;this.body=parts.join('');}async text(){return this.body;}},Option:function(){return element();},Event:function(){},
    document:{createElement:element,createElementNS:element},task:f=>async(...a)=>f(...a),crypto:{randomUUID:()=>'id-'+made++},objects:structuredClone(project.objects),selected:-1,projectExtras:structuredClone(project.extras),addEventListener(){},dispatchEvent(){},
    modeUI(){},invalidate(){},draw(){},message(){},CNCProjects:{document:()=>({})},...more};
  c.window=c;vm.createContext(c);c.CNCDesignLayers={...Layers,layers:()=>Layers.catalog(c.projectExtras.designLayers)};
  vm.runInContext(source(file).replaceAll("'use strict';",'').replace('let draft=null,revision=0;','let draft=globalThis.reviewed??null,revision=0;')+'\n;globalThis.now=()=>({objects,extras:projectExtras});',c);
  c.result=()=>{const {objects,extras}=c.now();return plain({objects,extras,settings:{...project.settings,mode:$('mode').value}});};
  return c;
}
const ids=(prefix,count)=>Array.from({length:count},(_,i)=>prefix+'id'+i);
const row=(id,change={})=>({id,name:id,color:'#176a9a',visible:true,output:true,settings:{},...change});
const line=[[1,1],[9,9]];

test('a reviewed import adds the same layers, objects and set-ups',{skip},async()=>{
  const draft=change=>({objects:[{name:'a',paths:[line],sourceLayer:'1',powers:[[1,.5]]},{name:'b',paths:[line],sourceLayer:2},{name:'c',paths:[line]}],layers:[{key:1,name:'Cut',color:'#ff0000',output:false,settings:{feed:480}},{key:'unused',visible:false}],presets:[{name:'p',settings:{feed:3}},{name:'q',mode:'pen',settings:{}}],devices:[{name:'d',width:4,height:5}],warnings:[],mode:'laser',...change});
  const empty={objects:[],settings:{mode:'router',width:9},extras:{}},busy={objects:[{name:'x',paths:[line]}],settings:{mode:'router'},extras:{designLayers:[row('default'),row('two')],importSetups:[{name:'old',kind:'device'}],other:1}};
  const many=n=>Array.from({length:n},(_,i)=>({key:'k'+i,name:'n'}));
  const drafts=[draft({}),draft({mode:'plasma'}),draft({layers:[]}),draft({objects:[],layers:[],mode:'laser'}),draft({layers:many(62)}),draft({layers:many(60)}),draft({layers:[{key:1,name:'   '}]}),draft({layers:[{key:1,color:'red'}]}),draft({layers:[{key:1,name:'n'.repeat(200)}]}),
    draft({objects:Array.from({length:1001},()=>({name:'a',paths:[line]}))}),draft({objects:[{name:'a',paths:[[[0,0],[2001,0]]]}]}),draft({presets:Array.from({length:4000},()=>({name:'p',settings:{}}))})];
  const cases=[],wants=[];
  for(const project of [empty,busy])for(const one of drafts){
    const c=panel('interchange.js',project,{CNCLightBurn:{read:()=>structuredClone(one)}});let want;
    c.$('exchange-source-file').files=[new c.File(['x'],'a.lbrn2')];
    try{await c.$('import-inspect').onclick();await c.$('import-commit').onclick();want=c.result();}catch(e){want=e.message;}
    cases.push(['interchange.add',[project,one,ids('import_',80)]]);wants.push(want);
  }
  ask(cases).forEach((answer,i)=>{
    if(typeof wants[i]==='string')assert.equal(answer.error,wants[i],`draft ${i}`);
    else{assert.ok(!('error' in answer),`draft ${i}: ${answer.error}`);near(answer.value,wants[i],1e-12,`draft ${i}`);}
  });
  assert.ok(wants.some(w=>typeof w==='string')&&wants.some(w=>typeof w!=='string'));
});

// The panel's fields; the width of cut shows what a V-bit cuts.
const values=change=>({side:'top',cornerX:5,cornerY:7.5,width:300,height:180,registered:null,kind:'v',tip:.1,angle:30,depth:.1,toolWidth:.2,passes:1,overlapPercent:20,arcTolerance:.005,direction:'climb',clip:false,units:'',zeros:'',integer:null,decimal:null,
  drillDepth:1.8,cutter:1.5,cutDepth:1.8,cutStep:.6,peck:0,pointAngle:118,...change});
const square=(x,y,s)=>[[x,y],[x+s,y],[x+s,y+s],[x,y+s],[x,y]];
const answer=change=>({side:'top',offset:[-95,115.1234567],mirror_x:null,bounds:[5,5,45,35],warnings:[],
  copper:{tool_width:.15359,islands:2,path_count:2,unreachable_count:1,unreachable:[{at:[20,20],gap:.12,between:[[1,2]]},{at:[2,3],gap:null}],layer:{units:'mm',file_function:'Copper,L1,Top',counts:{flash:2,line:1,arc:0,region:0}},operations:[{paths:[square(10,10,5)]},{paths:[square(20,10,5)]}],warnings:['w']},
  outline:{paths:[square(5,5,30),square(12,12,2)],bounds:[5,5,35,35],warnings:['two loops']},
  drill:{groups:[{tool_diameter:.4,holes:2},{tool_diameter:.8,holes:1}],operations:[{tool_diameter:.4,paths:[[[10,30],[10,30]],[[15.5,29.75],[15.5,29.75]]]},{tool_diameter:.8,paths:[[[25,25],[25,25]]]}],slots:[{diameter:1.2,points:[[30,10],[34,10]]},{diameter:1,points:[[17,6],[17,10]]}],
    interpretation:{units:'mm',units_from:'header',integer:3,decimal:3,digits_from:'default',omitted_zeros:'leading',zeros_from:'header'},warnings:['state it']},...change});

test('a circuit board\'s request, plan and record are the web editor\'s',{skip},()=>{
  same('pcb.vBitWidth',[[.1,30,.1],[.2,90,.05],[0,60,.1],[.1,30,0],[.1,180,.1],[-1,30,.1],[null,30,.1],['0.1',30,.1]],Pcb.vBitWidth);
  same('pcb.holeCircle',[[1,2,3],[10.5,-3,.8]],Pcb.holeCircle);
  const files={copper:'G04*',outline:'G04*',drill:'M48'},registered={offset:[-95,115],outline_bounds:[5,5,45,35]};
  const changes=[{},{kind:'width',toolWidth:.25,passes:3,overlapPercent:35,direction:'conventional',clip:true,units:'inch',zeros:'trailing',integer:2,decimal:4},{cornerY:null},{side:'left'},{angle:5},{depth:null},{passes:1.5},{passes:51},{overlapPercent:95},{integer:3},{integer:0,decimal:2},{decimal:0,integer:1},
    {registered},{registered,side:'bottom'},{registered:{offset:[1,2],outline_bounds:null},side:'bottom'},{kind:'laser'},{width:0},{arcTolerance:1},{clip:true},{toolWidth:0,kind:'width'},{tip:null,depth:null}];
  const some=[files,{copper:'G04*',outline:'',drill:null},{drill:'M48'},{outline:'x'},{},{copper:3}];
  same('pcb.request',some.flatMap(f=>changes.map(c=>[f,values(c)])),Pcb.request);
  const large='x'.repeat(3*1024*1024);
  same('pcb.request',[[{copper:large,outline:large,drill:large},values()],[{copper:'x'.repeat(4*1024*1024+1)},values()]],Pcb.request);
  const read=[answer().drill.interpretation,{units:'inch',units_from:'request',digits_from:'decimal points',zeros_from:'decimal points'},{units:'mm',units_from:'comment',digits_from:'unused',zeros_from:'default'}];
  same('pcb.formatText',read.map(i=>[i]),Pcb.formatText);same('pcb.formatGuessed',read.map(i=>[i]),Pcb.formatGuessed);
  const answers=[answer(),answer({side:'bottom',mirror_x:25,drill:null,outline:null}),answer({copper:null,bounds:null,warnings:['z']}),answer({copper:{...answer().copper,operations:[answer().copper.operations[0]]},outline:{...answer().outline,paths:[square(0,0,9)]},drill:{...answer().drill,slots:[]}})];
  same('pcb.summary',answers.map(a=>[a]),Pcb.summary);same('pcb.warnings',answers.map(a=>[a]),Pcb.warnings);
  same('pcb.plan',answers.flatMap(a=>[{},{firstTool:4,kind:'width'},{drillDepth:null},{cutter:0},{cutStep:0},{peck:.5,pointAngle:0,cutStep:9}].map(c=>[a,values(c)])),Pcb.plan);
  same('pcb.record',answers.map(a=>[a,['pcb_a','pcb_b']]),Pcb.record);
});

test('a reviewed board is added as the web editor adds it',{skip},async()=>{
  const router={objects:[],settings:{mode:'router'},extras:{}},laser={objects:[],settings:{mode:'laser'},extras:{}},used={objects:[{name:'x',paths:[line]}],settings:{mode:'laser'},extras:{}};
  const second={objects:[{name:'x',paths:[line]}],settings:{mode:'router'},extras:{designLayers:[row('default'),row('two')],pcbBoards:[{side:'top',layers:['two']}],other:2}},full={...second,extras:{pcbBoards:Array.from({length:8},()=>({layers:[]}))}};
  const crowded={...second,extras:{designLayers:Array.from({length:61},(_,i)=>row(i?'r'+i:'default'))}},far=answer({outline:{...answer().outline,paths:[[[0,0],[2001,0]]]}});
  const huge=answer({outline:{...answer().outline,paths:Array.from({length:3001},()=>line)}}),cases=[],wants=[];
  for(const project of [router,laser,used,second,full,crowded])for(const one of [answer(),answer({side:'bottom',mirror_x:25,drill:null,outline:null}),far,huge]){
    const staged=Pcb.plan(one,values()),c=panel('pcb-import.js',project,{KerfKitePcb:Pcb,svgNode:element,drawingPath:()=>'',reviewed:{answer:one,staged}});let want;
    try{await c.$('pcb-commit').onclick();want=c.result();}catch(e){want=e.message;}
    cases.push(['pcb.add',[project,one,plain(staged),ids('pcb_',9)]]);wants.push(want);
  }
  ask(cases).forEach((got,i)=>{
    if(typeof wants[i]==='string')assert.equal(got.error,wants[i],`board ${i}`);
    else{assert.ok(!('error' in got),`board ${i}: ${got.error}`);near(got.value,wants[i],1e-12,`board ${i}`);}
  });
  assert.ok(wants.some(w=>typeof w==='string')&&wants.some(w=>typeof w!=='string'));
});

test('the library keeps a project and five earlier saves as the web editor does',{skip},()=>{
  const document=(name,more={})=>({format:'pi-cnc-studio/1',settings:{},objects:[{name,paths:[]}],metadata:{name,customer:'A',...more},extras:{}}),time=i=>`2026-01-0${i+1}T00:00:00.000Z`;
  let stored=null;
  for(let i=0;i<8;i++){
    const [made]=ask([['projects.save',[stored,document('Part '+i,stored?{id:'a1',created:stored.document.metadata.created}:{}),'a1',time(i),false]]]);stored=made.value;
    assert.deepEqual(stored.document.metadata,{name:'Part '+i,customer:'A',id:'a1',created:time(0),modified:time(i)});
    assert.deepEqual(stored.revisions.map(r=>r.document.metadata.name),Array.from({length:Math.min(i,5)},(_,k)=>'Part '+(i-1-k)));
  }
  const again=structuredClone(stored.document),[held]=ask([['projects.save',[stored,again,'a1',time(8),false]]]);  // as it was: no earlier save is pushed out
  assert.equal(held.value.saved,time(8));assert.deepEqual(held.value.revisions,stored.revisions);
  const [copy,summary]=ask([['projects.save',[null,document('  ',{id:'a1',created:time(0)}),'b2',time(9),true]],['projects.summary',[stored]]]);
  assert.deepEqual(copy.value.document.metadata,{name:'Untitled project copy',customer:'A',id:'b2',created:time(9),modified:time(9)});
  assert.deepEqual(summary.value,{id:'a1',name:'Part 7',saved:time(7),revisions:[6,5,4,3,2].map(time)});
  const rows=[summary.value,{id:'b2',name:'Gear',saved:time(8),revisions:[]},{id:'c3',name:'apart',saved:'',revisions:[]},{name:'no id'}];
  const [all,some]=ask([['projects.list',[rows,'']],['projects.list',[rows,'PART']]]);
  assert.deepEqual(all.value.map(r=>r.id),['b2','a1','c3']);assert.deepEqual(some.value.map(r=>r.id),['a1','c3']);
  const long='x'.repeat(120);same('projects.name',[[null],[{}],[{metadata:{name:3}}],[{metadata:{name:'  '}}],[{metadata:{name:long}}],[{metadata:{name:' a '}}]],d=>{const n=d?.metadata?.name;return typeof n==='string'&&n.trim()?n.trim().slice(0,100):'Untitled project';});
});
