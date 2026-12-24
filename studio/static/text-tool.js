'use strict';
// Pure cubic baseline math is shared by the UI and Node regression tests.
const CNCTextLayout=(()=>{
 function finite(v,label,lo=-2000,hi=2000){if(typeof v!=='number'||!Number.isFinite(v)||v<lo||v>hi)throw Error(label+' must be finite and between '+lo+' and '+hi);return v;}
 function roots(a,b,c){if(Math.abs(a)<1e-12)return Math.abs(b)<1e-12?[]:[-c/b];const d=b*b-4*a*c;if(d<0)return [];const q=Math.sqrt(Math.max(0,d));return[(-b-q)/(2*a),(-b+q)/(2*a)];}
 function checkPoints(p){if(!Array.isArray(p)||p.length!==4||p.some(pt=>!Array.isArray(pt)||pt.length!==2||pt.some(v=>typeof v!=='number'||!Number.isFinite(v)||Math.abs(v)>10000)))throw Error('A cubic baseline needs four finite XY points');}
 function point(p,t){checkPoints(p);finite(t,'Curve parameter',0,1);const u=1-t;return[0,1].map(k=>u*u*u*p[0][k]+3*u*u*t*p[1][k]+3*u*t*t*p[2][k]+t*t*t*p[3][k]);}
 function derivative(p,t){const u=1-t;return[0,1].map(k=>3*(u*u*(p[1][k]-p[0][k])+2*u*t*(p[2][k]-p[1][k])+t*t*(p[3][k]-p[2][k])));}
 function extrema(p){checkPoints(p);const ts=[0,1];for(const k of [0,1]){const[a,b,c,d]=p.map(v=>v[k]);ts.push(...roots(-a+3*b-3*c+d,2*(a-2*b+c),b-a).filter(t=>t>0&&t<1));}return ts;}
 function curveBounds(p){const points=extrema(p).map(t=>point(p,t));return[Math.min(...points.map(p=>p[0])),Math.min(...points.map(p=>p[1])),Math.max(...points.map(p=>p[0])),Math.max(...points.map(p=>p[1]))];}
 function baseline(width,options={}){
  if(!options||typeof options!=='object'||Array.isArray(options))throw Error('Bezier options must be an object');
  finite(width,'Text baseline width',.000001,2000);const mode=options.mode??'symmetric';if(!['symmetric','custom'].includes(mode))throw Error('Choose symmetric or custom Bezier controls');
  const rise=finite(options.rise??0,'Curve rise'),p=mode==='symmetric'?[[0,0],[width/3,rise],[2*width/3,rise],[width,0]]:[[0,0],[width*finite(options.c1x??100/3,'Control 1 X percent',-100,200)/100,finite(options.c1y??rise,'Control 1 Y')],[width*finite(options.c2x??200/3,'Control 2 X percent',-100,200)/100,finite(options.c2y??rise,'Control 2 Y')],[width,0]];
  // A stationary tangent gives no unique normal for placing outline points.
  // Check analytic derivative roots as well as both ends, rather than letting
  // a cusp become NaN coordinates or silently flipping text through infinity.
  for(const t of extrema(p))if(Math.hypot(...derivative(p,t))<1e-8)throw Error('Bezier baseline has a stationary tangent; move its control points away from the cusp');
  return p;
 }
 function warp(paths,options={}){
  if(!Array.isArray(paths)||!paths.length)throw Error('Text contains no outlines');let count=0,minx=Infinity,maxx=-Infinity;
  for(const path of paths){if(!Array.isArray(path)||path.length<2)throw Error('Each text outline needs at least two points');for(const p of path){if(!Array.isArray(p)||p.length!==2||p.some(v=>typeof v!=='number'||!Number.isFinite(v)||Math.abs(v)>10000))throw Error('Text outlines need finite XY coordinates');minx=Math.min(minx,p[0]);maxx=Math.max(maxx,p[0]);if(++count>100000)throw Error('Text has too many vertices');}}
  const width=maxx-minx;if(width<.000001)throw Error('Text baseline has zero width');const controls=baseline(width,options);
  return paths.map(path=>path.map(([x,y])=>{const t=(x-minx)/width;
   // Preserve the earlier symmetric layout exactly for old project metadata.
   if((options.mode??'symmetric')==='symmetric'){const rise=options.rise??0,by=3*rise*t*(1-t),slope=3*rise*(1-2*t)/width,n=Math.hypot(1,slope);return[x-y*slope/n,by+y/n];}
   const b=point(controls,t),d=derivative(controls,t),n=Math.hypot(...d);if(n<1e-8)throw Error('Bezier tangent is too short');return[minx+b[0]-y*d[1]/n,b[1]+y*d[0]/n];
  }));
 }
 // How often lettering goes round the places right and left of an edge, from the edges a ray from its middle meets.
 function sides(edge,edges){
  const steep=Math.abs(edge.to[1]-edge.from[1])>=Math.abs(edge.to[0]-edge.from[0]),u=steep?0:1,v=1-u,turn=steep?1:-1;
  const x=(edge.from[u]+edge.to[u])/2,y=(edge.from[v]+edge.to[v])/2,forward=edge.to[v]>edge.from[v];
  let beyond=0;
  for(const other of edges){
   const {from,to}=other;
   if(other===edge||(from[v]>y)===(to[v]>y))continue;
   if(from[u]+(y-from[v])/(to[v]-from[v])*(to[u]-from[u])>x)beyond+=(to[v]>from[v]?turn:-turn)*other.count;
  }
  const before=beyond+(forward?turn:-turn)*edge.count;
  return forward===steep?[beyond,before]:[before,beyond];
 }
 // Contours that touch, as outlines with lettering on one side only; null where they are that already. The edges are
 // cut where they meet, on a grid of a millionth of a millimetre.
 function united(contours){
  const grid=1e6,near=1.5,edges=[],firsts=[];
  for(const path of contours){
   const line=[];
   for(const p of path){const q=p.map(v=>Math.round(v*grid)+0);if(!line.length||q[0]!==line.at(-1)[0]||q[1]!==line.at(-1)[1])line.push(q);}
   if(line.length<2)continue;
   if(line[0][0]!==line.at(-1)[0]||line[0][1]!==line.at(-1)[1])return null;
   firsts.push(edges.length);
   for(let i=1;i<line.length;i++)edges.push({from:line[i-1],to:line[i],count:1,cuts:[]});
  }
  const is=(p,q)=>p[0]===q[0]&&p[1]===q[1];
  const cross=(e,p)=>(e.to[0]-e.from[0])*(p[1]-e.from[1])-(e.to[1]-e.from[1])*(p[0]-e.from[0]);
  const along=(e,p)=>(e.to[0]-e.from[0])*(p[0]-e.from[0])+(e.to[1]-e.from[1])*(p[1]-e.from[1]);
  let cuts=0;
  const cut=(e,p)=>{if(!is(e.from,p)&&!is(e.to,p)){e.cuts.push(p);cuts++;}};
  function touches(e,p){  // p lies on e, between its ends
   if(is(e.from,p)||is(e.to,p))return false;
   const at=along(e,p),length=along(e,e.to);
   if(at<=0||at>=length||Math.abs(cross(e,p))>near*Math.sqrt(length))return false;
   cut(e,p);return true;
  }
  const low=e=>Math.min(e.from[0],e.to[0]),order=[...edges].sort((e,f)=>low(e)-low(f));
  for(let i=0;i<order.length;i++){
   const e=order[i],right=Math.max(e.from[0],e.to[0])+near,bottom=Math.min(e.from[1],e.to[1])-near,top=Math.max(e.from[1],e.to[1])+near;
   for(let k=i+1;k<order.length;k++){
    const f=order[k];
    if(f.from[0]>right&&f.to[0]>right)break;
    if((f.from[1]<bottom&&f.to[1]<bottom)||(f.from[1]>top&&f.to[1]>top))continue;
    const met=[touches(e,f.from),touches(e,f.to),touches(f,e.from),touches(f,e.to)];
    if(met.includes(true))continue;
    const a=cross(e,f.from),b=cross(e,f.to),c=cross(f,e.from),d=cross(f,e.to);
    if(!((a<0&&b>0)||(a>0&&b<0))||!((c<0&&d>0)||(c>0&&d<0)))continue;
    const t=c/(c-d),p=[0,1].map(n=>Math.round(e.from[n]+t*(e.to[n]-e.from[n]))+0);
    cut(e,p);cut(f,p);
   }
  }
  if(!cuts&&firsts.every(i=>{const [right,left]=sides(edges[i],edges);return !right!==!left;}))return null;
  // The pieces, each once with how often it is walked from `from` to `to`, and how many end at each point.
  const key=p=>p[0]+','+p[1],same=new Map(),ends=new Map();
  for(const e of edges){
   let from=e.from;
   for(const to of [...e.cuts.sort((p,q)=>along(e,p)-along(e,q)),e.to]){
    if(is(from,to))continue;
    const a=key(from),b=key(to),there=same.get(a+' '+b),back=same.get(b+' '+a);
    if(there)there.count++;
    else if(back)back.count--;
    else same.set(a+' '+b,{from,to,a,b,count:1});
    from=to;
   }
  }
  const pieces=[...same.values()].filter(piece=>piece.count),length=piece=>along(piece,piece.to);
  for(const piece of pieces)for(const at of [piece.a,piece.b])ends.set(at,(ends.get(at)||0)+1);
  const kept=[],out=new Map();
  for(let i=0;i<pieces.length;){
   // Along a line that nothing meets the sides stay the same: its longest piece is asked.
   let end=i+1,longest=i;
   for(;end<pieces.length&&pieces[end].a===pieces[end-1].b&&ends.get(pieces[end].a)===2&&pieces[end].count===pieces[i].count;end++)if(length(pieces[end])>length(pieces[longest]))longest=end;
   const [right,left]=sides(pieces[longest],pieces);
   for(;i<end;i++){
    if(!right===!left)continue;
    const {from,to,a,b}=pieces[i],piece=right?{from,to,a,b}:{from:to,to:from,a:b,b:a};  // with the lettering on its right
    kept.push(piece);
    if(!out.has(piece.a))out.set(piece.a,[]);
    out.get(piece.a).push(piece);
   }
  }
  const result=[];
  for(const first of kept){
   if(first.used)continue;
   const line=[],places=new Map();
   for(let piece=first;;){
    piece.used=true;places.set(piece.a,line.length);line.push(piece);
    if(places.has(piece.b)){  // round once: what comes back to a point is an outline of its own
     const loop=line.splice(places.get(piece.b)),o=loop[0].from;
     let area=0;
     for(const {from,to,a} of loop){area+=(from[0]-o[0])*(to[1]-o[1])-(to[0]-o[0])*(from[1]-o[1]);places.delete(a);}
     if(Math.abs(area)>2*grid)result.push([...loop.map(each=>each.from),o].map(p=>p.map(v=>v/grid)));
     if(!line.length)break;
    }
    const at=piece.b;
    piece=out.get(at)?.find(next=>!next.used);
    if(!piece)return null;
   }
  }
  return result;
 }
 // One outline for letters whose contours overlap: some fonts draw a letter as strokes laid over one another, and the
 // letters of a script run into each other. Machining takes contours as even-odd, so that an overlap would stay uncut.
 // Lettering without overlaps comes back as it is.
 function joined(paths){
  const boxes=paths.map(path=>{const box=[Infinity,Infinity,-Infinity,-Infinity];for(const [x,y] of path){box[0]=Math.min(box[0],x);box[1]=Math.min(box[1],y);box[2]=Math.max(box[2],x);box[3]=Math.max(box[3],y);}return box;});
  const group=paths.map((_,i)=>i),result=[];
  boxes.forEach((a,i)=>{for(let k=0;k<i;k++){const b=boxes[k];if(group[k]!==group[i]&&a[0]<=b[2]&&b[0]<=a[2]&&a[1]<=b[3]&&b[1]<=a[3]){const from=Math.max(group[i],group[k]),to=Math.min(group[i],group[k]);for(let n=0;n<=i;n++)if(group[n]===from)group[n]=to;}}});
  let changed=false;
  for(let i=0;i<paths.length;i++){
   if(group[i]!==i)continue;
   const contours=paths.filter((_,k)=>group[k]===i),one=united(contours);
   changed=changed||one!==null;
   result.push(...(one||contours));
  }
  return changed?result:paths;
 }
 return{baseline,point,curveBounds,warp,joined};
})();
if(typeof module!=='undefined'&&module.exports)module.exports=CNCTextLayout;
if(typeof window!=='undefined')window.CNCTextLayout=CNCTextLayout;
if(typeof document!=='undefined'){
const parsedFonts=new Map();
function textFont(){const name=$('textFont').value;if(!parsedFonts.has(name)){const bytes=Uint8Array.from(atob(CNCFonts[name]),c=>c.charCodeAt(0));parsedFonts.set(name,opentype.parse(bytes.buffer));}return parsedFonts.get(name);}
function flattenLetters(commands){const paths=[];let p=[],at=[0,0];function end(){if(p.length>1){const[x,y]=p[0],[a,b]=p.at(-1);if(x!==a||y!==b)p.push([x,y]);paths.push(p);}p=[];}for(const c of commands){if(c.type==='M'){end();at=[c.x,-c.y];p.push(at);}else if(c.type==='Z'){if(p.length)p.push([...p[0]]);end();}else if(c.type==='L'){at=[c.x,-c.y];p.push(at);}else if(c.type==='Q'||c.type==='C'){const start=at,a=[c.x1,-c.y1],b=c.type==='C'?[c.x2,-c.y2]:null,d=[c.x,-c.y];const length=Math.hypot(a[0]-start[0],a[1]-start[1])+Math.hypot(d[0]-a[0],d[1]-a[1])+(b?Math.hypot(b[0]-a[0],b[1]-a[1]):0),n=Math.max(4,Math.ceil(length/.15));for(let i=1;i<=n;i++){const t=i/n,u=1-t;p.push(c.type==='Q'?[0,1].map(k=>u*u*start[k]+2*u*t*a[k]+t*t*d[k]):[0,1].map(k=>u*u*u*start[k]+3*u*u*t*a[k]+3*u*t*t*b[k]+t*t*t*d[k]));}at=d;}}end();return paths;}
function fontOutline(font,text,size,spacing=0){let x=0,last=null,commands=[];for(const c of text){const glyph=font.charToGlyph(c);if(last)x+=font.getKerningValue(last,glyph)*size/font.unitsPerEm;commands.push(...glyph.getPath(x,0,size).commands);x+=(glyph.advanceWidth||0)*size/font.unitsPerEm+spacing;last=glyph;}return commands;}
function letteringPaths(text, size, spacing) {
 if ($('textFont').value === KerfStrokeFont.name) return KerfStrokeFont.paths(text, size, spacing);
 const selected = $('textFont').value;
 if (!parsedFonts.has(selected) && !Object.hasOwn(CNCFonts,selected)) throw Error('Choose or reload the original font to edit this text.');
 const font = textFont();
 for (const c of text) if (!/\s/.test(c) && !font.charToGlyphIndex(c)) throw Error('This font has no glyph for '+c);
 return CNCTextLayout.joined(flattenLetters(fontOutline(font,text,size,spacing)));
}
function textGeometry(text=$('textValue').value, x0=Number($('shapeX').value), y0=Number($('shapeY').value)){if(!text.trim()||[...text].length>120)throw Error('Enter 1–120 characters');const size=Number($('textSize').value),spacing=Number($('textSpacing').value),rotation=Number($('textRotation').value)*Math.PI/180,tilt=Number($('textTilt').value)*Math.PI/180,depth=Number($('textDepth').value),rise=Number($('textCurve').value),layout=$('textLayout').value;if(![size,spacing,rotation,tilt,depth,rise].every(Number.isFinite)||size<1||size>200||depth<.01||depth>50||Math.abs(tilt)>Math.PI*80/180||Math.abs(spacing)>50)throw Error('Check text size, spacing, depth and rotation');if(/[\u0590-\u08ff]/u.test(text))throw Error('Complex-script shaping is not supported yet; import correctly shaped SVG outlines');let paths=[];
 if(layout==='vertical'){let line=0;for(const c of text){paths.push(...letteringPaths(c,size,0).map(p=>p.map(([x,y])=>[x,y-line*(size*1.2+spacing)])));line++;}}
 else paths=letteringPaths(text,size,spacing);
 if(!paths.length)throw Error('Text contains no outlines');let [minx,miny,maxx,maxy]=bounds(paths);const width=maxx-minx||1;
 if(layout==='bezier')paths=CNCTextLayout.warp(paths,bezierOptions());
 [minx,miny,maxx,maxy]=bounds(paths);const sx=Math.sin(tilt),cx=Math.cos(tilt);let all=paths.map(p=>p.map(([x,y])=>{const px=(x-minx)*cx,py=y-miny;return[px*Math.cos(rotation)-py*Math.sin(rotation),px*Math.sin(rotation)+py*Math.cos(rotation),-depth-(sx>=0?x-minx:maxx-x)*Math.abs(sx)];}));const [bx,by]=bounds(all);all=all.map(p=>p.map(([x,y,z])=>[x-bx+x0,y-by+y0,z]));if(all.flat().some(p=>p[2]<-50))throw Error('Y rotation exceeds 50 mm depth; reduce angle or text width');if(all.flat().length>100000)throw Error('Text has too many vertices');return {paths:all.map(p=>p.map(([x,y])=>[x,y])),depths:all.map(p=>p.map(q=>q[2]))};}
const bezierKeys=['textBezierMode','textBezierC1X','textBezierC1Y','textBezierC2X','textBezierC2Y'];
const textKeys=['textValue','textFont','textSize','textSpacing','textRotation','textTilt','textDepth','textCurve','textLayout',...bezierKeys];
function bezierOptions(){return{mode:$('textBezierMode').value,rise:Number($('textCurve').value),c1x:Number($('textBezierC1X').value),c1y:Number($('textBezierC1Y').value),c2x:Number($('textBezierC2X').value),c2y:Number($('textBezierC2Y').value)};}
const bezierPanel=document.createElement('div');bezierPanel.id='textBezierControls';bezierPanel.innerHTML='<label>Bezier controls<select id="textBezierMode"><option value="symmetric">Symmetric · use curve rise</option><option value="custom">Custom · independent control points</option></select></label><div class="pair"><label>Control 1 X · % of text width<input id="textBezierC1X" type="number" min="-100" max="200" step=".1" value="33.333333333333336"></label><label>Control 1 Y · mm<input id="textBezierC1Y" type="number" min="-2000" max="2000" step=".1" value="10"></label><label>Control 2 X · % of text width<input id="textBezierC2X" type="number" min="-100" max="200" step=".1" value="66.66666666666667"></label><label>Control 2 Y · mm<input id="textBezierC2Y" type="number" min="-2000" max="2000" step=".1" value="10"></label></div><button id="textBezierReset" type="button">Copy symmetric rise into custom controls</button><svg id="textBezierPreview" xmlns="http://www.w3.org/2000/svg" viewBox="-10 -30 120 60" style="width:100%;height:150px;background:#eef4f5;touch-action:none" aria-label="Text baseline preview; drag either orange control point"></svg><p id="textBezierHint" class="hint">Ends stay at the text baseline start and finish. Drag either orange handle or enter its coordinates. Custom curves warp outlines along their normals; tight curves can overlap lettering. Apply edits with Add text or Replace selected text.</p>';
$('textCurve').closest('.pair').insertAdjacentElement('afterend',bezierPanel);
let baselineWidth=100,bezierDrag=null;
function refreshBezier(){
 bezierPanel.hidden=$('textLayout').value!=='bezier';const custom=$('textBezierMode').value==='custom';$('textCurve').disabled=custom;for(const id of bezierKeys.slice(1))$(id).disabled=!custom;
 if(bezierPanel.hidden)return;
 try{const raw=letteringPaths($('textValue').value,Number($('textSize').value),Number($('textSpacing').value));if(!raw.length)throw Error('Enter text for a baseline preview');const[b,,m]=bounds(raw);baselineWidth=m-b;const p=CNCTextLayout.baseline(baselineWidth,bezierOptions()),[x0,y0,x1,y1]=CNCTextLayout.curveBounds(p),minx=Math.min(x0,...p.map(v=>v[0])),maxx=Math.max(x1,...p.map(v=>v[0])),miny=Math.min(y0,...p.map(v=>v[1])),maxy=Math.max(y1,...p.map(v=>v[1])),pad=Math.max(2,baselineWidth*.08),svg=$('textBezierPreview');if(!bezierDrag)svg.setAttribute('viewBox',`${minx-pad} ${-maxy-pad} ${maxx-minx+2*pad} ${Math.max(4,maxy-miny)+2*pad}`);svg.replaceChildren();const node=(tag,attrs)=>{const n=document.createElementNS('http://www.w3.org/2000/svg',tag);for(const[k,v]of Object.entries(attrs))n.setAttribute(k,v);svg.append(n);return n;};node('polyline',{points:p.map(([x,y])=>`${x},${-y}`).join(' '),fill:'none',stroke:'#718893','stroke-width':'.6','stroke-dasharray':'2 2'});node('path',{d:`M${p[0][0]} ${-p[0][1]} C${p[1][0]} ${-p[1][1]} ${p[2][0]} ${-p[2][1]} ${p[3][0]} ${-p[3][1]}`,fill:'none',stroke:'#176a9a','stroke-width':'1'});for(const i of [1,2])node('circle',{cx:p[i][0],cy:-p[i][1],r:Math.max(1,baselineWidth*.02),fill:'#c77829','data-bezier-control':i,tabindex:0,role:'img','aria-label':'Control point '+i});$('textBezierHint').textContent=`Baseline span ${baselineWidth.toFixed(2)} mm. Ends stay at the text start/finish; drag orange handles or enter values. Tight/reversing curves can overlap lettering. Add or Replace applies the changes.`;}
 catch(e){$('textBezierHint').textContent=e.message;}
}
function copySymmetric(){const rise=Number($('textCurve').value);$('textBezierC1X').value=100/3;$('textBezierC2X').value=200/3;$('textBezierC1Y').value=rise;$('textBezierC2Y').value=rise;}
$('textBezierReset').onclick=()=>{copySymmetric();$('textBezierMode').value='custom';refreshBezier();};
for(const id of textKeys)$(id).addEventListener('input',refreshBezier);
$('textBezierPreview').addEventListener('pointerdown',e=>{const control=e.target.dataset.bezierControl;if(!control)return;e.preventDefault();if($('textBezierMode').value!=='custom'){copySymmetric();$('textBezierMode').value='custom';}bezierDrag={id:e.pointerId,control};$('textBezierPreview').setPointerCapture(e.pointerId);});
$('textBezierPreview').addEventListener('pointermove',e=>{if(!bezierDrag||e.pointerId!==bezierDrag.id)return;const svg=$('textBezierPreview'),matrix=svg.getScreenCTM();if(!matrix)return;const point=svg.createSVGPoint();point.x=e.clientX;point.y=e.clientY;const p=point.matrixTransform(matrix.inverse());$('textBezierC'+bezierDrag.control+'X').value=Math.max(-100,Math.min(200,p.x/baselineWidth*100)).toFixed(3);$('textBezierC'+bezierDrag.control+'Y').value=Math.max(-2000,Math.min(2000,-p.y)).toFixed(3);refreshBezier();});
for(const event of ['pointerup','pointercancel','lostpointercapture'])$('textBezierPreview').addEventListener(event,()=>{bezierDrag=null;refreshBezier();});
function textObject(value, x, y) {
 const geometry = textGeometry(value, x, y);
 const extent = bounds(geometry.paths);
 if (extent[0]<0 || extent[1]<0 || extent[2]>Number($('width').value) || extent[3]>Number($('height').value)) throw Error('Text extends outside the work area.');
 return {name:'Text · '+value, ...geometry, textOptions:{...Object.fromEntries(textKeys.map(k=>[k,$(k).value])),textValue:value}};
}
function readTextObject() {
 return textObject($('textValue').value,Number($('shapeX').value),Number($('shapeY').value));
}
$('addText').onclick=task(()=>{
 const o=readTextObject();
 add(o.name,o.paths,{depths:o.depths,textOptions:o.textOptions});
});
$('editText').onclick=task(()=>{
 const o=objects[selected];
 if(!o?.textOptions)throw Error('Select a text object');
 $('textBezierMode').value='symmetric';
 for(const k of textKeys)if(o.textOptions[k]!==undefined)$(k).value=o.textOptions[k];
 const [x,y]=bounds(o.paths);
 $('shapeX').value=x; $('shapeY').value=y;
 if(!o.textOptions.textBezierMode)copySymmetric();
 refreshBezier();message('Text settings loaded. Use Replace selected text to apply edits.');
});
$('replaceText').onclick=task(()=>{
 const original=objects[selected];
 if(!original?.textOptions)throw Error('Select a text object');
 const updated=readTextObject();
 objects[selected]={...original,...updated,name:original.name.startsWith('Text · ')?updated.name:original.name};
 invalidate(); draw(); message('Selected text updated.');
});
function registerFont(name, buffer) {
 if(buffer.byteLength>8e6)throw Error('Font exceeds 8 MB');
 const font=opentype.parse(buffer);
 parsedFonts.set(name,font);
 if(!Array.from($('textFont').options).some(option=>option.value===name)) $('textFont').append(new Option(name,name));
 $('textFont').value=name;
 refreshBezier();
}
$('loadFont').onchange=task(async()=>{
 const file=$('loadFont').files[0];
 if(!file)return;
 if(file.size>8e6)throw Error('Font exceeds 8 MB');
 registerFont('Custom: '+file.name,await file.arrayBuffer());
});
for(const name of [...Object.keys(CNCFonts),KerfStrokeFont.name])$('textFont').append(new Option(name,name));
const localFonts=new Map();
$('chooseLocalFont').hidden=typeof window.queryLocalFonts!=='function';
$('chooseLocalFont').onclick=task(async()=>{
 const fonts=await window.queryLocalFonts();
 if(!fonts.length)throw Error('No installed fonts are available. You can import a TTF or OTF file.');
 localFonts.clear();
 const picker=$('localFontList');
 picker.replaceChildren(new Option('Select an installed face',''));
 for(const f of fonts.sort((a,b)=>a.fullName.localeCompare(b.fullName))) {
   if(localFonts.has(f.postscriptName))continue;
   localFonts.set(f.postscriptName,f);
   picker.append(new Option(f.fullName,f.postscriptName));
 }
 picker.parentElement.hidden=false;
});
$('localFontList').onchange=task(async()=>{
 const key=$('localFontList').value;
 const face=localFonts.get(key);
 if(!face)return;
 const blob=await face.blob();
 if(blob.size>8e6)throw Error('Font exceeds 8 MB');
 const buffer=await blob.arrayBuffer();
 if($('localFontList').value===key)registerFont('Installed: '+key,buffer);
});
window.KerfTextTools={textObject};
refreshBezier();
$('export3D').onclick=task(()=>{requireEntered(['depth']);const paths=objects.flatMap(o=>o.paths.map((p,i)=>p.map(([x,y],j)=>[x,y,o.depths?.[i]?.[j]??-Number($('depth').value)])));if(!paths.length)throw Error('Add artwork first');download('design.paths3d.json',JSON.stringify({format:'pi-cnc-paths3d/1',units:'mm',paths},null,2),'application/json');});
}
