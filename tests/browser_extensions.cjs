// Real browser input and typed peripheral dialogs against an isolated desktop runtime.
const assert=require('node:assert/strict');
const {chromium}=require(process.env.PLAYWRIGHT_MODULE||'playwright');
(async()=>{
 let page;const base=process.env.USC_PREVIEW_URL,browser=await chromium.launch({executablePath:'/usr/bin/chromium',headless:true,args:['--no-sandbox','--no-proxy-server']});
 try{
  page=await browser.newPage({viewport:{width:1440,height:1080}});const errors=[],sent=[];
  await page.addInitScript(()=>Object.defineProperty(crypto,'randomUUID',{value:undefined}));
  page.on('pageerror',e=>errors.push(e.message));page.on('request',r=>{if(r.url().endsWith('/api/v1/command'))sent.push(r.postDataJSON());});
  const api=async(path,body)=>{const response=await fetch(base+'/api/v1/'+path,{method:body===undefined?'GET':'POST',headers:{'Content-Type':'application/json','X-USC-Request':'1'},body:body===undefined?undefined:JSON.stringify(body)});const value=await response.json();if(!response.ok)throw Error(JSON.stringify(value));return value;};
  const save=async config=>{const trial=await api('config/stage',{expectedRevision:config.revision,config});await api('config/confirm',{revision:trial.revision});};
  await page.goto(base);await page.waitForFunction(()=>document.querySelectorAll('.web-widget').length===2);await page.locator('#language').selectOption('en');
  assert((await api('state')).devices.every(d=>d.simulated));
  // Keep handlers installed: removing a pending route may auto-continue it before its delayed callback.
  let slowState=true,slowAck=false,offline=false;const delayed=[];
  await page.route('**/api/v1/state',async route=>{if(offline)return route.abort();if(slowState)await new Promise(r=>setTimeout(r,80));await route.continue();});
  await page.route('**/api/v1/command',async route=>{if(offline)return route.abort();if(!slowAck||route.request().postDataJSON().op!=='jog')return route.continue();delayed.push(Date.now());const response=await route.fetch();await new Promise(r=>setTimeout(r,650));await route.fulfill({response});});
  const hold=page.locator('[data-device="rotor"]').getByRole('button',{name:'Azimuth right',exact:true});await hold.scrollIntoViewIfNeeded();const box=await hold.boundingBox();
  await page.mouse.move(box.x+box.width/2,box.y+box.height/2);await page.mouse.down();
  try{for(let i=0;i<6;i++){await page.waitForTimeout(500);if(i>=2)assert((await api('state')).devices.find(d=>d.id==='rotor').busy,'held motion continues beyond one second');}}finally{await page.mouse.up();}
  await page.waitForTimeout(300);assert(!(await api('state')).devices.find(d=>d.id==='rotor').busy);
  assert(sent.filter(c=>c.op==='jog').length>=8);assert(sent.every(c=>/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(c.request)),'LAN HTTP request IDs are UUIDs');
  slowState=false;
  const pressHold=async()=>{await hold.hover();await page.mouse.down();};
  slowAck=true;
  await pressHold();try{await page.waitForTimeout(3200);assert((await api('state')).devices.find(d=>d.id==='rotor').busy,'delayed ACKs keep held movement active');}finally{await page.mouse.up();}
  slowAck=false;console.log('ACK_TIMING',delayed.map(at=>at-delayed[0]));assert(delayed.length>=4);assert(delayed.slice(1).every((at,i)=>at-delayed[i]<840),'slow ACKs must not add another 200 ms delay');await page.waitForTimeout(200);
  await pressHold();await page.waitForTimeout(400);offline=true;
  await page.waitForTimeout(1400);assert(!(await api('state')).devices.find(d=>d.id==='rotor').busy,'lost browser renewals expire');await page.mouse.up();offline=false;await page.waitForTimeout(300);
  const tuner=page.locator('[data-device="tuner"]');await tuner.getByRole('button',{name:'controlled',exact:true}).click();await tuner.getByRole('button',{name:'BYPASS',exact:true}).click();await page.waitForTimeout(150);assert.equal((await api('state')).devices.find(d=>d.id==='tuner').mode,'bypass');assert(await tuner.getByRole('button',{name:'BYPASS',exact:true}).evaluate(b=>b.classList.contains('selected')));
  await tuner.getByRole('button',{name:'BYPASS',exact:true}).click();await page.waitForTimeout(150);assert.equal((await api('state')).devices.find(d=>d.id==='tuner').mode,'controlled');
  let config=await api('config');const proposal=await api('config/propose-device',{expectedRevision:config.revision,options:{kind:'matrix',backend:'simulation',antennas:2,label:'Switch'}});await save(proposal.config);
  await page.reload();await page.waitForFunction(()=>document.querySelectorAll('.web-widget').length===3);
  const matrix=page.locator('[data-device="'+proposal.id+'"]');await matrix.getByRole('button',{name:'GND',exact:true}).click();await page.waitForTimeout(250);assert(await matrix.getByRole('button',{name:'GND',exact:true}).evaluate(b=>b.classList.contains('selected')));
  config=await api('config');config.hardware.buses=[{id:'panel_i2c',port:0,sda:7,scl:8}];config.hardware.io=[{id:'expander',driver:'pcf8575',bus:'panel_i2c',address:32,channels:16,safe:Array(16).fill(true),outputs:Array(16).fill(false),pullups:Array(16).fill(true)}];await save(config);
  await page.reload();await page.waitForFunction(()=>document.querySelectorAll('.web-widget').length===3);await page.locator('[data-tab="devices"]').click();await page.getByText('Hardware buses and channels',{exact:true}).click();
  const channel=page.getByLabel('Pinout channel',{exact:true});await channel.selectOption('8');await page.waitForFunction(()=>document.querySelector('.chip-pinout .pin-selected[data-pin="13"]'));
  assert.equal(await page.locator('.pin-selected text').textContent(),'13 P10');
  let pinRequest=0;await page.route('**/api/v1/pinout/pcf8575',async route=>{const request=++pinRequest;await new Promise(resolve=>setTimeout(resolve,request===1?180:10));await route.continue();});
  await channel.selectOption('7');await channel.selectOption('8');await page.waitForTimeout(300);assert.equal(await page.locator('.pin-selected text').textContent(),'13 P10','late pinout response cannot replace the selected channel');await page.unrouteAll({behavior:'wait'});

  if(process.env.USC_SCREENSHOT)await page.screenshot({path:process.env.USC_SCREENSHOT,fullPage:true});
  await page.setViewportSize({width:390,height:844});assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);
  if(process.env.USC_SCREENSHOT)await page.screenshot({path:process.env.USC_SCREENSHOT.replace('.png','-mobile.png'),fullPage:true});await page.setViewportSize({width:1440,height:1080});
  await page.locator('[data-tab="network"]').click();await page.locator('#displayOptions').click();
  const dialog=page.locator('#stationDialog');await dialog.getByLabel('Automatic brightness',{exact:true}).check();await dialog.getByLabel('Photoresistor ADC GPIO',{exact:true}).fill('49');await dialog.getByLabel('Manual brightness (%)',{exact:true}).fill('60');
  await dialog.getByRole('button',{name:'Save display settings',exact:true}).click();await page.waitForFunction(()=>!document.querySelector('#stationDialog').open);
  config=await api('config');assert(config.setup.backlight.automatic);assert.equal(config.hardware.io.find(d=>d.id===config.setup.backlight.sensor.device).pins[0],49);await api('brightness',{brightness:42});await page.waitForTimeout(150);assert.equal((await api('state')).display.brightness,42);assert(!(await api('config')).setup.backlight.automatic);
  await page.locator('[data-tab="devices"]').click();await page.locator('#physicalControls').click();await dialog.getByRole('button',{name:'Add encoder',exact:true}).click();await page.waitForFunction(()=>document.querySelector('#stationDialog [aria-label="Degrees per detent"]'));
  await dialog.getByLabel('Degrees per detent',{exact:true}).fill('2');await dialog.getByLabel('Degrees per detent',{exact:true}).dispatchEvent('change');await dialog.getByRole('button',{name:'Save controls',exact:true}).click();await page.waitForFunction(()=>!document.querySelector('#stationDialog').open);
  config=await api('config');assert.equal(config.controls[0].encoder.step,2);assert(!config.controls[0].joystick);
  await page.locator('#serialConnections').click();await dialog.getByLabel('TX GPIO',{exact:true}).fill('32');await dialog.getByLabel('RX GPIO',{exact:true}).fill('33');await dialog.getByRole('button',{name:'Save serial connection',exact:true}).click();await page.waitForFunction(()=>!document.querySelector('#stationDialog').open);
  config=await api('config');assert.equal(config.network.bluetooth.mode,'hc05');assert.equal(config.network.bluetooth.device,'rotor');
  await page.locator('#serialConnections').click();await dialog.getByLabel('Serial service',{exact:true}).selectOption('controller');await dialog.getByLabel('UART number',{exact:true}).fill('2');
  for(const [label,value]of[['TX GPIO','50'],['RX GPIO','51'],['DE GPIO','52']])await dialog.getByLabel(label,{exact:true}).fill(value);
  await dialog.getByRole('button',{name:'Save serial connection',exact:true}).click();await page.waitForFunction(()=>!document.querySelector('#stationDialog').open);
  config=await api('config');const serial=config.network.peers.find(p=>p.transport==='modbus');assert.equal(serial.role,'controller');assert.equal(serial.device,'rotor');assert.equal(serial.parity,1);
  await page.locator('#serialConnections').click();await dialog.getByRole('button',{name:'Edit '+serial.id,exact:true}).click();await dialog.getByLabel('Baud rate',{exact:true}).fill('19200');await dialog.getByRole('button',{name:'Save serial connection',exact:true}).click();await page.waitForFunction(()=>!document.querySelector('#stationDialog').open);
  config=await api('config');assert.equal(config.network.peers.filter(p=>p.transport==='modbus').length,1);assert.equal(config.network.peers.find(p=>p.id===serial.id).baud,19200);
  await page.locator('[data-tab="network"]').click();await page.locator('#firmwareUpdates').click();
  assert.equal(await dialog.getByLabel('Repository (owner/name)',{exact:true}).inputValue(),'');await dialog.getByRole('button',{name:'Save release source',exact:true}).click();await page.waitForTimeout(150);assert.equal((await api('config')).setup.firmware.repository,'');
  await dialog.getByRole('button',{name:'×',exact:true}).click();
  await page.setViewportSize({width:390,height:844});await page.locator('#language').selectOption('ru');await page.locator('#displayOptions').click();assert.equal(await page.evaluate(()=>document.documentElement.scrollWidth>innerWidth),false);
  if(process.env.USC_SCREENSHOT)await page.screenshot({path:process.env.USC_SCREENSHOT.replace('.png','-brightness-mobile.png'),fullPage:true});
  assert.deepEqual(errors,[]);console.log(JSON.stringify({passed:true,checks:['three-second hold with delayed state','network loss stops','LAN UUIDs','bypass toggle','GND selected','physical IC pin number','mobile pinout','ADC setup and brightness API','encoder instead of joystick','HC-05 binding','Modbus controller and editing','blank release source','Russian mobile settings'],errors}));
 }catch(e){console.error('DOM',await page?.locator('#stationDialog').innerText(), 'NOTICE',await page?.locator('#notice').innerText());if(process.env.USC_SCREENSHOT)await page?.screenshot({path:process.env.USC_SCREENSHOT.replace('.png','-failure.png'),fullPage:true});throw e;}finally{await page?.unrouteAll({behavior:"wait"});await browser.close();}
})().catch(e=>{console.error(e);process.exitCode=1;});
