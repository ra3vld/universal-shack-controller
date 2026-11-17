// Real web geometry and commands against an isolated simulation-only runtime.
const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const {chromium}=require(process.env.PLAYWRIGHT_MODULE||'playwright');
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROMIUM_EXECUTABLE||'/usr/bin/chromium',headless:true,args:['--no-sandbox','--no-proxy-server']});
 let page,api,initial;
 try{
  page=await browser.newPage({viewport:{width:1440,height:1080},hasTouch:true});
  const errors=[],sent=[];page.on('pageerror',e=>errors.push(e.message));
  page.on('request',r=>{if(r.url().endsWith('/api/v1/command'))sent.push(r.postDataJSON());});
  if(process.env.USC_BEFORE_DIR)for(const file of ['controls.js','style.css'])
   await page.route('**/'+file,route=>route.fulfill({path:path.join(process.env.USC_BEFORE_DIR,'web',file)}));
  await page.goto(process.env.USC_PREVIEW_URL||'http://127.0.0.1:8174');
  await page.waitForFunction(()=>document.querySelectorAll('.web-widget').length===2);
  await page.locator('#language').selectOption('en');
  api=(endpoint,body)=>page.evaluate(async({endpoint,body})=>{
   const r=await fetch('/api/v1/'+endpoint,{method:body===undefined?'GET':'POST',headers:{'Content-Type':'application/json','X-USC-Request':'1'},body:body===undefined?undefined:JSON.stringify(body)});
   const result=await r.json();if(!r.ok)throw Error(JSON.stringify(result));return result;
  },{endpoint,body});
  const state=await api('state');assert(state.devices.every(d=>d.simulated),'Only isolated simulation devices may be used');
  initial=await api('config');
  const rotor=page.locator('.web-widget[data-device="rotor"]').first();
  const capture=async name=>{
   if(!process.env.USC_SCREENSHOTS)return;
   fs.mkdirSync(process.env.USC_SCREENSHOTS,{recursive:true});
   await page.screenshot({path:path.join(process.env.USC_SCREENSHOTS,name+'.png'),fullPage:true});
  };
  await capture('before-or-desktop');
  const az=rotor.locator('.position-diagram[data-axis="az"]'),el=rotor.locator('.position-diagram[data-axis="el"]');
  assert.equal(await el.count(),1,'Elevation diagram must be beside azimuth');
  const ab=await az.boundingBox(),eb=await el.boundingBox();assert(Math.abs(ab.y-eb.y)<3&&eb.x>ab.x+ab.width);
  const arrows=rotor.locator('.manual-controls .hold');
  assert.deepEqual(await arrows.allTextContents(),['↑','←','→','↓']);
  const boxes={};
  for(const direction of ['up','left','right','down'])boxes[direction]=await rotor.locator('.hold[data-direction="'+direction+'"]').boundingBox();
  const stop=await rotor.getByRole('button',{name:'STOP',exact:true}).boundingBox();
  const cx=b=>b.x+b.width/2,cy=b=>b.y+b.height/2;
  assert(cy(boxes.up)<cy(stop)&&cy(boxes.down)>cy(stop));
  assert(cx(boxes.left)<cx(stop)&&cx(boxes.right)>cx(stop));
  assert(Math.abs(cx(boxes.up)-cx(stop))<2&&Math.abs(cx(boxes.down)-cx(stop))<2);
  const read=async()=>(await api('state')).devices.find(d=>d.id==='rotor');
  const until=async predicate=>{
   const end=Date.now()+5000;
   while(Date.now()<end){const d=await read();if(predicate(d))return d;await page.waitForTimeout(70);}
   throw Error('Timed out waiting for actual rotator state: '+JSON.stringify(await read()));
  };
  const stopMotion=async()=>{await rotor.getByRole('button',{name:'STOP',exact:true}).click();await until(d=>!d.busy);};
  const diagramClick=async(dial,x,y)=>{
   await dial.scrollIntoViewIfNeeded();const b=await dial.boundingBox();
   const request=page.waitForRequest(r=>r.url().endsWith('/api/v1/command')&&r.postDataJSON().op==='target');
   await page.mouse.click(b.x+x/240*b.width,b.y+y/240*b.height);
   return (await request).postDataJSON();
  };
  await stopMotion();
  // Manual mode still accepts a direct user target without mode/confirm commands.
  await rotor.getByRole('button',{name:'Manual',exact:true}).click();
  const before=await read(),start=sent.length;
  const {a:targetAz}=await diagramClick(az,195,120);
  assert(Math.abs(targetAz-90)<1,'Diagram coordinates choose east');
  await until(d=>d.busy&&Math.abs(d.targetAz-targetAz)<.01&&d.az>before.az+.1);
  assert.equal(sent.slice(start).filter(c=>c.op==='target').length,1);
  assert(!sent.slice(start).some(c=>['mode','confirm','jog'].includes(c.op)));
  await page.waitForFunction(v=>Math.abs(Number(document.querySelector('.position-diagram[data-axis="az"] .gauge-target')?.dataset.value)-v)<.01,targetAz);
  await rotor.getByRole('spinbutton',{name:'AZ',exact:true}).fill('222');
  const {b:targetEl}=await diagramClick(el,120+70/Math.sqrt(2),160-70/Math.sqrt(2));
  assert(Math.abs(targetEl-45)<1,'Diagram coordinates choose 45 degrees elevation');
  await until(d=>Math.abs(d.targetEl-targetEl)<.01&&Math.abs(d.targetAz-targetAz)<.01&&d.busy);
  await page.waitForFunction(v=>Math.abs(Number(document.querySelector('.position-diagram[data-axis="el"] .gauge-target')?.dataset.value)-v)<.01,targetEl);
  assert.equal(await rotor.getByRole('spinbutton',{name:'AZ',exact:true}).inputValue(),'222','Unsaved numeric draft stays separate');
  await capture('moving-targets-desktop');
  await stopMotion();
  assert(Math.abs((await read()).targetAz-targetAz)<.01,'STOP retains the controller\'s last destination');
  const stopped=await read(),resume=await diagramClick(az,45,120);
  assert(Math.abs(resume.b-stopped.el)<.1,'A stopped axis must not resume an old target');
  await until(d=>d.busy);await stopMotion();
  // Exercise pending telemetry without requiring an external-target injection API.
  let variant='pending';
  await page.route('**/api/v1/state',async route=>{
   if(variant==='live')return route.continue();
   const response=await route.fetch(),s=await response.json(),d=s.devices.find(d=>d.id==='rotor');
   if(variant==='pending')Object.assign(d,{pendingAz:true,pendingEl:true,targetAz:300,targetEl:100});
   if(variant==='offline')d.connected=false;
   if(variant==='unknown'){d.az=null;d.el=null;d.targetAz=null;d.targetEl=null;}
   if(variant==='single')d.capabilities.el=false;
   if(variant==='overlap'){d.az=400;d.minimumAz=0;d.maximumAz=450;}
   if(variant==='limited'){d.az=400;d.minimumAz=350;d.maximumAz=450;}
   await route.fulfill({json:s});
  });
  await page.waitForFunction(()=>document.querySelector('.position-diagram[data-axis="az"] .gauge-target').classList.contains('pending'));
  assert(await rotor.getByRole('button',{name:'Confirm',exact:true}).isVisible());
  const waiting=await read(),replace=await diagramClick(az,195,120);
  assert(Math.abs(replace.b-waiting.el)<.1,'A diagram click must not execute the other pending axis');
  variant='live';
  await until(d=>d.busy&&!d.pendingAz&&!d.pendingEl);await stopMotion();
  for(const [direction,a,b]of [['up',0,1],['left',-1,0],['right',1,0],['down',0,-1]]){
   const button=rotor.locator('.hold[data-direction="'+direction+'"]');await button.scrollIntoViewIfNeeded();
   const box=await button.boundingBox(),at=sent.length;await page.mouse.move(cx(box),cy(box));await page.mouse.down();
   try{await page.waitForTimeout(300);}finally{await page.mouse.up();}
   await until(d=>!d.busy);
   assert(sent.slice(at).some(c=>c.op==='jog'&&c.a===a&&c.b===b),direction);
   assert(sent.slice(at).some(c=>c.op==='release'),'Release after '+direction);
  }
  // Rejected targets never replace the destination reported by the controller.
  const previous=await read();
  let rejectTargets=true;
  await page.route('**/api/v1/command',route=>rejectTargets&&route.request().postDataJSON().op==='target'
   ?route.fulfill({json:{result:'unavailable',detail:'test rejection'}}):route.continue());
  await diagramClick(az,45,120);await page.waitForTimeout(300);
  assert.equal((await read()).busy,false);
  assert(Math.abs(Number(await az.locator('.gauge-target').getAttribute('data-value'))-previous.targetAz)<.01);
  rejectTargets=false;
  // Availability and capabilities use telemetry, never a locally invented state.
  variant='offline';
  await page.waitForFunction(()=>document.querySelector('.position-diagram[data-axis="az"]').disabled);
  assert(await arrows.first().isDisabled());
  variant='unknown';
  await page.waitForFunction(()=>document.querySelector('.position-diagram[data-axis="az"] .gauge-current').hasAttribute('hidden'));
  variant='single';
  await page.waitForFunction(()=>!document.querySelector('.position-diagram[data-axis="el"]'));
  assert.equal(await rotor.locator('.manual-controls .hold').count(),2);
  assert.equal(await rotor.getByRole('spinbutton',{name:'EL',exact:true}).isVisible(),false);
  variant='overlap';
  await page.waitForFunction(()=>document.querySelector('.position-diagram[data-axis="el"]'));
  await diagramClick(az,120+75*Math.sin(Math.PI/3),120-75*Math.cos(Math.PI/3));
  await until(d=>Math.abs(d.targetAz-420)<1);
  variant='limited';
  await page.waitForFunction(()=>document.querySelector('.gauge-range').textContent==='350.0–450.0°');
  await diagramClick(az,120+75*Math.sin(100*Math.PI/180),120-75*Math.cos(100*Math.PI/180));
  await until(d=>d.targetAz===450);
  variant='live';await stopMotion();
  const save=async config=>{const r=await api('config/stage',{expectedRevision:config.revision,config});await api('config/confirm',{revision:r.revision});};
  const config=await api('config');config.setup??={};config.setup.webWidgets=[
   {id:'full-rotor',device:'rotor',type:'rotator.full',size:'full'},
   {id:'medium-rotor',device:'rotor',type:'rotator.compact',size:'medium'}
  ];await save(config);await page.reload();
  await page.waitForFunction(()=>document.querySelectorAll('.web-widget[data-device="rotor"]').length===2);
  await capture('full-and-medium-desktop');
  await page.setViewportSize({width:390,height:844});await page.locator('#language').selectOption('ru');
  await page.waitForFunction(()=>document.querySelector('.position-diagram')?.getAttribute('aria-label')==='Задать азимут');
  assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);
  for(const card of await page.locator('.web-widget').all()){
   const a=await card.locator('[data-axis="az"]').boundingBox(),e=await card.locator('[data-axis="el"]').boundingBox();
   assert(Math.abs(a.y-e.y)<3&&e.x>a.x+a.width-1);
   assert(a.width>=110&&e.width>=110,'Touch diagrams remain usable on mobile');
  }
  await capture('full-and-medium-mobile-ru');
  const mobileAz=page.locator('.web-widget').first().locator('[data-axis="az"]');
  await mobileAz.scrollIntoViewIfNeeded();const mobile=await mobileAz.boundingBox();
  const tapped=page.waitForRequest(r=>r.url().endsWith('/api/v1/command')&&r.postDataJSON().op==='target');
  await page.touchscreen.tap(mobile.x+mobile.width/2,mobile.y+mobile.height*195/240);
  assert(Math.abs((await tapped).postDataJSON().a-180)<1);
  await until(d=>d.busy&&Math.abs(d.targetAz-180)<1);
  assert.deepEqual(errors,[]);
  console.log(JSON.stringify({passed:true,checks:['cross-shaped arrows and central STOP','side-by-side AZ/EL','manual direct target and motion','confirmed and pending target markers','independent axis/draft and stopped/pending axis','hold/release','rejected/offline/unknown targets','single axis','overlap nearest revolution and limits','full/medium RU/EN mobile','mobile touch target'],errors}));
 }finally{
  if(api&&initial){
   await page.unrouteAll({behavior:'wait'}).catch(()=>{});
   const s=await api('state');for(const d of s.devices.filter(d=>d.kind==='rotator'))
    await api('command',{device:d.id,request:'cleanup-'+Date.now(),epoch:d.epoch,expires:s.now+1500,op:'stop'});
   const latest=await api('config');initial.revision=latest.revision;
   const r=await api('config/stage',{expectedRevision:latest.revision,config:initial});await api('config/confirm',{revision:r.revision});
  }
  await browser.close();
 }
})().catch(e=>{console.error(e);process.exit(1);});
