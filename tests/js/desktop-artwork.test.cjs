/* The desktop editor's lettering, labels, laser images, tracing and template library against the web editor's own
   modules, over generated cases. */
const test=require('node:test');
const assert=require('node:assert/strict');
const fs=require('node:fs'),path=require('node:path'),vm=require('node:vm');
const {ask,near,same,skip}=require('./desktop-functions.cjs');
const root=path.join(__dirname,'..','..'),web=path.join(root,'studio','static'),own=path.join(root,'native','desktop','artwork');
const read=name=>fs.readFileSync(path.join(web,name),'utf8');
const layout=require(path.join(web,'text-tool.js')),strokes=require(path.join(web,'stroke-font.js'));
const workshop=require(path.join(web,'laser-workshop.js')),trace=require(path.join(web,'camera-trace.js'));
const {templates,normalize}=require(path.join(web,'templates.js'));
const plain=value=>JSON.parse(JSON.stringify(value));

// The same random numbers each time.
let state=20261223;
const random=()=>{state=(state*1103515245+12345)%2147483648;return state/2147483648;};
const between=(low,high)=>low+(high-low)*random(),whole=(low,high)=>Math.floor(between(low,high+1)),pick=list=>list[whole(0,list.length-1)];
const many=(count,make)=>Array.from({length:count},(_,i)=>make(i));

// text-tool.js reads its fields from the page: its functions are cut out and given fields here.
const fields={};
const text=(()=>{
  const cut=(source,from,to)=>{const start=source.indexOf(from),end=source.indexOf(to,start);assert.ok(start>=0&&end>start,from);return source.slice(start,end);};
  const tool=read('text-tool.js'),scope=vm.createContext({TextEncoder,TextDecoder,atob,console:{warn(){}},CNCTextLayout:layout,KerfStrokeFont:strokes,$:id=>({value:fields[id]})});
  for(const name of ['vendor/opentype.min.js','vendor/fonts.js'])vm.runInContext(read(name),scope);
  vm.runInContext(cut(read('app.js'),'function bounds(','\n}\n')+'\n}\n'+cut(tool,'const parsedFonts=','const bezierPanel=')+cut(tool,'function textObject(','function readTextObject(')+
    ';globalThis.tool={textGeometry,textObject,textKeys,textFont,fontOutline,flattenLetters,letteringPaths,fonts:Object.keys(CNCFonts)};',scope);
  return scope.tool;
})();
const fontFile=name=>name===strokes.name?'':path.join(own,'fonts',name+'.ttf');
const defaults={textValue:'Workshop',textFont:'Lora',textSize:'15',textSpacing:'0',textRotation:'0',textTilt:'0',textDepth:'1',textCurve:'10',textLayout:'straight',
  textBezierMode:'symmetric',textBezierC1X:'33.333333333333336',textBezierC1Y:'10',textBezierC2X:'66.66666666666667',textBezierC2Y:'10',width:'2000',height:'2000'};
const geometry=(settings,file,x,y)=>{Object.assign(fields,defaults,settings);return text.textGeometry(fields.textValue,x,y);};
const textCases=(name,cases)=>same(name,cases.map(({x=20,y=20,...settings})=>[{...settings},fontFile(settings.textFont||'Lora'),x,y,Number(settings.width||2000),Number(settings.height||2000)]),
  name==='text.object'?(settings,file,x,y)=>{geometry(settings,file,x,y);return text.textObject(fields.textValue,x,y);}:geometry,1e-9);

