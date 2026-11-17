// SPDX-License-Identifier: GPL-3.0-or-later
export function occupiedChannels(config,id) {
 const used=new Set();const visit=v=>{if(!v||typeof v!=='object')return;if(v.device===id&&Number.isInteger(v.channel))used.add(v.channel);for(const value of Object.values(v))visit(value);};
 visit(config.devices);visit(config.controls);visit(config.setup);return [...used];
}
export async function renderPinout(parent,driver,channel,api,language=()=> 'en',occupied=[]) {
 const request=Symbol();parent.pinoutRequest=request;parent.replaceChildren();if(!['pcf8575','pca9685','74hc595'].includes(driver))return;
 const chip=await api('pinout/'+driver);if(!parent.isConnected||parent.pinoutRequest!==request)return;
 const bank=driver==='74hc595'?Math.floor(channel/8):0;
 const count=chip.pins.length/2,height=90+count*25,svg=document.createElementNS('http://www.w3.org/2000/svg','svg');
 svg.setAttribute('viewBox',`0 0 410 ${height}`);svg.setAttribute('role','img');svg.setAttribute('aria-label',`${chip.name} ${chip.package}, CH ${channel}`);svg.classList.add('chip-pinout');
 const add=(tag,attrs,text)=>{const n=document.createElementNS(svg.namespaceURI,tag);for(const [k,v]of Object.entries(attrs))n.setAttribute(k,String(v));if(text!==undefined)n.textContent=text;svg.append(n);return n;};
 add('rect',{x:135,y:50,width:140,height:count*25+12,rx:9,fill:'#1b2938',stroke:'#50667c'});
 add('circle',{cx:150,cy:64,r:4,fill:'#dce9ef'});
 add('text',{x:205,y:20,'text-anchor':'middle',fill:'#e8eff8','font-size':17},driver==='74hc595'?chip.name.replace(/ \/ U\d+$/,'')+' / U'+(bank+1):chip.name);
 add('text',{x:205,y:40,'text-anchor':'middle',fill:'#98aac1','font-size':12},chip.package+(language()==='ru'?' · вид сверху':' · top view'));
 for(let row=0;row<count;row++)for(let side=0;side<2;side++){
  const p=chip.pins[side?chip.pins.length-1-row:row],actual=p.channel<0?-1:p.channel+bank*8,selected=actual===channel,y=57+row*25;
  const group=add('g',{'data-pin':p.number,'data-channel':actual,'aria-label':`${p.label}, pin ${p.number}${actual>=0?', channel '+actual:''}`});
  const pad=document.createElementNS(svg.namespaceURI,'rect');for(const[k,v]of Object.entries({x:side?275:110,y,width:25,height:15,rx:2,fill:selected?'#7edbc5':'#526775'}))pad.setAttribute(k,v);group.append(pad);
  const text=add('text',{x:side?306:104,y:y+12,'text-anchor':side?'start':'end',fill:selected?'#7edbc5':'#c2d0df','font-size':13,'font-weight':selected?700:400},`${p.number} ${p.label}`);group.append(text);
  group.classList.toggle('pin-selected',selected);
  group.classList.toggle('pin-used',occupied.includes(actual)&&!selected);
 }
 parent.append(svg);
}
export async function digitalChannelField(parent,{config,locator,api,language,onChange,label='Channel'}) {
 const response=await api('config/digital',{expectedRevision:config.revision,config,...locator});
 if(!parent.isConnected)return;
 const profile=config.controls?.find(p=>p.id===locator.profile),device=config.devices.find(d=>d.id===locator.device);
 const binding=profile?profile.buttons[locator.index||0].channel:device?.[locator.signal]?.[locator.index||0];
 const row=document.createElement('label');row.textContent=label;const select=document.createElement('select');select.setAttribute('aria-label',label);
 for(const choice of response.choices){const option=document.createElement('option');option.value=JSON.stringify({device:choice.device,channel:choice.channel});option.textContent=choice.label+(choice.used?(language()==='ru'?' / занят':' / used'):'');option.disabled=choice.used;select.append(option);}
 select.value=JSON.stringify({device:binding.device,channel:binding.channel});row.append(select);parent.append(row);
 const change=async next=>{select.disabled=true;const body=parent.closest('.dialog-body');if(body){body.inert=true;body.setAttribute('aria-busy','true');}try{const result=await api('config/digital',{expectedRevision:config.revision,config,...locator,op:'bind',binding:next});await onChange(result.config);}finally{select.disabled=false;if(body){body.inert=false;body.removeAttribute('aria-busy');}}};
 select.onchange=()=>change({...JSON.parse(select.value),inverted:!!binding.inverted}).catch(e=>{select.setCustomValidity(e.message);select.reportValidity();});
 const invert=document.createElement('label'),checkbox=document.createElement('input');checkbox.type='checkbox';checkbox.checked=!!binding.inverted;checkbox.setAttribute('aria-label',label+' LOW');invert.textContent=language()==='ru'?'Активный LOW':'Active LOW';invert.append(checkbox);parent.append(invert);
 checkbox.onchange=()=>change({...binding,inverted:checkbox.checked}).catch(e=>{checkbox.setCustomValidity(e.message);checkbox.reportValidity();});
 const io=config.hardware.io.find(i=>i.id===binding.device);
 if(io&&['pcf8575','pca9685','74hc595'].includes(io.driver)){const details=document.createElement('details'),summary=document.createElement('summary'),diagram=document.createElement('div');summary.textContent=language()==='ru'?'Распиновка':'Pinout';details.append(summary,diagram);parent.append(details);await renderPinout(diagram,io.driver,binding.channel,api,language,occupiedChannels(config,io.id));}return response;
}
export async function matrixSignalFields(parent,{config,id,api,language,onChange}) {
 const device=config.devices.find(d=>d.id===id),ru=language()==='ru';
 for(const [signal,flag,title]of [['ptt','requirePtt',ru?'PTT — вход передачи':'PTT — transmit input'],['inhibit','useInhibit',ru?'TX inhibit — выход запрета':'TX inhibit — inhibit output']]) {
  const box=document.createElement('fieldset'),legend=document.createElement('legend');legend.textContent=title;box.append(legend);parent.append(box);
  const enabled=document.createElement('input');enabled.type='checkbox';enabled.checked=device.matrix[flag]??true;enabled.setAttribute('aria-label',title);box.append(enabled);
  enabled.onchange=async()=>{enabled.disabled=true;try{const r=await api('config/digital',{expectedRevision:config.revision,config,op:'signal',device:id,signal,enabled:enabled.checked});await onChange(r.config);}catch(e){enabled.checked=!enabled.checked;enabled.setCustomValidity(e.message);enabled.reportValidity();}finally{enabled.disabled=false;}};
  for(let index=0;index<(device[signal]||[]).length;index++)await digitalChannelField(box,{config,locator:{device:id,signal,index},api,language,onChange,label:(signal==='ptt'?'PTT':'TX inhibit')+' '+(index+1)});
 }
}
export function createPeripherals({api,getConfig,reload,notice,language}) {
 const text=(en,ru)=>language()==='ru'?ru:en;
 const el=(tag,value)=>{const e=document.createElement(tag);if(value!==undefined)e.textContent=value;return e;};
 function dialog(title){const d=document.getElementById('stationDialog');d.replaceChildren();const head=el('div');head.className='section-title';head.append(el('h2',title));const close=el('button','×');close.onclick=()=>d.close();head.append(close);d.append(head);const body=el('div');body.className='dialog-body';d.append(body);d.showModal();return {d,body};}
 function field(parent,label,type,value){const l=el('label',label),i=el('input');i.type=type;i.setAttribute('aria-label',label);if(type==='checkbox')i.checked=!!value;else i.value=value??'';l.append(i);parent.append(l);return i;}
 function button(parent,label,fn){const b=el('button',label);b.onclick=async()=>{try{await fn();}catch(e){notice(e.message,true);}};parent.append(b);return b;}
 async function save(c){const r=await api('config/stage',{expectedRevision:c.revision,config:c});await api('config/confirm',{revision:r.revision});await reload();}
 async function display(){
  const current=await api('display'),config=structuredClone(getConfig()),{d,body}=dialog(text('Display brightness','Яркость экрана'));
  body.append(el('p',text('Photoresistor divider: 3.3 V and GND; connect its midpoint to an ADC input.','Делитель с фоторезистором: 3,3 В и GND; среднюю точку подключите к входу ADC.')));
  const form=el('div');form.className='settings-form';body.append(form);
  const inputs={};for(const [key,en,ru,type,value]of[
   ['automatic','Automatic brightness','Автоматическая яркость','checkbox',current.automatic],['manual','Manual brightness (%)','Ручная яркость (%)','number',current.manual],
   ['minimum','Minimum brightness (%)','Минимальная яркость (%)','number',current.minimum],['maximum','Maximum brightness (%)','Максимальная яркость (%)','number',current.maximum],
   ['dark_adc','ADC in darkness (0–4095)','ADC в темноте (0–4095)','number',current.dark_adc],['bright_adc','ADC in light (0–4095)','ADC на свету (0–4095)','number',current.bright_adc]])inputs[key]=field(form,text(en,ru),type,value);
  let gpio='';const sensor=current.sensor;for(const io of config.hardware.io||[])if(io.id===sensor?.device)gpio=io.pins?.[sensor.channel]??'';
  const pin=field(form,text('Photoresistor ADC GPIO','GPIO ADC фоторезистора'),'number',gpio);pin.min=0;pin.max=54;
  const status=el('p',current.state.rawAdc===undefined?text('No sensor reading','Нет показания датчика'):'ADC '+current.state.rawAdc);body.append(status);
  for(const point of ['dark_adc','bright_adc'])button(body,point==='dark_adc'?text('Capture darkness','Запомнить темноту'):text('Capture light','Запомнить свет'),async()=>{const io=config.hardware.io.find(i=>i.driver==='adc'&&i.pins.includes(Number(pin.value)));if(!io)throw Error(text('Save the sensor GPIO and restart first','Сначала сохраните GPIO датчика и перезапустите устройство'));const state=await api('input-read',{channel:{device:io.id,channel:io.pins.indexOf(Number(pin.value))}});inputs[point].value=state.rawAdc;status.textContent='ADC '+state.rawAdc;});
  button(body,text('Save display settings','Сохранить настройки экрана'),async()=>{
   const settings=Object.fromEntries(Object.entries(inputs).map(([k,i])=>[k,i.type==='checkbox'?i.checked:Number(i.value)]));settings.sensor=current.sensor;
   if(settings.automatic){if(pin.value==='')throw Error(text('Select the ADC GPIO','Укажите GPIO ADC'));const gpio=Number(pin.value);let io=(config.hardware.io||[]).find(i=>i.driver==='adc'&&i.pins.includes(gpio));
    if(!io){let id='backlight-adc',suffix=1;while(config.hardware.io.some(i=>i.id===id))id='backlight-adc-'+suffix++;io={id,driver:'adc',pins:[gpio]};config.hardware.io.push(io);}
    settings.sensor={device:io.id,channel:io.pins.indexOf(gpio)};
   }
   config.setup??={};config.setup.backlight=settings;config.setup.brightness=settings.manual;
   await save(config);d.close();
  }).className='primary';
 }
 async function controls(){
  let config=structuredClone(getConfig());config.controls??=[];config.hardware.io??=[];const {d,body}=dialog(text('Physical controls','Физические органы управления'));
  let drawSerial=0,controlTarget=config.devices[0]?.id||'';
  async function edit(operation){body.inert=true;body.setAttribute('aria-busy','true');try{const r=await api('config/digital',{expectedRevision:config.revision,config,...operation});config=r.config;await draw();}finally{body.inert=false;body.removeAttribute('aria-busy');}}
  async function draw(){const serial=++drawSerial;body.inert=true;body.setAttribute('aria-busy','true');body.replaceChildren();let buttonNumber=0;
   body.append(el('p',text('Buttons connect an input to GND. Choose a channel, target and action for each button. Direction buttons run while held.','Кнопка замыкает вход на GND. Для каждой кнопки выберите канал, устройство и действие. Направление работает при удержании.')));
   const toolbar=el('div');toolbar.className='actions';const target=el('select');target.setAttribute('aria-label',text('Control target','Устройство ввода'));for(const device of config.devices){const option=el('option',device.label);option.value=device.id;target.append(option);}toolbar.append(target);body.append(toolbar);
   target.value=controlTarget;target.onchange=()=>controlTarget=target.value;
   button(toolbar,text('Add button','Добавить кнопку'),()=>edit({op:'button',target:target.value}));
   button(toolbar,text('Add PCF8575','Добавить PCF8575'),async()=>{await edit({op:'expander'});const details=body.querySelector('[data-expanders]');if(details)details.open=true;});
   const expanders=el('details');expanders.dataset.expanders='';expanders.append(el('summary',text('PCF8575 addresses','Адреса PCF8575')));body.append(expanders);
   for(const io of config.hardware.io.filter(i=>i.driver==='pcf8575')){const row=el('fieldset');row.append(el('legend',io.id+' / PCF8575'));const address=field(row,text('I2C address (decimal)','Адрес I2C (десятичный)')+' / '+io.id,'number',io.address);address.min=32;address.max=39;address.onchange=()=>io.address=Number(address.value);expanders.append(row);}
   for(const profile of config.controls){const axes=profile.encoder||profile.joystick;if(!axes&&!profile.buttons?.length)continue;const box=el(axes?'fieldset':'div');if(axes)box.append(el('legend',config.devices.find(d=>d.id===profile.target)?.label||profile.target));body.append(box);
    for(const [index,key]of (profile.buttons||[]).entries()) {
     const n=++buttonNumber,row=el('fieldset');row.dataset.buttonProfile=profile.id;row.dataset.buttonIndex=index;row.append(el('legend',text('Button ','Кнопка ')+n));box.append(row);
     const label=(en,ru)=>text('Button '+n+' '+en,'Кнопка '+n+': '+ru);
     const targetLabel=el('label',label('device','устройство')),target=el('select');target.setAttribute('aria-label',label('device','устройство'));for(const device of config.devices){const o=el('option',device.label+' ['+device.id+']');o.value=device.id;target.append(o);}target.value=profile.target;targetLabel.append(target);row.append(targetLabel);
     target.onchange=()=>edit({op:'move',profile:profile.id,index,target:target.value}).catch(e=>notice(e.message,true));
     await digitalChannelField(row,{config,locator:{profile:profile.id,index},api,language,onChange:async next=>{config=next;await draw();},label:label('channel','канал')});
     if(serial!==drawSerial)return;
     const catalog=await api('config/digital',{expectedRevision:config.revision,config,target:profile.target}),actionLabel=el('label',label('action','действие')),action=el('select');action.setAttribute('aria-label',label('action','действие'));
     if(serial!==drawSerial)return;
     for(const spec of catalog.actions){const o=el('option',spec.action);o.value=spec.action;action.append(o);}action.value=key.action;actionLabel.append(action);row.append(actionLabel);
     action.onchange=async()=>{key.action=action.value;key.index=0;key.input=0;await draw();};
     const spec=catalog.actions.find(a=>a.action===key.action);for(const [property,count,en,ru]of [['index',spec?.values,'value','параметр'],['input',spec?.inputs,'matrix input','вход матрицы']])if(count>1){const l=el('label',label(en,ru)),select=el('select');select.setAttribute('aria-label',label(en,ru));for(let v=0;v<count;v++){const o=el('option',key.action==='mode'?['manual','auto','auto_1h'][v]:String(v+1));o.value=v;select.append(o);}select.value=key[property]||0;select.onchange=()=>key[property]=Number(select.value);l.append(select);row.append(l);}
     button(row,text('Remove button','Удалить кнопку'),()=>edit({op:'remove',profile:profile.id,index}));
     for(const diagram of row.querySelectorAll(':scope > details'))row.append(diagram);
    }
    if(profile.encoder){const e=profile.encoder,axis=el('select');axis.setAttribute('aria-label',text('Encoder axis','Ось энкодера'));for(const [value,title]of[[0,'AZ'],[1,'EL']]){const o=el('option',title);o.value=value;axis.append(o);}axis.value=e.axis||0;axis.onchange=()=>e.axis=Number(axis.value);box.append(axis);
     const step=field(box,text('Degrees per detent','Градусов на щелчок'),'number',e.step??20);step.min=.1;step.max=90;step.step=.1;step.onchange=()=>e.step=Number(step.value);
     const inverse=field(box,text('Reverse encoder','Инверсия энкодера'),'checkbox',e.inverted);inverse.onchange=()=>e.inverted=inverse.checked;
     box.append(el('p',text('Encoder button stops motion and switches AZ/EL.','Кнопка энкодера останавливает движение и переключает AZ/EL.')));
    }
    if(profile.joystick){const j=profile.joystick;j.calibration??={};
     for(const axis of ['x','y'])if(j[axis]){j.calibration[axis]??={minimum:0,center:.5,maximum:1};box.append(el('h3',axis.toUpperCase()));
      for(const [point,en,ru]of[['minimum','Minimum','Минимум'],['center','Center','Центр'],['maximum','Maximum','Максимум']]){const value=field(box,text(en,ru)+' '+axis.toUpperCase(),'number',j.calibration[axis][point]);value.min=0;value.max=1;value.step=.001;value.onchange=()=>j.calibration[axis][point]=Number(value.value);
       button(box,text('Capture ','Считать ')+axis.toUpperCase()+' / '+text(en,ru),async()=>{const state=await api('inputs'),raw=state.profiles?.find(p=>p.id===profile.id)?.raw?.[axis];if(!Number.isFinite(raw))throw Error(text('Input unavailable','Вход недоступен'));j.calibration[axis][point]=raw;value.value=raw;});
      }
     }
    }
    if(axes)button(box,text('Remove control profile','Удалить профиль ввода'),()=>{config.controls=config.controls.filter(p=>p!==profile);draw();});
   }
   const axisButtons=[];
   for(const type of ['encoder','joystick'])axisButtons.push(button(body,type==='encoder'?text('Add encoder','Добавить энкодер'):text('Add joystick','Добавить джойстик'),async()=>{
    // Save the existing draft before requesting a fresh allocation.
    await save(config);config=structuredClone(getConfig());
    const proposal=await api('config/propose-inputs',{expectedRevision:config.revision,target:target.value,[type]:true,button:true});config=proposal.config;draw();
    const wiring=el('fieldset');wiring.append(el('legend',text('Assigned GPIOs','Назначенные GPIO')));
    for(const wire of proposal.wiring){if(wire.gpio<0)continue;wiring.append(el('p',wire.label+' → GPIO '+wire.gpio));}body.prepend(wiring);
   }));
   const updateAxes=()=>axisButtons.forEach(b=>b.disabled=config.devices.find(d=>d.id===target.value)?.kind!=='rotator');target.addEventListener('change',updateAxes);updateAxes();
   button(body,text('Save controls','Сохранить органы управления'),async()=>{await save(config);d.close();}).className='primary';
   body.inert=false;body.removeAttribute('aria-busy');
  }await draw();
 }
 async function serial(){
  const config=structuredClone(getConfig()),{d,body}=dialog(text('Serial connections','Последовательные подключения'));let editing='';
  const form=el('div');form.className='settings-form';body.append(form);
  const service=el('select');service.setAttribute('aria-label',text('Serial service','Последовательная служба'));
  for(const [v,en,ru]of[['hc05','Bluetooth SPP / HC-05','Bluetooth SPP / HC-05'],['uart','UART radio / AUX','Радиомост UART / AUX'],['rs485','RS-485 HUD','HUD по RS-485'],['modbus','Modbus token HUD','HUD Modbus с маркером'],['controller','Modbus controller','Контроллер Modbus']]){const o=el('option',text(en,ru));o.value=v;service.append(o);}form.append(service);
  const target=el('select');target.setAttribute('aria-label',text('Serial target','Устройство последовательного канала'));for(const device of config.devices.filter(d=>d.kind==='rotator')){const o=el('option',device.label);o.value=device.id;target.append(o);}form.append(target);
  const inputs={};for(const [key,en,ru,value]of[['uart','UART number','Номер UART',1],['tx','TX GPIO','GPIO TX',32],['rx','RX GPIO','GPIO RX',33],['de','DE GPIO','GPIO DE',34],['baud','Baud rate','Скорость UART',9600],['aux','AUX / BUSY GPIO (optional)','GPIO AUX / BUSY (необязательно)',''],['state','HC-05 STATE GPIO (optional)','GPIO STATE HC-05 (необязательно)',''],['address','Controller Modbus address','Адрес контроллера Modbus',1],['node','HUD token address','Адрес маркера HUD',201],['first','First HUD address','Первый адрес HUD',201],['count','Number of HUD nodes','Число узлов HUD',1],['intervalMs','Poll interval (ms)','Интервал опроса (мс)',100]])inputs[key]=field(form,text(en,ru),'number',value);
  const readyHigh=field(form,text('AUX ready HIGH / active LOW BUSY','AUX готов HIGH / BUSY активен LOW'),'checkbox',true);
  for(const [key,en,ru,options]of[['parity','Parity','Чётность',[[0,'None / нет'],[1,'Even / чётная'],[2,'Odd / нечётная']]],['stopBits','Stop bits','Стоповые биты',[[1,'1'],[2,'2']]]]){
   const label=el('label',text(en,ru)),select=el('select');select.setAttribute('aria-label',text(en,ru));for(const [value,title]of options){const option=el('option',title);option.value=value;select.append(option);}label.append(select);form.append(label);inputs[key]=select;
  }
  function fields(){const modbus=['modbus','controller'].includes(service.value),bt=service.value==='hc05';
   for(const key of ['de','aux','state','address','node','first','count','intervalMs','parity','stopBits'])inputs[key].parentElement.hidden=key==='de'?bt||service.value==='uart':key==='state'?!bt:key==='aux'?bt:['address','node','first','count'].includes(key)?!modbus:key==='intervalMs'?bt||modbus:bt;
   readyHigh.parentElement.hidden=bt;
  }
  function loadConnection(peer,device,kind){editing=peer.id||'';service.value=kind;target.value=device||'';target.disabled=!!editing;
   for(const [key,input]of Object.entries(inputs))input.value=peer[key]??({uart:1,tx:32,rx:33,de:34,baud:9600,address:1,node:201,first:201,count:1,intervalMs:100,parity:kind==='modbus'||kind==='controller'?1:0,stopBits:1}[key]??'');
   readyHigh.checked=peer.readyHigh??true;fields();
  }
  service.onchange=()=>{editing='';target.disabled=false;inputs.parity.value=['modbus','controller'].includes(service.value)?1:0;fields();};fields();

  const description=el('p',text('SPP is supplied by an external HC-05. UART/RS-485 HUD uses an existing G5500 controller entry. Changing wiring requires a restart.','SPP обеспечивает внешний HC-05. Для UART/RS-485 HUD выберите существующую сетевую поворотку G5500. Изменение подключения требует перезапуска.'));body.append(description);
  const saved=el('div');body.append(saved);
  for(const peer of config.network.peers||[])if(['uart','rs485','modbus'].includes(peer.transport))button(saved,text('Edit ','Изменить ')+peer.id,()=>loadConnection(peer,peer.device||config.devices.find(d=>d.peer===peer.id)?.id,peer.role==='controller'?'controller':peer.transport));
  button(saved,text('New serial connection','Новое последовательное подключение'),()=>loadConnection({},target.value,'hc05'));
  const bt=config.network.bluetooth;if(bt?.mode==='hc05')loadConnection(bt,bt.device||config.network.legacyDevice,'hc05');if(bt?.mode==='hc05')button(saved,text('Disable Bluetooth','Выключить Bluetooth'),async()=>{config.network.bluetooth={mode:'disabled'};await save(config);d.close();});
  button(body,text('Save serial connection','Сохранить последовательное подключение'),async()=>{
   const device=config.devices.find(v=>v.id===target.value);if(!device)throw Error(text('Select a rotator','Выберите поворотку'));
   const values=Object.fromEntries(Object.entries(inputs).filter(([,i])=>i.value!==''&&!i.parentElement.hidden).map(([k,i])=>[k,Number(i.value)]));
   if(service.value==='hc05'){config.network.bluetooth={mode:'hc05',device:device.id,uart:values.uart,tx:values.tx,rx:values.rx,baud:values.baud,...(values.state===undefined?{}:{state:values.state})};}
   else {
    if(service.value==='controller'&&!['local','simulation'].includes(device.driver))throw Error(text('Choose a local or simulated controller','Выберите местную или имитируемую поворотку'));
    if(service.value!=='controller'&&device.driver!=='g5500_hud')throw Error(text('Choose an existing G5500 network rotator','Выберите существующую сетевую поворотку G5500'));
    const peers=config.network.peers??=[],peer={id:editing||'serial-'+Date.now(),transport:service.value==='controller'?'modbus':service.value,...values,readyHigh:readyHigh.checked};delete peer.state;
    if(peer.transport==='uart')delete peer.de;
    if(peer.transport==='modbus'){peer.role=service.value==='controller'?'controller':'hud';if(peer.role==='controller')peer.device=device.id;else device.address=values.address;}
    const existing=peers.findIndex(p=>p.id===peer.id);if(existing<0)peers.push(peer);else peers[existing]=peer;if(service.value!=='controller')device.peer=peer.id;
   }
   await save(config);d.close();notice(text('Saved. Restart the controller to apply UART wiring.','Сохранено. Перезапустите контроллер для применения подключения UART.'));
  }).className='primary';
 }
 async function firmware(){
  const {d,body}=dialog(text('Firmware updates','Обновление прошивки')),config=getConfig();
  const source=el('fieldset');source.append(el('legend','GitHub Releases'));body.append(source);
  const repository=field(source,text('Repository (owner/name)','Репозиторий (владелец/имя)'),'text',config.setup?.firmware?.repository||'');repository.placeholder='owner/repository';
  const asset=field(source,text('Firmware asset name','Имя BIN в выпуске'),'text',config.setup?.firmware?.asset||'universal_shack_controller-jc4880p4.bin');
  const status=el('pre');status.className='experiment-status';const releaseBox=el('div');
  button(source,text('Save release source','Сохранить источник выпусков'),async()=>{await api('firmware-settings',{expectedRevision:getConfig().revision,repository:repository.value.trim(),asset:asset.value.trim()});await reload();notice(text('Release source saved','Источник выпусков сохранён'));});
  button(source,text('Check releases','Проверить выпуски'),async()=>{if(!repository.value.trim())throw Error(text('Set the repository after publishing the firmware','Укажите репозиторий после публикации прошивки'));await api('firmware',{action:'check'});await refresh();});source.append(releaseBox);
  const direct=el('fieldset');direct.append(el('legend',text('Install from URL','Установить по URL')));body.append(direct);
  const url=field(direct,'URL','url',''),digest=field(direct,text('SHA-256 (optional)','SHA-256 (необязательно)'),'text','');
  button(direct,text('Install firmware','Установить прошивку'),async()=>{await api('firmware',{action:'update_url',url:url.value.trim(),sha256:digest.value.trim().toLowerCase()});await refresh();}).className='primary';
  const arduino=el('fieldset');arduino.append(el('legend','ArduinoOTA'));body.append(arduino);
  const pass=field(arduino,text('OTA password (at least 8 characters)','Пароль OTA (не менее 8 символов)'),'password','');pass.autocomplete='new-password';
  button(arduino,text('Enable ArduinoOTA for 10 minutes','Включить ArduinoOTA на 10 минут'),async()=>{await api('firmware',{action:'arm',password:pass.value});pass.value='';await refresh();});
  button(arduino,text('Disable ArduinoOTA','Выключить ArduinoOTA'),async()=>{await api('firmware',{action:'disarm'});await refresh();});
  body.append(el('p',text('Stop the devices before installation. The new application is written to the inactive OTA partition; network and device settings are kept.','Перед установкой остановите устройства. Приложение записывается в неактивный раздел OTA; настройки сети и устройств сохраняются.')),status);
  let polling=false;
  async function refresh(){if(polling||!d.open)return;polling=true;try{const current=await api('firmware');status.textContent=[current.state,current.total?Math.round(current.received/current.total*100)+'%':'',current.error].filter(Boolean).join(' · ');
   const release=current.release;releaseBox.replaceChildren();if(release?.tag){releaseBox.append(el('p',release.tag+(release.size?' · '+release.size+' B':'')));if(release.assetUrl){button(releaseBox,text('Select this release','Выбрать этот выпуск'),()=>{url.value=release.assetUrl;digest.value=release.sha256||'';});}}
  }catch(e){status.textContent=e.message;}finally{polling=false;}}
  const timer=setInterval(refresh,1000);d.addEventListener('close',()=>clearInterval(timer),{once:true});await refresh();
 }
 return {display,controls,serial,firmware};
}
