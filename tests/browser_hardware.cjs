// Typed hardware editing against a fresh simulation-only instance.
const assert=require('node:assert/strict');
const {chromium}=require(process.env.PLAYWRIGHT_MODULE||'playwright');
(async()=>{
 const browser=await chromium.launch({executablePath:'/usr/bin/chromium',headless:true,args:['--no-sandbox','--no-proxy-server']});
 try {
  const page=await browser.newPage({viewport:{width:1440,height:1000}}),errors=[];
  page.on('pageerror',e=>errors.push(e.message));
  await page.goto(process.env.USC_PREVIEW_URL);
  await page.waitForFunction(()=>document.querySelectorAll('.web-widget').length===2);
  await page.locator('#language').selectOption('en');
  const api=(path,body)=>page.evaluate(async({path,body})=>{const r=await fetch('/api/v1/'+path,{method:body===undefined?'GET':'POST',headers:{'Content-Type':'application/json','X-USC-Request':'1'},body:body===undefined?undefined:JSON.stringify(body)});if(!r.ok)throw Error(await r.text());return r.json();},{path,body});
  const original=await api('config');assert((await api('state')).devices.every(d=>d.simulated));
  original.setup??={};original.setup.webWidgets=original.devices.map(d=>({id:'web-'+d.id,device:d.id,type:d.kind+'.full',size:'full'}));
  const staged=await api('config/stage',{expectedRevision:original.revision,config:original});await api('config/confirm',{revision:staged.revision});await page.reload();
  await page.locator('[data-tab="devices"]').click();await page.locator('#addDeviceWeb').click();
  const dialog=page.locator('#stationDialog');await dialog.getByLabel('Device type',{exact:true}).selectOption('matrix');
  await dialog.getByLabel('Connection',{exact:true}).selectOption('gpio');await dialog.getByLabel('Antennas 1–32',{exact:true}).fill('2');
  await dialog.getByRole('button',{name:'Add and save',exact:true}).click();await page.waitForFunction(()=>!document.querySelector('#stationDialog').open);
  const saved=await api('config');assert.equal(saved.devices.length,3);assert.equal(saved.setup.webWidgets.length,3);assert.equal(saved.setup.webWidgets.at(-1).size,'full');
  await page.locator('[data-tab="operate"]').click();await page.waitForFunction(()=>document.querySelectorAll('.web-widget').length===3);
  await page.locator('[data-tab="devices"]').click();await page.getByText('Hardware buses and channels',{exact:true}).click();
  const pins=page.locator('#ioEditor [data-io-key="pins"]');assert.equal(await pins.count(),1);
  const choices=await page.locator('#ioEditor [data-io-key="driver"] option').allTextContents();assert(choices.includes('mt6701')&&choices.includes('as5600'));
  await pins.fill('7, 8');await pins.dispatchEvent('change');await page.locator('#saveDevices').click();await page.waitForTimeout(200);
  assert.equal((await api('config')).revision,saved.revision);assert.deepEqual((await api('config')).hardware,saved.hardware);
  await pins.fill('32, 33');await pins.dispatchEvent('change');await page.getByRole('button',{name:'Add I²C bus',exact:true}).click();
  await page.locator('#saveDevices').click();await page.waitForTimeout(300);await page.locator('#confirmDevices').click();await page.waitForTimeout(300);
  const final=await api('config');assert.equal(final.hardware.buses[0].port,0);assert.equal(final.hardware.buses[0].sda,7);assert.equal(final.hardware.buses[0].scl,8);
  if(process.env.USC_SCREENSHOT)await page.screenshot({path:process.env.USC_SCREENSHOT,fullPage:true});
  await page.setViewportSize({width:390,height:844});await page.waitForTimeout(100);assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);assert.deepEqual(errors,[]);
  console.log(JSON.stringify({passed:true,checks:['typed I/O','invalid trial rejected','shared touch bus valid','new device appended to custom web layout','mobile width'],errors}));
 }finally{await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