test('the fonts are the web editor\'s own files',{skip},()=>{
  const scope=vm.createContext({});vm.runInContext(read('vendor/fonts.js'),scope);
  for(const [name,bytes] of Object.entries(scope.CNCFonts))assert.ok(Buffer.from(bytes,'base64').equals(fs.readFileSync(fontFile(name))),name);
});
test('every character of every bundled font has the same outline, point for point',{skip},()=>{
  for(const name of text.fonts){
    fields.textFont=name;
    const map=text.textFont().tables.cmap.glyphIndexMap,all=Object.keys(map).map(Number).filter(c=>map[c]&&c>32&&(c<0xd800||c>0xdfff));
    assert.ok(all.length>500,name);
    const lines=[];
    for(let i=0;i<all.length;i+=20)lines.push([String.fromCodePoint(...all.slice(i,i+20)),fontFile(name),pick([1,7.3,40,200]),pick([0,0.4,-1])]);
    same('text.letters',lines,(value,file,size,spacing)=>text.letteringPaths(value,size,spacing),1e-11);
  }
});
test('an outline whose font leaves the last side to be understood is closed',()=>{
  // As opentype.js gives the letters of an OpenType font with PostScript outlines: no Z, here two triangles.
  const line=(type,x,y)=>({type,x,y}),paths=plain(text.flattenLetters([line('M',0,0),line('L',4,0),line('L',4,-3),line('M',5,0),line('L',9,0),line('L',9,-3),line('L',5,0)]));
  assert.deepEqual(paths,[[[0,0],[4,0],[4,3],[0,0]],[[5,0],[9,0],[9,3],[5,0]]].map(path=>path.map(([x,y])=>[x,y||0])));
});
test('letters drawn with contours over one another come out as one outline',{skip},()=>{
  const round=(paths,x,y)=>{let times=0,met=0;for(const path of paths)for(let i=1;i<path.length;i++){const [a,b]=path[i-1],[c,d]=path[i];if((b>y)!==(d>y)&&a+(y-b)/(d-b)*(c-a)>x){times+=d>b?1:-1;met++;}}return [times,met];};
  let overlaps=0;
  for(const name of text.fonts){
    fields.textFont=name;
    const drawn=[...'AKMRWabdeghkpqx348#&$ØøŁ'];
    ask(drawn.map(letter=>['text.letters',[letter,fontFile(name),30,0]])).forEach(({value},i)=>{
      const raw=plain(text.flattenLetters(text.fontOutline(text.textFont(),drawn[i],30))),all=raw.flat(),xs=all.map(p=>p[0]),ys=all.map(p=>p[1]);
      const left=Math.min(...xs),bottom=Math.min(...ys),wide=Math.max(...xs)-left,high=Math.max(...ys)-bottom;
      for(let k=0;k<300;k++){
        const x=left+random()*wide,y=bottom+random()*high,[times]=round(raw,x,y);
        if(Math.abs(times)>1)overlaps++;
        // What machining takes for the inside, crossed an odd number of times, is all of the letter and nothing else.
        assert.equal(round(value,x,y)[1]%2,times?1:0,`${name} ${drawn[i]} at ${x}, ${y}`);
      }
    });
  }
  assert.ok(overlaps>30,`${overlaps} places lie in more than one contour`);
});
test('kerned words, accents and characters a font lacks',{skip},()=>{
  const words=['AVATAR To. Wa, Ty LT','Ýou fjord “quoted”','Tomorrow, 1/2 & “fi”','a','WAVE\ttab','Ω≈ç√','水','😀','A\u00a0V','xʻx','Größe §12','ĄŻ ŁT Ťv'];
  for(const name of [...text.fonts,strokes.name]){
    fields.textFont=name;
    same('text.letters',words.flatMap(word=>[[word,fontFile(name),12,0],[word,fontFile(name),25.4,1.25]]),(value,file,size,spacing)=>text.letteringPaths(value,size,spacing),1e-11);
  }
  const letters='AVTYWLPFaeovwy.,-"';  // every pair of these
  for(const name of text.fonts){
    fields.textFont=name;
    same('text.letters',[...letters].map(a=>[[...letters].map(b=>a+b).join(''),fontFile(name),30,0]),(value,file,size,spacing)=>text.letteringPaths(value,size,spacing),1e-11);
  }
});
test('the text tool\'s layouts, turns and depths',{skip},()=>{
  const names=[...text.fonts,strokes.name];
  textCases('text.geometry',many(160,()=>({textValue:pick(['Workshop','AV','Knob 7','Two words','O.','-']),textFont:pick(names),textSize:String(pick([1,4.5,15,33])),textSpacing:String(pick([0,0,1.5,-.5])),
    textRotation:String(pick([0,0,30,-90,200.5])),textTilt:String(pick([0,0,10,-12,35])),textDepth:String(pick([1,.01,3.2])),textCurve:String(pick([0,10,-25])),
    textLayout:pick(['straight','vertical','bezier']),textBezierMode:pick(['symmetric','custom']),textBezierC1X:String(pick([10,33.3,-20])),textBezierC1Y:String(pick([0,40,-12.5])),
    textBezierC2X:String(pick([70,66,130])),textBezierC2Y:String(pick([5,-20])),x:pick([0,20,7.25]),y:pick([0,20,99])})));
});
test('text that cannot be made is refused as the web editor refuses it',{skip},()=>{
  textCases('text.geometry',[{textValue:''},{textValue:'   '},{textValue:'x'.repeat(121)},{textValue:'x'.repeat(120),textSize:'2'},{textSize:'0.5'},{textSize:'201'},{textSize:''},{textSize:'abc'},{textSpacing:'51'},
    {textDepth:'0'},{textDepth:'51'},{textTilt:'81'},{textTilt:'80',textSize:'5'},{textTilt:'80',textSize:'100'},{textRotation:'x'},{textValue:'שלום'},{textValue:'سلام'},{textCurve:''},{textCurve:'3000',textLayout:'bezier'},
    {textLayout:'bezier',textBezierMode:'custom',textBezierC1X:'0',textBezierC1Y:'0'},{textLayout:'bezier',textBezierMode:'custom',textBezierC1X:'-101'},{textLayout:'bezier',textBezierMode:'other'},
    {textLayout:'bezier',textValue:'|',textFont:strokes.name},{textValue:'é',textFont:strokes.name},{textValue:'a b',textLayout:'vertical'}]);
  textCases('text.object',[{},{width:'50'},{height:'22'},{x:-1},{y:-0.5},{x:0,y:0,textFont:strokes.name,textValue:'PART-017'}]);
});
test('the single-line face and the baseline curves',{skip},()=>{
  same('text.strokes',[...many(94,i=>[String.fromCharCode(33+i),6,0]),['A A',6,1],['水',5,0],['',5,0],['A',0,0],['A',-1,0],['Part 7',11.3,-.7]],strokes.paths,1e-12);
  const options=()=>({mode:pick(['symmetric','custom']),rise:pick([0,12,-8]),c1x:between(-100,200),c1y:between(-60,60),c2x:between(-100,200),c2y:between(-60,60)});
  const curves=[...many(60,()=>[between(.1,2000),options()]),[0,{}],[2001,{}],[100,{mode:'other'}],[100,{mode:'custom',c1x:0,c1y:0,c2x:60,c2y:10}],[100,{mode:'custom',c1x:100,c1y:0,c2x:0,c2y:0}],
    [100,{mode:'custom',c1x:-101}],[100,{mode:'custom',c2y:2001}],[100,{rise:2001}],[100,{}]];
  same('text.baseline',curves,layout.baseline,1e-12);
  same('text.curveBounds',many(60,()=>[layout.baseline(100,options())]),layout.curveBounds,1e-10);
  const line=()=>many(whole(2,9),()=>[between(-5,90),between(-9,9)]);
  same('text.warp',[...many(60,()=>[many(whole(1,4),line),options()]),[[],{}],[[[[0,0],[0,1]]],{}],[[[[0,0]]],{}],[[[[0,0],[10001,1]]],{}]],layout.warp,1e-10);
});

