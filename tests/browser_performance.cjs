// Read-only performance check; canvas touches stay on the navigation rail.
// Проверка без команд устройствам: касания canvas только на полосе навигации.
const assert=require('node:assert/strict');
const {chromium}=require(process.env.PLAYWRIGHT_MODULE||'playwright');
(async()=>{
 const browser=await chromium.launch({executablePath:process.env.CHROMIUM_EXECUTABLE||'/usr/bin/chromium',headless:true,args:['--no-sandbox','--no-proxy-server']});
 try{
  const page=await browser.newPage({viewport:{width:1440,height:1080}}),errors=[],controls=[];
  page.on('pageerror',e=>errors.push(e.message));page.on('request',r=>{if(/\/api\/v1\/(command|operation)$/.test(r.url()))controls.push(r.url());});
  await page.goto(process.env.USC_PREVIEW_URL||'http://127.0.0.1:8080');
  await page.locator('#displayMirror > summary').click();
  await page.waitForFunction(()=>window.uscPerformance?.uniqueFrames>=10);
  const before=await page.evaluate(()=>({at:performance.now(),...window.uscPerformance}));
  // A focused draft survives telemetry updates; the same button remains mounted.
  const input=page.getByRole('spinbutton',{name:'AZ',exact:true}).first();
  if(await input.count()){
   await input.fill('123.4');await input.evaluate(e=>e.dataset.qa='draft');
   await page.locator('#deviceCards button').first().evaluate(e=>e.dataset.qa='button');
  }
  await page.waitForTimeout(5000);
  const after=await page.evaluate(()=>({at:performance.now(),...window.uscPerformance}));
  const fps=(after.uniqueFrames-before.uniqueFrames)*1000/(after.at-before.at);
  assert(fps>=Number(process.env.USC_MIN_FPS||20),`Web unique FPS ${fps.toFixed(2)}`);
  if(await input.count()){assert.equal(await input.inputValue(),'123.4');assert.equal(await input.getAttribute('data-qa'),'draft');assert.equal(await page.locator('#deviceCards button').first().getAttribute('data-qa'),'button');}
  // Refresh touch while frames and state requests are active, then release promptly.
  await page.locator('#screen').scrollIntoViewIfNeeded();
  const box=await page.locator('#screen').boundingBox();
  const latencies=[];
  page.on('response',async r=>{if(r.url().endsWith('/api/v1/touch')){await r.finished();const t=r.request().timing();latencies.push(t.responseEnd);}});
  await page.mouse.move(box.x+700*box.width/800,box.y+468*box.height/480);await page.mouse.down();
  await page.waitForTimeout(700);await page.mouse.up();await page.waitForTimeout(300);
  assert(latencies.length>=8,'Held touch must continue receiving refreshes');
  const sorted=latencies.sort((a,b)=>a-b),p95=sorted[Math.floor((sorted.length-1)*.95)];
  assert(p95<150,`Touch p95 ${p95.toFixed(1)} ms exceeds input freshness`);
  assert.equal(controls.length,0,'Navigation must not send device commands');assert.deepEqual(errors,[]);
  await page.setViewportSize({width:390,height:844});await page.locator('#language').selectOption('ru');await page.waitForTimeout(250);
  assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);
  if(process.env.USC_SCREENSHOT)await page.screenshot({path:process.env.USC_SCREENSHOT,fullPage:true});
  console.log(JSON.stringify({passed:true,fps,frameBytes:after.frameBytes,frameMs:after.lastFrameMs,touchP95Ms:p95,touchMaxMs:sorted.at(-1),touchRequests:latencies.length,frameErrors:after.frameErrors,errors}));
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
