'use strict';
const el=id=>document.getElementById(id);
const fragment=new URLSearchParams(location.hash.slice(1));
let token=fragment.get('token')||sessionStorage.getItem('cnc-monitor-token')||'';
if(fragment.has('token')){sessionStorage.setItem('cnc-monitor-token',token);history.replaceState(null,'',location.pathname);}
// A new pairing link opened over this page changes only its fragment: start again with it.
addEventListener('hashchange',()=>{if(new URLSearchParams(location.hash.slice(1)).has('token'))location.reload();});
// Whether the server has said that this pairing cannot work the machine. Until it does, Stop is offered.
let withoutControls=false;
let stopped=false, pendingAction=null, lastState=null, submission=0, stoppedEpoch=null;
let pollRevision=0, pollTimer;
el('forget').onclick=()=>{stopped=true;token='';sessionStorage.removeItem('cnc-monitor-token');location.reload();};
async function poll(){
  clearTimeout(pollTimer);
  const request=++pollRevision;
  if(stopped)return;
  if(!token){
    el('fresh').textContent='Open the pairing link displayed on the Pi.';
    el('state').textContent='Not paired';
    return;
  }
  const abort=new AbortController(),timeout=setTimeout(()=>abort.abort(),4000);
  try{
    const response=await fetch('/api/status',{headers:{Authorization:'Bearer '+token},cache:'no-store',signal:abort.signal});
    if(response.status===401&&request===pollRevision&&!lastState)withoutControls=true;
    if(!response.ok)throw Error(response.status===401?'Pairing expired. Open a new link from the Pi.':'Monitor unavailable');
    const s=await response.json();
    if(request!==pollRevision)return;
    el('fresh').textContent='Updated '+new Date().toLocaleTimeString();
    el('fresh').className='';
    el('state').textContent=s.state||'Unknown';
    el('badge').textContent=s.simulated?'SIMULATOR — no physical machine':s.connected?'Controller connected':'Controller disconnected';
    el('percent').textContent=Math.round(s.progress||0)+'%';
    el('progress').value=s.progress||0;
    el('position').textContent=coordinates(s);
    const attention=guidance(s);
    el('errorSection').hidden=!attention;
    el('error').textContent=attention;
    el('log').textContent=(s.log||[]).join('\n');
    lastState=s;
    updateControls(s);
  }catch(error){
    if(request!==pollRevision)return;
    lastState=null;
    updateControls(null);
    el('fresh').textContent='STALE · '+error.message;
    el('fresh').className='stale';
    el('state').textContent='Live status unavailable';
    el('badge').textContent='Values below are from the last successful update';
  }finally{
    clearTimeout(timeout);
    if(!stopped&&request===pollRevision)pollTimer=setTimeout(poll,1000);
  }
}
poll();

function coordinates(s){
  const at=s.work_position||s.position;
  if(!at)return 'Unavailable';
  const basis=(s.work_position||at.basis==='WPos')?'Work':'Machine';
  return basis+'  '+['x','y','z','a','b','c'].filter(axis=>typeof at[axis]==='number').map(axis=>axis.toUpperCase()+' '+at[axis].toFixed(3)).join('  ');
}
function guidance(s){
  if(s.error)return s.error;
  if(s.state==='Alarm')return 'The controller is locked. Home or unlock it at the workstation.';
  if(s.state==='Door open')return 'The safety door is open and the job is held. Close it, then use Resume.';
  if(s.connected&&s.position_lost&&!s.active)return 'Work zero is not set. Set it at the workstation before a job.';
  return '';
}

function updateControls(s){
  if(s)withoutControls=!s.controls;
  if(token&&!withoutControls)el('controls').hidden=false;
  const available=!!(s?.connected&&s.controls);
  el('armed').textContent=s?.controls&&!s.control_epoch?'Update the workstation server to use phone job controls.':
    s?.armed?'Preview armed on the workstation'+(s.caution?'. '+s.caution:''):'No job armed; prepare it on the workstation';
  const guarded=available&&!!s.control_epoch&&s.control_epoch!==stoppedEpoch&&!pendingAction;
  el('start').disabled=!guarded||!s.armed||s.active||s.state!=='Idle'||!!s.position_lost;
  el('pause').disabled=!guarded||!s.active||['Hold requested','Decelerating','Hold','Door open'].includes(s.state);
  el('resume').disabled=!guarded||!s.active||s.state!=='Hold';
  // Never taken away once paired: what this page knows is oldest exactly when a Stop is wanted most.
  el('stop').disabled=!token;
}

for(const button of document.querySelectorAll('[data-action]'))button.onclick=async()=>{
  const action=button.dataset.action;
  if(button.disabled)return;
  if(action==='start'&&!confirm((lastState?.caution?lastState.caution+'\n\n':'')+'Start the job armed on the workstation? Confirm the machine area is clear.'))return;
  const ticket=++submission,epoch=lastState?.control_epoch;
  pendingAction=action;
  updateControls(lastState);
  el('actionResult').textContent=action==='start'?'Waiting for the workstation to confirm the current preview…':'Sending '+action+'…';
  const abort=new AbortController(),timer=setTimeout(()=>abort.abort(),5000);
  try{
    const headers={Authorization:'Bearer '+token,'Content-Type':'application/json'};
    const payload=action==='stop'?{action}:{action,control_epoch:epoch};
    // The server refuses to start or resume for a request that a bad link held up: the time is read after the question.
    if(action==='start'||action==='resume'){
      const seen=await fetch('/api/status',{headers,cache:'no-store',signal:abort.signal}),now=await seen.json();
      if(!seen.ok||!Number.isFinite(now.as_of))throw Error(now.error||'The workstation did not answer. Nothing was sent');
      payload.as_of=now.as_of;
    }
    const r=await fetch('/api/action',{method:'POST',headers,body:JSON.stringify(payload),signal:abort.signal});
    const result=await r.json();
    if(ticket!==submission)return;
    if(!r.ok)throw Error(result.error||'Action rejected');
    if(action==='stop')stoppedEpoch=epoch;
    el('actionResult').textContent=action+' accepted; check updated controller status.';
  }catch(error){
    if(ticket===submission)el('actionResult').textContent=action==='stop'?`${error.name==='AbortError'?'No answer.':error.message+'.'} The machine may not have stopped. Press Stop again, or use the machine’s own stop.`:
      error.name==='AbortError'?'Response timed out. Action may have reached the controller; check status before retrying.':error.message;
  }finally{
    clearTimeout(timer);
    if(ticket===submission){
      pendingAction=null;lastState=null;updateControls(null);
      // A completed or ambiguous request can consume an arm. Read fresh controls before re-enabling Start.
      poll();
    }
  }
};