const labels=(()=>{const scope=vm.createContext({TextEncoder});for(const name of ['vendor/qrcodegen.js','production-labels.js','pairing-qr.js'])vm.runInContext(read(name),scope);return scope;})();
test('serial numbers and Code 39',{skip},()=>{
  const {sequence,code39}=labels.KerfLabels;
  same('labels.sequence',[['K-{n}',3,7,2,3],['K',2,0,1,2],['K',1,0,1,2],['{n}/{n}',5,99999999,99999999,8],['',1,1,1,1],['  ',1,1,1,1],['x'.repeat(121),1,1,1,1],['é{n}',101,1,1,1],['{n}',0,1,1,1],['{n}',1.5,1,1,1],
    ['{n}',2,-1,1,1],['{n}',2,1,0,1],['{n}',2,1,1,9],['{n}',2,1,1,0]],sequence);
  const allowed='0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ .$+/%-';
  same('labels.code39',[[allowed],['a'],[''],['*'],['A'.repeat(64)],['A'.repeat(65)],['É'],...many(40,()=>[many(whole(1,30),()=>pick([...allowed])).join('')])],code39);
});
test('QR symbols of every kind and size are the web editor\'s, module for module',{skip},()=>{
  const {qr}=labels.KerfLabels,characters='abcXYZ019 -:/?&=.%é水😀';
  same('labels.qr',[['Gear-17'],[''],['7'],['0123456789'],['PART 017'],['A'.repeat(160)],['a'.repeat(160)],['a'.repeat(161)],['é'.repeat(80)],['é'.repeat(81)],['A\nB'],
    ...many(120,()=>[many(whole(1,50),()=>pick([...characters])).join('')])],qr);
  // Longer than a label, as phone pairing needs: all versions up to 40.
  const {QrCode}=labels.qrcodegen,encode=value=>{const code=QrCode.encodeText(value,QrCode.Ecc.MEDIUM);return many(code.size,y=>many(code.size,x=>code.getModule(x,y)));};
  const size=n=>['a','A','7'].map(letter=>[many(n,i=>letter==='a'?String.fromCharCode(97+i%26):letter==='A'?String.fromCharCode(65+i%26):String(i%10)).join('')]);
  same('qr.modules',[60,130,200,290,400,620,900,1200,1500,1900,2300,2334,3300].flatMap(size),encode);
  const link='https://192.168.1.20:8766/#token=kT3vYw0Qm1x_Zr8N-5sHc2LbJ7dUeGfPaVo4iWq9XyA&fp='+'ab'.repeat(32);
  same('qr.modules',[[link]],value=>labels.KerfPairingQr.modules(value));
});
test('symbols as engraving lines',{skip},()=>{
  const {engrave,qr,code39}=labels.KerfLabels,symbols=[qr('Gear-17'),code39('K-1')].map(plain);
  same('labels.engrave',[...many(40,()=>[pick(symbols),pick([.1,.8,1,5]),pick([.025,.05,.2]),pick([1,12,100]),between(0,50),between(0,50),3000]),
    [symbols[0],1,.25,10,0,0,8],[symbols[0],6,.2,10,0,0,3000],[symbols[1],1,.6,10,0,0,3000],[symbols[1],1,.02,10,0,0,3000],[symbols[1],1,.2,101,0,0,3000]],engrave,1e-12);
});

