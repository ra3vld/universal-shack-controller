// Fresh simulation only: animated frames on a constrained connection, no hardware.
// Только отдельный симулятор: движущаяся картинка при ограниченной скорости сети.
const assert=require('node:assert/strict');
const {chromium}=require(process.env.PLAYWRIGHT_MODULE||'playwright');
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROMIUM_EXECUTABLE||'/usr/bin/chromium',headless:true,args:['--no-sandbox','--no-proxy-server']});
 try{
  const page=await browser.newPage({viewport:{width:1440,height:1080}}),errors=[];page.on('pageerror',e=>errors.push(e.message));
  await page.goto(process.env.USC_PREVIEW_URL||'http://127.0.0.1:8091');
  await page.locator('#displayMirror > summary').click();
  await page.waitForFunction(()=>window.uscPerformance?.uniqueFrames>=5);
  const api=(path,body)=>page.evaluate(async({path,body})=>{const r=await fetch('/api/v1/'+path,{method:body===undefined?'GET':'POST',headers:{'Content-Type':'application/json','X-USC-Request':'1'},body:body===undefined?undefined:JSON.stringify(body)});if(!r.ok)throw Error(await r.text());return r.json();},{path,body});
  const state=await api('state');assert(state.devices.length&&state.devices.every(d=>d.simulated),'Simulation-only test');
  const rotor=state.devices.find(d=>d.kind==='rotator');assert(rotor);
  // The browser decoder must reject damaged packets and unknown baselines.
  const rejected=await page.evaluate(async()=>{
   const {decodeFrame}=await import('/app.js');
   const bad=[];bad.push(new ArrayBuffer(19));
   const h=()=>{const b=new ArrayBuffer(24),v=new DataView(b);v.setUint32(0,0x31465355,true);v.setUint16(4,800,true);v.setUint16(6,480,true);return b;};
   const incomplete=h();bad.push(incomplete);
   const missing=h();new DataView(missing).setUint8(16,2);new DataView(missing).setUint32(20,0xffffffff,true);bad.push(missing);
   return bad.every(b=>{try{decodeFrame(b);return false;}catch{return true;}});
  });assert(rejected);
  // Stream framing must survive split lengths, split packets and coalesced messages.
  const streamChecks=await page.evaluate(async()=>{
   const {decodeFrame,readFrameStream}=await import('/app.js');
   const packet=(codec,sequence)=>{
    const count=Math.ceil(800*480/32768),b=new ArrayBuffer((codec===2?24:20)+count*4),v=new DataView(b);
    v.setUint32(0,0x31465355,true);v.setUint16(4,800,true);v.setUint16(6,480,true);v.setUint32(8,sequence,true);v.setUint8(16,codec);
    let at=20;if(codec===2){v.setUint32(20,900000001,true);at=24;}
    for(let left=800*480;left;){const n=Math.min(left,32768);v.setUint16(at,0x8000|(n-1),true);v.setUint16(at+2,codec===2?0x001f:0xf800,true);at+=4;left-=n;}
    const wire=new Uint8Array(b.byteLength+4);new DataView(wire.buffer).setUint32(0,b.byteLength,true);wire.set(new Uint8Array(b),4);return wire;
   };
   const a=packet(1,900000001),b=packet(2,900000002),wire=new Uint8Array(a.length+b.length);wire.set(a);wire.set(b,a.length);
   const reader=parts=>{let i=0;return{read:async()=>i<parts.length?{value:parts[i++],done:false}:{done:true}};};
   const rows=[];await readFrameStream(reader([wire.slice(0,1),wire.slice(1,3),wire.slice(3,17),wire.slice(17,75),wire.slice(75)]),data=>rows.push(decodeFrame(data)));
   const invalid=[new Uint8Array([255,255,255,255]),wire.slice(0,2),wire.slice(0,15)];let rejected=0;
   for(const bytes of invalid){try{await readFrameStream(reader([bytes]),()=>{});}catch{rejected++;}}
   return{rows,rejected};
  });
  assert.deepEqual(streamChecks.rows,[900000001,900000002]);assert.equal(streamChecks.rejected,3);
  // Restore the real stream after deliberately replacing decoder baselines.
  await page.locator('#displayMirror > summary').click();await page.waitForTimeout(100);
  const recovered=await page.evaluate(()=>uscPerformance.uniqueFrames);
  await page.locator('#displayMirror > summary').click();
  await page.waitForFunction(n=>uscPerformance.uniqueFrames>=n+5,recovered);
  const cdp=await page.context().newCDPSession(page);
  await cdp.send('Network.enable');await cdp.send('Network.emulateNetworkConditions',{offline:false,latency:4,downloadThroughput:400000,uploadThroughput:400000});
  const reply=await api('command',{device:rotor.id,request:'frame-motion-'+Date.now(),owner:'qa-frame',epoch:rotor.epoch,expires:state.now+1500,op:'target',a:rotor.az<225?350:30,b:90});
  assert(['success','accepted'].includes(reply.result),JSON.stringify(reply));
  await page.waitForTimeout(500);
  const before=await page.evaluate(()=>({at:performance.now(),...uscPerformance}));
  await page.waitForTimeout(6000);
  const after=await page.evaluate(()=>({at:performance.now(),...uscPerformance}));
  const fps=(after.uniqueFrames-before.uniqueFrames)*1000/(after.at-before.at),bytesPerSecond=(after.totalFrameBytes-before.totalFrameBytes)*1000/(after.at-before.at);
  console.log(JSON.stringify({fps,bytesPerSecond,frameBytes:after.frameBytes,frameMs:after.lastFrameMs,frameErrors:after.frameErrors}));
  const moving=await api('state');assert(Math.abs(moving.devices.find(d=>d.id===rotor.id).az-rotor.az)>1,'Actual simulated angle must change');
  await api('command',{device:rotor.id,request:'frame-stop-'+Date.now(),owner:'qa-frame',epoch:rotor.epoch,expires:moving.now+1500,op:'stop'});
  assert(fps>=20,`Animated/constrained FPS ${fps.toFixed(2)}`);
  assert(after.frameErrors===before.frameErrors,'No corrupt/missing delta frames');
  assert.deepEqual(errors,[]);
  if(process.env.USC_SCREENSHOT)await page.screenshot({path:process.env.USC_SCREENSHOT,fullPage:true});
  console.log(JSON.stringify({passed:true,fps,bytesPerSecond,frameBytes:after.frameBytes,limitBytesPerSecond:400000,checks:['animated telemetry','20 FPS under bandwidth limit','keyframe rollover','malformed packets rejected'],errors}));
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
