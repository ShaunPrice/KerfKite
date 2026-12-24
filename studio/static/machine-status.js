'use strict';
/* What the controller's status means to the operator: what stands in the way, what may be done now, and where the
 * cutter is. No DOM: the editor and the tests read the same answers. */
(root=>{
 const AXES=['x','y','z','a','b','c'];
 const HOLDING=['Hold requested','Decelerating','Hold','Door open'];
 function coordinates(position){
   if(!position||typeof position!=='object')return '';
   return AXES.filter(axis=>typeof position[axis]==='number'&&Number.isFinite(position[axis])).map(axis=>`${axis.toUpperCase()} ${position[axis].toFixed(3)}`).join('  ');
 }
 function position(status){
   const work=coordinates(status?.work_position),reported=coordinates(status?.position);
   if(work)return `Work  ${work}`;
   if(!reported)return 'Position unavailable';
   return `${status.position.basis==='WPos'?'Work':'Machine'}  ${reported}`;
 }
 // Connected, but not yet told what the controller is set to: until then the driver refuses everything but a stop.
 const asking=status=>!!status?.connected&&!status.active&&!status.error&&status.state==='Idle'&&status.ready===false;
 // The axes "Set work zero" is for, as the server names them: a rotary axis is among them when its zero has moved.
 const zeroLetters=status=>[...(status?.zero_axes?.length>=3?status.zero_axes:'XYZ')];
 const zeroAxes=status=>zeroLetters(status).join(', ').replace(/, (.)$/,' and $1');
 const zeroQuestion=status=>`Set work zero to where the tool is now, on ${zeroAxes(status)}?${zeroLetters(status).length>3?' The rotary axis has to be at its start angle.':''}`;
 /* {text, level}: what the operator has to see for as long as it holds; empty when nothing stands in the way. */
 function notice(status){
   if(!status?.connected)return {text:status?.error||'',level:status?.error?'error':''};
   if(status.error){
     const next=status.simulated?'Use Reset to go on.':status.recoverable?'Check the machine, then use Home, or Unlock and set work zero.':
       status.protocol==='marlin'?'Reset the controller, then disconnect and connect again.':'Waiting for the controller. If this stays, disconnect and connect again.';
     return {text:/Unlock|reconnect/i.test(status.error)?status.error:`${status.error}. ${next}`,level:'error'};
   }
   if(asking(status))return {text:"Reading the controller's settings. If this stays, disconnect and connect again.",level:'warning'};
   if(status.state==='Alarm')return {text:'The controller is locked, as many are after they start. Use Home. If the machine has no homing switches, check that it is safe, use Unlock and set work zero.',level:'warning'};
   if(status.state==='Door open')return {text:'The safety door is open and the job is held. Close it, then use Resume.',level:'warning'};
   if(status.position_lost&&!status.active)return {text:(status.protocol==='marlin'?'Work zero is not set: Marlin forgets it when it restarts and when it homes, and it moves with a changed M92. Set it again before you run a job, after homing.':
     "Work zero is not set: the controller has restarted, was stopped while moving, or had a setting changed that moves it (an axis's steps, direction or homing). Set it again before you run a job. Homing does instead on a machine that keeps its zero, but not after a changed setting.")+(zeroLetters(status).length>3?` Turn the rotary axis to its start angle first: work zero is set on ${zeroAxes(status)} together.`:''),level:'warning'};
   return {text:'',level:''};
 }
 /* The operator's word for a job is for the machine as it was: not for one connected since, or that lost its work zero. */
 function withdrawn(before,now){
   return !!before?.connected&&(!now?.connected||now.connections!==before.connections)||!!now?.position_lost&&!before?.position_lost;
 }
 function allowed(status){
   const connected=!!status?.connected,active=!!status?.active,idle=connected&&!active&&status.state==='Idle'&&!status.error&&!asking(status);
   const recover=connected&&!active&&!!status.recoverable;
   return {
     home:idle||recover,
     unlock:recover||idle&&!!status.simulated,
     zero:idle,jog:idle,run:idle&&!status.position_lost,
     // Something has to be moving: a job, or a jog or homing the controller reports.
     hold:connected&&!status.error&&!HOLDING.includes(status.state)&&(active||!['Idle','Alarm'].includes(status.state)),
     resume:connected&&!status.error&&status.state==='Hold',
     reset:connected,
   };
 }
 // Laid over the last status when the server does not answer: only a hold and a stop are still offered.
 const UNKNOWN={state:'Unknown',position:null,work_position:null,recoverable:false};
 const api={position,notice,allowed,withdrawn,zeroQuestion,UNKNOWN};
 if(typeof module!=='undefined'&&module.exports)module.exports=api;
 else root.KerfKiteMachineStatus=api;
})(typeof window!=='undefined'?window:globalThis);