const raster={x:2,y:3,width:12,height:8,interval:.5,overscan:1.5,brightness:0,contrast:0,gamma:1,threshold:50,slices:4,style:'gray',mask:'none',invert:false,crop:{left:0,top:0,right:0,bottom:0}};
test('laser images: sampling, power, masks, dithering and slices',{skip},()=>{
  same('raster.sourceRect',[[500,200,{left:10,right:30,top:25,bottom:0}],[500,200,{left:75,right:25,top:0,bottom:0}],[9,9,{left:100,right:0,top:0,bottom:0}],[9,9,{left:-1,right:0,top:0,bottom:0}]],workshop.sourceRect);
  same('raster.scanSize',[[raster],[{...raster,width:2000,height:2000,interval:.1}],[{...raster,interval:.04}],[{...raster,overscan:51}],[{...raster,width:0}],[{...raster,width:5,height:1500,interval:.5}],[{...raster,width:7.3,interval:.7}]],workshop.scanSize);
  const outer=[[2,3],[13,3],[14,11],[3,10],[2,3]],hole=[[5,5],[8,5],[8,9],[5,8],[5,5]];
  const powers=many(60,i=>{
    const options={...raster,brightness:pick([0,0,25,-40]),contrast:pick([0,0,50,-100,100]),gamma:pick([1,.4,2.2]),threshold:pick([50,30,0,100]),style:pick(['gray','threshold','dither','sliced']),
      mask:pick(['none','ellipse','selection']),invert:random()<.4,contours:[outer,hole]};
    const [cols,rows]=workshop.scanSize(options),grey=i%2;
    return [many(cols*rows,()=>{const v=whole(0,255);return grey?[v,v,v,255]:[v,whole(0,255),whole(0,255),pick([0,255,255,90])];}).flat(),options];
  });
  const refused=[{style:'other'},{mask:'other'},{gamma:0},{contrast:101},{threshold:-1},{mask:'selection',contours:[]},{mask:'selection',contours:[[[0,0],[1,0],[1,1]]]},{mask:'selection',contours:[[[0,0],[1,0],[1,1],[0,1]]]}];
  same('raster.powerMap',[...powers,[[0,0,0,255],raster],...refused.map(change=>[powers[1][0],{...raster,...change}])],(pixels,options)=>{const map=workshop.powerMap(pixels,options);return {...map,values:Array.from(map.values)};},1e-12);
  const maps=powers.slice(0,30).map(([pixels,options])=>{const {cols,rows,values}=workshop.powerMap(pixels,options);return [{cols,rows,values:Array.from(values)},{...options,overscan:pick([0,1.5]),slices:pick([2,5,64])}];});
  same('raster.scanPaths',maps,workshop.scanPaths,1e-12);
  same('raster.slicedPaths',[...maps,[{cols:2,rows:1,values:[0,0]},raster],[maps[0][0],{...raster,slices:1}],[maps[0][0],{...raster,slices:2.5}]],workshop.slicedPaths,1e-12);
});
test('an image is sampled whole, and averaged when it is made smaller',{skip},()=>{
  const pixels=many(6*4,i=>[i*10,255-i*10,i%2*255,255]).flat();
  const [asIs,half,crop,clear]=ask([['raster.resample',[pixels,6,4,[0,0,6,4],6,4]],['raster.resample',[many(16,i=>[i%2*200,0,0,255]).flat(),4,4,[0,0,4,4],2,2]],['raster.resample',[pixels,6,4,[2,1,1,1],3,3]],
    ['raster.resample',[[255,0,0,255,0,0,255,0],2,1,[0,0,2,1],1,1]]]).map(answer=>answer.value);
  assert.deepEqual(asIs,pixels);
  for(let i=0;i<4;i++)assert.ok(half[i*4]>60&&half[i*4]<140&&half[i*4+3]===255,String(half));
  for(let i=0;i<9;i++)assert.deepEqual(crop.slice(i*4,i*4+4),pixels.slice(32,36));  // nothing of what was cut off
  assert.deepEqual(clear,[255,0,0,128]);  // what is clear has no colour to give
});
test('the material test grid',{skip},()=>{
  const grid={x:1,y:2,rows:2,cols:3,size:4,gap:1,feedMin:300,feedMax:700,powerMin:20,powerMax:60,maxS:1000,pattern:'outline',interval:.5,bedWidth:200,bedHeight:100};
  same('raster.materialGrid',[[grid],...many(60,()=>[{...grid,rows:whole(2,5),cols:whole(2,7),size:pick([4,2.5]),feedMin:between(1,400),feedMax:between(400,9000),powerMin:between(1,30),powerMax:between(30,100),maxS:pick([255,1000,1023]),pattern:pick(['outline','hatch']),interval:pick([.5,.31,1])}]),
    ...[{x:199},{rows:11},{rows:2.5},{feedMax:300},{powerMin:60},{powerMin:.01,maxS:255},{pattern:'other'},{pattern:'hatch',interval:.05,rows:10,cols:10,size:4},{pattern:'hatch',interval:.01},{maxS:.5},{gap:0},{x:-1},{feedMin:800}].map(change=>[{...grid,...change}])],workshop.materialGrid,1e-12);
});

