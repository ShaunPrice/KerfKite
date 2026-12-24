// The web editor's own scripts over a page of stand-ins, for the tests that work it beside the desktop editor.
const fs=require('fs'),path=require('path'),vm=require('vm');
const web=path.join(__dirname,'..','..','studio','static'),read=name=>fs.readFileSync(path.join(web,name),'utf8'),clone=value=>JSON.parse(JSON.stringify(value));

// What the server answers at the start, unless a test's own does.
const START={session:{token:'t',phone_arm_challenge:true,advanced_cam:true,holding_tabs:true,laser_patterns:true,router_entries:true,depth_paths:true},
  profiles:[{id:'one',name:'One',width:300,height:200,firmware:'x'}],ports:[]};

class Element{
  constructor(page,tag,attributes={}){this.page=page;this.localName=tag;this.attributes=attributes;this.children=[];this.style={};this.dataset={};this.listeners={};this.hidden='hidden' in attributes;this.disabled='disabled' in attributes;
    this.value=attributes.value??'';this.type=attributes.type??'';this.checked='checked' in attributes;this.textContent='';this.firstChild={textContent:''};this.isConnected=true;this.classList={add(){},remove(){},toggle(){}};}
  get valueAsNumber(){return this.value===''?NaN:Number(this.value);}
  set innerHTML(html){this.page.parse(html);}
  append(...n){this.children.push(...n);if(this.localName==='select'&&this.value==='')this.value=n[0]?.value??'';} prepend(...n){this.children.unshift(...n);} add(option){this.append(option);} before(){} after(){} replaceChildren(...n){this.children=n;} insertBefore(n){this.append(n);} setAttribute(k,v){this.attributes[k]=v;} getAttribute(k){return this.attributes[k];} removeAttribute(){}
  addEventListener(type,run){(this.listeners[type]??=[]).push(run);} dispatchEvent(event){this['on'+event.type]?.(event);for(const run of this.listeners[event.type]??[])run(event);}
  querySelector(){return new Element(this.page,'x');} querySelectorAll(){return [];} getScreenCTM(){return null;} getContext(){return new Proxy({},{get:()=>(...at)=>({addColorStop(){},data:new Uint8ClampedArray(4*(at[2]*at[3]||1))}),set:()=>true});} closest(query){return query.endsWith('[hidden]')?null:this;} click(){this.onclick?.();} setPointerCapture(){} showModal(){} close(){} focus(){}
}
// new Page({files, server}): more of the editor's scripts, loaded last, and a server in place of the file editor. server(path, body)
// gives what /api/path answers, or throws what it refuses with. The page's timers are kept in page.timers, for a test to run.
class Page{
  constructor({files=[],server=null}={}){
    this.byId=new Map();this.elements=[];this.timers=[];this.parse(read('index.html'));
    const $=id=>this.byId.get(id)??(this.byId.set(id,new Element(this,'x')),this.byId.get(id)),listeners={};
    this.$=$;
    this.context=vm.createContext({console,structuredClone,crypto,URL,File,TextEncoder,setTimeout:(run,ms)=>{this.timers.push({run,ms});},clearTimeout(){},setInterval(){},AbortSignal,requestAnimationFrame(){},cancelAnimationFrame(){},localStorage:{getItem:()=>null,setItem(){}},
      location:server?{protocol:'http:',href:'http://127.0.0.1/index.html'}:{protocol:'file:',href:'file:///index.html'},Event:class{constructor(type){this.type=type;}},CustomEvent:class{constructor(type,{detail}={}){Object.assign(this,{type,detail});}},Option:function(label,value){return {label,value};},confirm:()=>true,prompt:()=>null,fetch:async(url,{body,signal}={})=>{
        if(!server)throw Error('no server');
        const over=signal&&new Promise((_,no)=>signal.addEventListener('abort',()=>no(signal.reason))),path=url.slice(5),answer=Promise.resolve().then(()=>server(path,body&&JSON.parse(body)))
          .then(value=>{const sent=clone(value??START[path]??{});return {ok:true,json:async()=>sent};},e=>({ok:false,json:async()=>({error:e.message})}));
        return over?Promise.race([over,answer]):answer;},
      addEventListener(type,run){(listeners[type]??=[]).push(run);},dispatchEvent(event){for(const run of listeners[event.type]??[])run(event);},
      ResizeObserver:class{observe(){}},document:{addEventListener(){},getElementById:$,createElement:tag=>new Element(this,tag),createElementNS:(_,tag)=>new Element(this,tag),createTextNode:text=>text,querySelector:()=>new Element(this,'x'),
        querySelectorAll:query=>this.elements.filter(element=>`data-${Object.keys(element.dataset)[0]}`===/^\[(data-[a-z]+)\]$/.exec(query)?.[1]),body:new Element(this,'body')}});
    this.get('globalThis.window=globalThis');
    for(const name of ['protocols.js','router-entry.js','drill-cam.js','offline-cam.js','machine-status.js','app.js','advanced-editor.js','layers.js','pen.js','tool-changes.js','tool-library.js','holding-tabs.js','design-layers.js',
      'laser-order.js','drill-editor.js','tab-placement.js',...files])this.load(name);
  }
  load(name){vm.runInContext(read(name),this.context,{filename:name});}
  // The elements with a name, with their first values; a label's words are its first child's.
  parse(html){
    let select=null,label=null;
    for(const [,close,tag,rest,words] of html.matchAll(/<(\/?)([a-z0-9]+)((?:\s+[a-zA-Z-]+(?:="[^"]*")?)*)\s*\/?>([^<]*)/g)){
      if(close){if(tag==='select')select=null;continue;}
      const attributes=Object.fromEntries([...rest.matchAll(/([a-zA-Z-]+)(?:="([^"]*)")?/g)].map(([,k,v])=>[k,v??'']));
      if(tag==='option'&&select){if(!select.filled||'selected' in attributes)select.value=attributes.value??words;select.filled=true;continue;}
      const element=new Element(this,tag,attributes);element.firstChild={textContent:words};element.textContent=words;
      if(tag==='select')select=element;
      if(attributes.id)this.byId.set(attributes.id,element);
      for(const key of Object.keys(attributes))if(key.startsWith('data-')){element.dataset[key.slice(5)]=attributes[key];this.elements.push(element);}
    }
  }
  // Lets what the page has begun go on until it waits for a timer or for the server.
  async settle(){for(let i=0;i<20;i++)await new Promise(setImmediate);}
  // Runs the last timer the page set for so many milliseconds.
  async run(ms){const at=this.timers.findLastIndex(timer=>timer.ms===ms);this.timers.splice(at,1)[0].run();await this.settle();}
  get(code){return vm.runInContext(code,this.context);}
  json(code){return JSON.parse(this.get(`JSON.stringify(${code})??'null'`));}
  open(project,selected=0){
    this.context.projectExtras=clone(project.extras??{});
    for(const [k,v] of Object.entries(project.settings))if(this.byId.has(k))this.$(k).value=String(v);
    this.context.__objects=clone(project.objects);this.get(`objects=__objects;selected=${selected};modeUI();invalidate();`);
    this.context.dispatchEvent({type:'cnc-project-loaded'});
    return this;
  }
  async press(id){this.$('message').className='';await this.$(id).onclick();if(this.$('message').className==='error')throw Error(this.$('message').textContent);}
  set(values){for(const [k,v] of Object.entries(values))this.$(k).value=String(v);}
}
module.exports={Page};
