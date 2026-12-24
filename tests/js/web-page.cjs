// The web editor's own scripts over a page of stand-ins, for the tests that work it beside the desktop editor.
const fs=require('fs'),path=require('path'),vm=require('vm');
const web=path.join(__dirname,'..','..','studio','static'),read=name=>fs.readFileSync(path.join(web,name),'utf8'),clone=value=>JSON.parse(JSON.stringify(value));

class Element{
  constructor(page,tag,attributes={}){this.page=page;this.localName=tag;this.attributes=attributes;this.children=[];this.style={};this.dataset={};this.listeners={};this.hidden='hidden' in attributes;this.disabled='disabled' in attributes;
    this.value=attributes.value??'';this.type=attributes.type??'';this.checked='checked' in attributes;this.textContent='';this.firstChild={textContent:''};this.isConnected=true;this.classList={add(){},remove(){}};}
  get valueAsNumber(){return this.value===''?NaN:Number(this.value);}
  set innerHTML(html){this.page.parse(html);}
  append(...n){this.children.push(...n);if(this.localName==='select'&&this.value==='')this.value=n[0]?.value??'';} prepend(...n){this.children.unshift(...n);} before(){} after(){} replaceChildren(...n){this.children=n;} setAttribute(k,v){this.attributes[k]=v;} getAttribute(k){return this.attributes[k];} removeAttribute(){}
  addEventListener(type,run){(this.listeners[type]??=[]).push(run);} dispatchEvent(event){this['on'+event.type]?.(event);for(const run of this.listeners[event.type]??[])run(event);}
  querySelector(){return new Element(this.page,'x');} querySelectorAll(){return [];} getScreenCTM(){return null;} getContext(){return new Proxy({},{get:()=>()=>{},set:()=>true});} closest(){return this;} click(){this.onclick?.();} showModal(){} close(){} focus(){}
}
class Page{
  constructor(){
    this.byId=new Map();this.parse(read('index.html'));
    const $=id=>this.byId.get(id)??(this.byId.set(id,new Element(this,'x')),this.byId.get(id)),listeners={};
    this.$=$;
    this.context=vm.createContext({console,structuredClone,crypto,URL,setTimeout(){},clearTimeout(){},requestAnimationFrame(){},cancelAnimationFrame(){},localStorage:{getItem:()=>null,setItem(){}},
      location:{protocol:'file:',href:'file:///index.html'},Event:class{constructor(type){this.type=type;}},Option:function(label,value){return {label,value};},confirm:()=>true,prompt:()=>null,fetch:async()=>{throw Error('no server');},
      addEventListener(type,run){(listeners[type]??=[]).push(run);},dispatchEvent(event){for(const run of listeners[event.type]??[])run(event);},
      ResizeObserver:class{observe(){}},document:{getElementById:$,createElement:tag=>new Element(this,tag),createElementNS:(_,tag)=>new Element(this,tag),createTextNode:text=>text,querySelector:()=>new Element(this,'x'),querySelectorAll:()=>[],body:new Element(this,'body')}});
    this.get('globalThis.window=globalThis');
    for(const name of ['protocols.js','router-entry.js','drill-cam.js','offline-cam.js','machine-status.js','app.js','advanced-editor.js','layers.js','pen.js','tool-changes.js','tool-library.js','holding-tabs.js','design-layers.js',
      'laser-order.js','drill-editor.js','tab-placement.js'])vm.runInContext(read(name),this.context,{filename:name});
  }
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
    }
  }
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
