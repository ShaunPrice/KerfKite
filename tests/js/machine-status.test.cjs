const test=require('node:test'),assert=require('node:assert/strict');
const {position,notice,allowed,withdrawn,zeroQuestion}=require('../../studio/static/machine-status.js');
const idle={connected:true,state:'Idle',active:false,error:null,recoverable:true,position_lost:false,protocol:'grbl'};

test('the position is shown in work coordinates when the controller has said enough',()=>{
  assert.equal(position({position:{x:15,y:0,z:-1.5,basis:'MPos'},work_position:{x:5,y:0,z:-1.5,basis:'WPos'}}),'Work  X 5.000  Y 0.000  Z -1.500');
  assert.equal(position({position:{x:1,y:2,z:3,basis:'MPos'},work_position:null}),'Machine  X 1.000  Y 2.000  Z 3.000');
  assert.equal(position({position:{x:1,y:2,z:3,a:90,basis:'WPos'}}),'Work  X 1.000  Y 2.000  Z 3.000  A 90.000');
  for(const none of [null,{},{position:null}])assert.equal(position(none),'Position unavailable');
});
test('a machine that starts locked can be homed or unlocked and nothing else',()=>{
  const status={...idle,state:'Alarm',position_lost:true};
  assert.match(notice(status).text,/locked.*Use Home/);assert.equal(notice(status).level,'warning');
  const can=allowed(status);
  assert.ok(can.home&&can.unlock&&can.reset);
  assert.ok(!can.jog&&!can.zero&&!can.run&&!can.hold&&!can.resume);
});
test('a stop names its reason and the way on',()=>{
  const status={...idle,state:'Fault',error:'ALARM:1 (a limit switch was hit; the position may be lost)'};
  assert.match(notice(status).text,/^ALARM:1 .*Check the machine, then use Home/);
  assert.ok(allowed(status).home&&allowed(status).unlock&&!allowed(status).jog&&!allowed(status).run&&!allowed(status).hold);
  const waiting={...status,recoverable:false};
  assert.match(notice(waiting).text,/Waiting for the controller/);
  assert.ok(!allowed(waiting).home&&!allowed(waiting).unlock&&allowed(waiting).reset);
  const own={...idle,state:'Stopped',error:'Stopped. Check the machine, then use Unlock or Home before going on.'};
  assert.equal(notice(own).text,own.error);
});
test('a job waits for a work zero, and jogging and zeroing do not',()=>{
  const status={...idle,position_lost:true};
  assert.match(notice(status).text,/Work zero is not set/);
  assert.ok(!allowed(status).run&&allowed(status).jog&&allowed(status).zero&&allowed(status).home);
  assert.match(notice(status).text,/Homing does instead/);
  assert.match(notice({...status,protocol:'marlin'}).text,/Marlin forgets it .* after homing\.$/);  // homing takes it away there
  assert.equal(notice({...status,active:true,state:'Run'}).text,'');
  assert.ok(allowed(idle).run&&!allowed(idle).hold);assert.equal(notice(idle).text,'');
});
test('a rotary axis whose zero has moved is set with the others, and named',()=>{
  assert.equal(zeroQuestion(idle),'Set work zero to where the tool is now, on X, Y and Z?');assert.equal(zeroQuestion({}),zeroQuestion({...idle,zero_axes:'XYZ'}));
  const lost={...idle,position_lost:true};
  assert.doesNotMatch(notice({...lost,zero_axes:'XYZ'}).text,/rotary/);
  assert.equal(zeroQuestion({...lost,zero_axes:'XYZA'}),'Set work zero to where the tool is now, on X, Y, Z and A? The rotary axis has to be at its start angle.');
  assert.match(notice({...lost,zero_axes:'XYZAB'}).text,/Turn the rotary axis to its start angle first: work zero is set on X, Y, Z, A and B together\.$/);
});
test('a running or held job',()=>{
  const run={...idle,state:'Run',active:true,recoverable:false},held={...run,state:'Hold'},door={...run,state:'Door open'};
  assert.ok(allowed(run).hold&&!allowed(run).resume&&!allowed(run).home&&!allowed(run).run);
  for(const state of ['Jog','Home'])assert.ok(allowed({...idle,state}).hold);  // moving without a job
  assert.ok(!allowed(held).hold&&allowed(held).resume);
  assert.ok(!allowed(door).resume&&!allowed(door).hold);assert.match(notice(door).text,/door is open/);
});
test('nothing is offered without a connection',()=>{
  for(const status of [null,{},{connected:false,state:'Disconnected'}])assert.ok(Object.values(allowed(status)).every(v=>!v));
});
test('a confirmation is not for a machine connected since, or without its work zero',()=>{
  assert.ok(withdrawn(idle,{connected:false})&&withdrawn(idle,{...idle,position_lost:true}));
  assert.ok(!withdrawn({},idle)&&!withdrawn(idle,idle)&&!withdrawn({...idle,position_lost:true},{...idle,position_lost:true})&&!withdrawn({},{connected:false}));
});
test('A controller that has not told its settings yet is offered only the stop',()=>{
  const status={connected:true,active:false,error:null,state:'Idle',ready:false,position_lost:false};
  assert.deepEqual(Object.entries(allowed(status)).filter(([,on])=>on).map(([name])=>name),['reset']);
  assert.match(notice(status).text,/^Reading the controller's settings/);
  const ready={...status,ready:true};
  assert.ok(allowed(ready).run&&allowed(ready).zero&&allowed(ready).jog&&allowed(ready).home);assert.equal(notice(ready).text,'');
});