test('tracing: thresholds, outlines, centrelines and their place',{skip},()=>{
  const list=run=>(...args)=>Array.from(run(...args));
  same('trace.threshold',[...many(30,()=>{const w=whole(1,12),h=whole(1,9);return [many(w*h*4,()=>whole(0,255)),w,h,pick([128,0,255,90.5]),random()<.5];}),[[1,2,3,4],2,1,128,false],[[1,2,3,4],1,1,256,false]],list(trace.threshold));
  const masks=[...many(512,i=>[many(9,k=>i>>k&1),3,3]),...many(60,()=>{const w=whole(1,40),h=whole(1,40),full=pick([.2,.5,.8]);return [many(w*h,()=>random()<full?1:0),w,h];}),
    ...many(20,()=>{const w=60,h=50,cells=new Array(w*h).fill(0);for(let n=whole(1,6);n--;){const x=whole(0,45),y=whole(0,40),a=whole(2,14),b=whole(2,9),on=n%3?1:0;for(let j=y;j<Math.min(h,y+b);j++)for(let i=x;i<Math.min(w,x+a);i++)cells[j*w+i]=on;}return [cells,w,h];})];
  for(const [name,run] of [['trace.contours',trace.contours],['trace.centerlines',trace.centerlines]])
    same(name,[...masks.map((mask,i)=>[...mask,[0,4,10][i%3]]),[[1],1,1,-1],[[1],1,1,1001],[[1],2,1,0]],run);
  const noise=many(384*384,i=>(i%384+Math.floor(i/384))%2);
  same('trace.contours',[[noise,384,384,0]],trace.contours);
  same('trace.centerlines',[[noise,384,384,0]],trace.centerlines);
  same('trace.mapPaths',[[[[[0,0],[4,0],[4,3]]],4,3,100,60,10,20],[[],1,1,-2,3,0,0],[[],1,1,2001,3,0,0],[[],1,1,2,3,-1,0]],trace.mapPaths);
});

const packed=path.join(own,'data','templates.bin');
test('the packed catalogue is the web editor\'s, every template to 1/20000 of its size',{skip},()=>{
  const all=ask([['templates.list',[packed]],...templates.map((_,i)=>['templates.paths',[packed,i]])]).map(answer=>answer.value);
  assert.ok(templates.length>=1768);
  near(all[0],templates.map(t=>[t.id,t.name,t.category,t.aspect]),1e-10);
  templates.forEach((template,i)=>{
    const got=all[i+1],want=template.paths;
    assert.equal(got.length,want.length,template.id);
    want.forEach((line,k)=>{
      assert.equal(got[k].length,line.length,template.id);
      line.forEach((point,n)=>point.forEach((v,axis)=>assert.ok(Math.abs(got[k][n][axis]-v)<=5.1e-5,template.id)));
      const closed=p=>p[0][0]===p.at(-1)[0]&&p[0][1]===p.at(-1)[1];
      if(closed(line))assert.ok(closed(got[k]),template.id);
    });
  });
});
test('the operator\'s own templates: checks, favourites, import and insertion',{skip},()=>{
  // library.js needs the page; its rules are cut out of it.
  const source=read('library.js'),cut=(from,to)=>source.slice(source.indexOf(from),source.indexOf(to));
  const page=vm.createContext({CNCTemplates:{normalize,templates}});
  vm.runInContext(cut('function validateTemplate','window.studioReady')+';globalThis.validate=validateTemplate;',page);
  const square=[[[10,20],[30,20],[30,60],[10,20]],[[15,30],[18,35]]],good={name:' Badge ',category:'Mine',paths:square};
  const bad=[{},null,{...good,name:''},{...good,name:'  '},{...good,name:'x'.repeat(81)},{...good,category:'x'.repeat(41)},{...good,paths:[]},{...good,paths:[[[1,2]]]},{...good,paths:[[[1,2],[1]]]},{...good,paths:[[[1,2],[1,'2']]]},
    {...good,paths:[[[1,2],[1,1e7]]]},{...good,paths:many(3001,()=>[[0,0],[1,1]])}];
  same('library.validateTemplate',[[good],[{...good,paths:[[[5,5],[5,9]]]}],[{...good,name:'x'.repeat(80)}],...bad.map(each=>[each])],page.validate);
  same('templates.normalize',[[square]],normalize);
  const [kept,over,wrong,none]=ask([['library.load',[{custom:[{...good,id:'custom-a'},good],favorites:['custom-a',7,'heart']}]],['library.load',[{custom:many(201,()=>good),favorites:[]}]],['library.load',[{custom:{}}]],['library.load',[null]]]);
  assert.deepEqual(kept.value.custom.map(t=>[t.name,typeof t.id]),[['Badge','string'],['Badge','string']]);
  assert.equal(kept.value.custom[0].id,'custom-a');assert.deepEqual(kept.value.favorites,['custom-a','heart']);
  assert.match(over.error,/Invalid saved/);assert.match(wrong.error,/Invalid saved/);assert.deepEqual(none.value,{custom:[],favorites:[]});
  const library=kept.value,file=change=>JSON.stringify({format:'pi-cnc-templates/1',custom:[{...good,id:'far'},{...good,name:'Other',id:'away'}],favorites:['far','heart','star-5','nowhere'],...change});
  const [joined,old,full,broken]=ask([[file({}),library,packed],[file({format:'other'}),library,packed],[file({custom:many(199,()=>good)}),library,packed],['{',library,packed]].map(args=>['library.import',args]));
  assert.equal(joined.value.custom.length,4);
  assert.deepEqual(joined.value.favorites,['custom-a','heart','star-5',joined.value.custom[2].id]);
  assert.ok(joined.value.custom.every((t,i,all)=>all.findIndex(o=>o.id===t.id)===i));
  for(const each of [old,full,broken])assert.match(each.error,/more than 200/);
  const insert=(paths,aspect,x,y,w,h)=>{const ratio=aspect||w/h,tw=Math.min(w,h*ratio),th=tw/ratio;return paths.map(p=>p.map(([px,py])=>[x+px*tw/100,y+py*th/100]));};
  same('library.insert',many(20,()=>[normalize(square),pick([0,.4,1,2.5]),between(0,99),between(0,99),between(1,200),between(1,200)]),insert);
});
