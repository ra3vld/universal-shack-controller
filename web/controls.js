// SPDX-License-Identifier: GPL-3.0-or-later
// Browser controls keep their own layout; commands use the shared guarded runtime.
import {digitalChannelField,matrixSignalFields} from './peripherals.js';
export function createStationUi({api,command,getConfig,getState,getStateAge=()=>0,reload,notice,language}) {
 const root=document.getElementById('deviceCards'),cache=new Map(),filters=new Map(),histories=new Map(),historyModes=new Map();
 const text=(en,ru)=>language()==='ru'?ru:en;
 const el=(tag,cls,value)=>{const o=document.createElement(tag);if(cls)o.className=cls;if(value!==undefined)o.textContent=value;return o;};
 const number=n=>Number.isFinite(n)?n.toFixed(1):'—';
 const actionTitle=(op,index=0)=>({stop:'STOP',confirm:text('Confirm','Подтвердить'),memory_tune:'MEM TUNE',full_tune:'FULL TUNE',bypass:'BYPASS',antenna:'ANT '+(index+1),mode:text('Change mode','Сменить режим'),preset:'P'+(index+1),route:'ANT '+(index+1),disconnect:'GND',reset_fault:text('Reset fault','Сброс ошибки')}[op]||op);
 const button=(parent,label,action,cls='')=>{const b=el('button',cls,label);b.type='button';b.onclick=async()=>{try{await action();}catch(e){notice(e.message,true);}};parent.append(b);return b;};
 const input=(parent,label,type='number',value='')=>{const l=el('label','',label),i=el('input');i.type=type;i.value=value;i.setAttribute('aria-label',label);l.append(i);parent.append(l);return i;};
 const uuid=()=>{const a=crypto.getRandomValues(new Uint8Array(16));a[6]=(a[6]&15)|64;a[8]=(a[8]&63)|128;return [...a].map((v,i)=>([4,6,8,10].includes(i)?'-':'')+v.toString(16).padStart(2,'0')).join('');};
 const owner='web-hold:'+uuid();
 let jog=null,serial=0,keyboardDevice=null;const keys=new Set();
 async function sendJog(session,release=false){
  const s=getState(),d=s.devices.find(d=>d.id===session.device);
  if(!d)return;
  // Never renew a gesture across a restart or device reinstallation.
  if(!release&&(s.boot!==session.boot||d.epoch!==session.epoch||getStateAge()>500)){stopJog();return;}
  const reply=await api('command',{device:d.id,request:uuid(),owner,
   epoch:session.epoch,expires:(s.now+Math.floor(getStateAge())+900)>>>0,leaseMs:1000,gesture:session.gesture,serial:++serial,
   op:release?'release':'jog',a:session.az,b:session.el,absoluteSpeed:!!session.absoluteSpeed});
  if(!release&&!['success','accepted','running'].includes(reply.result))throw Error(reply.detail||reply.result);
 }
 function stopJog(){const previous=jog;jog=null;if(previous){clearTimeout(previous.timer);sendJog(previous,true).catch(()=>{});}}
 function startJog(device,az,elValue,absoluteSpeed=false){
  stopJog();const s=getState(),d=s.devices.find(d=>d.id===device);if(!d?.connected)return;
  const session={device,az,el:elValue,absoluteSpeed,epoch:d.epoch,boot:s.boot,gesture:(Date.now()>>>0)||1};jog=session;
  const renew=async()=>{if(jog!==session)return;const started=performance.now();try{await sendJog(session);}catch(e){notice(e.message,true);stopJog();return;}
   // A delayed acknowledgement already consumed the renewal interval.
   // Задержанное подтверждение уже заняло интервал продления.
   if(jog===session)session.timer=setTimeout(renew,Math.max(0,200-(performance.now()-started)));};renew();
 }
 window.addEventListener('blur',stopJog);document.addEventListener('visibilitychange',()=>{if(document.hidden)stopJog();});
 const keyboardAxes=()=>({az:(keys.has('ArrowRight')?1:0)-(keys.has('ArrowLeft')?1:0),el:(keys.has('ArrowUp')?1:0)-(keys.has('ArrowDown')?1:0)});
 function selectKeyboard(id){keyboardDevice=id;for(const c of cache.values())c.card.classList.toggle('keyboard-selected',c.w.device===id);}
 root.addEventListener('pointerdown',e=>{const card=e.target.closest('.web-widget');const d=getState().devices.find(d=>d.id===card?.dataset.device);if(d?.kind==='rotator')selectKeyboard(d.id);});
 root.addEventListener('focusin',e=>{const card=e.target.closest('.web-widget');const d=getState().devices.find(d=>d.id===card?.dataset.device);if(d?.kind==='rotator')selectKeyboard(d.id);});
 document.addEventListener('keydown',e=>{
  if(!e.key.startsWith('Arrow')||!['ArrowLeft','ArrowRight','ArrowUp','ArrowDown'].includes(e.key)||e.ctrlKey||e.altKey||e.metaKey||
    /^(INPUT|SELECT|TEXTAREA)$/.test(e.target.tagName)||e.target.isContentEditable||document.querySelector('dialog[open]')||root.closest('[hidden]'))return;
  const d=getState().devices.find(d=>d.id===keyboardDevice&&d.kind==='rotator');if(!d||!d.connected)return;
  e.preventDefault();if(keys.has(e.key))return;keys.add(e.key);const v=keyboardAxes();if(jog?.device===d.id){jog.az=v.az;jog.el=d.capabilities.el?v.el:0;}else startJog(d.id,v.az,d.capabilities.el?v.el:0);
 });
 document.addEventListener('keyup',e=>{if(!keys.delete(e.key))return;e.preventDefault();const v=keyboardAxes();if(keys.size&&jog?.device===keyboardDevice){jog.az=v.az;jog.el=getState().devices.find(d=>d.id===keyboardDevice)?.capabilities.el?v.el:0;}else stopJog();});
 window.addEventListener('blur',()=>keys.clear());document.addEventListener('visibilitychange',()=>{if(document.hidden)keys.clear();});
 window.addEventListener('pointerup',stopJog);window.addEventListener('pointercancel',stopJog);
 function hold(parent,label,id,az,elValue,description){const b=el('button','hold',label);b.type='button';if(description){b.setAttribute('aria-label',description);b.title=description;}b.onpointerdown=e=>{e.preventDefault();b.setPointerCapture(e.pointerId);startJog(id,az,elValue);};b.onlostpointercapture=stopJog;parent.append(b);return b;}
 function shown(d){
  const now=getState().now;let f=filters.get(d.id);
  if(!f||f.epoch!==d.epoch){f={epoch:d.epoch,at:now,stopped:now,az:d.az,el:d.el,moving:d.busy};filters.set(d.id,f);}
  if(d.busy||f.moving){f.stopped=now;f.az=d.az;f.el=d.el;}
  else for(const axis of ['az','el']){if(!Number.isFinite(f[axis])||((now-f.stopped)>>>0)<5000)f[axis]=d[axis];else if(Number.isFinite(d[axis]))f[axis]+=(d[axis]-f[axis])*(-Math.expm1(-((now-f.at)>>>0)/2000));}
  f.at=now;f.moving=d.busy;return f;
 }
 function defaults(){return getConfig().devices.map(d=>({id:'web-'+d.id,device:d.id,type:d.kind+'.full',size:'full',parameter:d.kind==='rotator'?'az':'swr',action:'stop',index:0}));}
 function widgets(){return getConfig().setup?.webWidgets??defaults();}
 function openDialog(title){stopJog();keys.clear();const dialog=document.getElementById('stationDialog');dialog.replaceChildren();
  const head=el('div','section-title');head.append(el('h2','',title));button(head,'×',()=>dialog.close());dialog.append(head);
  const body=el('div','dialog-body');dialog.append(body);dialog.showModal();return {dialog,body};}
 async function saveConfig(next){const r=await api('config/stage',{expectedRevision:next.revision,config:next});await api('config/confirm',{revision:r.revision});await reload();}
 async function settings(id){
  const config=getConfig(),device=config.devices.find(d=>d.id===id);if(!device)return;
  const {dialog,body}=openDialog(device.label||id),fields=(await api('settings-catalog'))[id]||[];
  const form=el('form','device-settings-groups'),changes={},groups=new Map();const remote=['g5500_hud','ldg_http'].includes(device.driver);let current={};
  form.onsubmit=e=>e.preventDefault();
  if(remote){try{current=await api('remote',{device:id,path:'/api/status',method:'GET'});
   if(device.kind==='rotator'){
    const motion=await api('remote',{device:id,path:'/api/motion',method:'GET'});current.settings={};
    for(const [axis,a]of(motion.axes||[]).entries()){const prefix=axis?'el':'az';current.settings[prefix+'RegulatorMode']=a.regulatorMode;for(const [key,value]of Object.entries(a))if(key!=='regulatorMode')current.settings[prefix+'Motion'+key[0].toUpperCase()+key.slice(1)]=value;}
   }}catch(e){body.append(el('p','fault',text('Controller unavailable: ','Контроллер недоступен: ')+e.message));}
  }
  if(device.kind==='rotator'&&['simulation','local'].includes(device.driver))current=await api('rotator/'+id+'/state');
  const get=(o,path)=>path.split('.').reduce((a,k)=>a?.[k],o);
  const nativeLink=device.peer&&config.network.peers?.find(p=>p.id===device.peer);
  if(nativeLink?.host||nativeLink?.url){const a=el('a','button-link',text('Open controller settings','Открыть настройки контроллера'));a.href=nativeLink.url||'http://'+nativeLink.host;a.target='_blank';a.rel='noopener';body.append(a);}
  for(const f of fields){
   let group=groups.get(f.group);if(!group){const section=el('details'),title=({'Device':text('Device','Устройство'),'Calibration / Калибровка':text('Calibration','Калибровка'),'Bands / Диапазоны':text('Bands','Диапазоны')})[f.group]||f.group;section.append(el('summary','',title));section.open=f.group==='Device';group=el('div','settings-form');section.append(group);form.append(section);groups.set(f.group,group);}
   let value=get(device,f.path);if(value===undefined&&f.path.startsWith('settings.'))value=current.settings?.[f.path.slice(9)]??current[f.path.slice(9)];
   if(value===undefined)value=({'voltage':12,'meterScale':1000,'meterStyle':'bar','tuningSettings.swr_threshold':2,'antennaNames.0':'ANT 1','antennaNames.1':'ANT 2'})[f.path]??(f.path.startsWith('antennaSettings.bands.')?0:undefined);
   const label=el('label','',f[language()]||f.en);let control;
   if(f.type==='select'){control=el('select');for(const v of f.choices.split('|')){const option=el('option','',v);option.value=v;control.append(option);}if(value!==undefined)control.value=value;}
   else{control=el('input');control.type=f.type==='bool'?'checkbox':f.type==='number'?'number':'text';if(f.type==='bool')control.checked=value===true||value==='true'||value==='1';else control.value=value??'';
    if(f.type==='number'){control.min=f.min;control.max=f.max;control.step='any';}}
   control.name=f.path;control.setAttribute('aria-label',f[language()]||f.en);
   control.onchange=()=>{changes[f.path]=f.type==='bool'?control.checked:f.type==='number'||f.path.startsWith('antennaSettings.bands.')?Number(control.value):control.value;};
   label.append(control);group.append(label);
  }
  body.append(form);button(body,text('Save settings','Сохранить настройки'),async()=>{
   if(remote){const form={};for(const [key,value]of Object.entries(changes))if(key.startsWith('settings.'))form[key.slice(9)]=value;
    if(Object.keys(form).length)await api('remote',{device:id,expectedRevision:config.revision,path:'/api/settings',method:'POST',form});
    const common=Object.fromEntries(Object.entries(changes).filter(([key])=>!key.startsWith('settings.')));
    if(Object.keys(common).length)await api('device-settings',{device:id,expectedRevision:config.revision,changes:common});
   }else await api('device-settings',{device:id,expectedRevision:config.revision,changes});dialog.close();await reload();},'primary');
  if(device.kind==='matrix'&&device.driver==='local')button(body,'PTT / TX inhibit',()=>{
   let draft=structuredClone(getConfig());const {dialog,body}=openDialog('PTT / TX inhibit');
   const draw=async()=>{body.replaceChildren();await matrixSignalFields(body,{config:draft,id,api,language,onChange:async next=>{draft=next;await draw();}});
    button(body,text('Add PCF8575','Добавить PCF8575'),async()=>{const r=await api('config/digital',{expectedRevision:draft.revision,config:draft,op:'expander'});draft=r.config;await draw();});
    button(body,text('Save signals','Сохранить сигналы'),async()=>{await saveConfig(draft);dialog.close();},'primary');
   };return draw();
  });
  if(device.kind==='rotator'){
   const presets=el('details');presets.append(el('summary','',text('Presets','Пресеты')));
   const pform=el('div','form-grid'),slot=input(pform,text('Preset 1–4','Пресет 1–4'),'number',1),label=input(pform,text('Preset name','Имя пресета'),'text',''),az=input(pform,'AZ','number',getState().devices.find(d=>d.id===id)?.az??0),elev=input(pform,'EL','number',getState().devices.find(d=>d.id===id)?.el??0);
   presets.append(pform);button(presets,text('Save preset','Сохранить пресет'),()=>command(id,'save_preset',{index:Number(slot.value)-1,a:Number(az.value),b:Number(elev.value),label:label.value}));body.append(presets);
   rotatorTools(body,dialog,device,current,remote);
  }
  if(device.peer){
   const peer=config.network.peers?.find(p=>p.id===device.peer);
   if(peer){const section=el('details');section.append(el('summary','',text('Connection','Подключение')));const grid=el('div','form-grid'),values={};
    const transport=peer.transport||'udp',spec=transport==='udp'?[['host','Host','Адрес'],['port','Port','Порт',1,65535],['key','Peer key','Ключ']]:transport==='ldg_http'?[['url','HTTP URL','HTTP URL'],['username','Username','Пользователь'],['password','Password','Пароль']]:transport==='ldg_mqtt'?[['baseTopic','MQTT topic','Топик MQTT']]:['uart','rs485'].includes(transport)?[['uart','UART','UART',1,4],['baud','Baud rate','Скорость UART',1200,2000000],['tx','TX pin','Вывод TX',0,54],['rx','RX pin','Вывод RX',0,54],...(transport==='rs485'?[['de','DE pin','Вывод DE',0,54]]:[])]:[];
    for(const [key,en,ru,min,max]of spec){
     const i=input(grid,text(en,ru),min!==undefined?'number':key==='password'||key==='key'?'password':'text',peer[key]??'');if(min!==undefined){i.min=min;i.max=max;}i.onchange=()=>values[key]=min!==undefined?Number(i.value):i.value;
    }
    section.append(grid);button(section,text('Save connection','Сохранить подключение'),async()=>{const next=structuredClone(config),p=next.network.peers.find(p=>p.id===device.peer);Object.assign(p,values);await saveConfig(next);dialog.close();},'primary');body.append(section);
   }
  }
 }
 function rotatorTools(body,dialog,device,initial,remote){
  const id=device.id;let latest=initial;
  const read=()=>remote?api('remote',{device:id,path:'/api/status',method:'GET'}):api('rotator/'+id+'/state');
  const invoke=async(path,form)=>{
   latest=await read();const s=getState().devices.find(d=>d.id===id);form={...form,rangeRevision:latest.rangeRevision};
   const r=remote?await api('remote',{device:id,expectedRevision:getState().revision,path:'/api/'+path,method:'POST',form})
    :await api('rotator/'+id+'/'+path,{epoch:s.epoch,expectedRevision:getState().revision,form});
   await reload();latest=await read();show();return r;
  };
  const tools=el('details');tools.append(el('summary','',text('Motion autotune and coast measurement','Автоподбор привода и измерение выбега')));
  const grid=el('div','form-grid');tools.append(grid);
  const axis=el('select');axis.setAttribute('aria-label',text('Experiment axis','Ось измерения'));
  for(const v of ['az','el']){const o=el('option','',v.toUpperCase());o.value=v;axis.append(o);}grid.append(axis);
  const mode=el('select');for(const v of ['simple','cascade']){const o=el('option','',v);o.value=v;mode.append(o);}grid.append(mode);
  const travel=input(grid,text('Experiment travel (degrees)','Ход измерения (градусы)'),'number',30),limit=input(grid,text('Output limit (%)','Ограничение выхода (%)'),'number',50);
  const advanced=el('details');advanced.append(el('summary','',text('Autotune methodology','Методика автоподбора')));const options={};
  for(const [key,en,ru,value]of[
   ['tuneSearchStartPercent','Initial output (%)','Начальный выход (%)',5],['tuneSearchStepPercent','Output step (%)','Шаг выхода (%)',5],
   ['tuneWorkingFraction','Working fraction','Рабочая доля',.5],['tuneLambdaFactor','Lambda factor','Коэффициент лямбда',1],['tunePositionGainFactor','Position gain factor','Коэффициент усиления позиции',1],
   ['tuneStages','Stage mask (kick 1, model 2, minimum 4, slow 8, fast 16)','Маска этапов (старт 1, модель 2, минимум 4, медленно 8, быстро 16)',31],['tuneStartupObservationMs','Startup observation (ms)','Наблюдение старта (мс)',500],
   ['tunePlateauMinMs','Minimum plateau (ms)','Минимум плато (мс)',200],['tunePlateauTimeoutMs','Plateau timeout (ms)','Тайм-аут плато (мс)',2500]])
   options[key]=input(advanced,text(en,ru),'number',initial.autotune?.options?.[key]??value);
  tools.append(advanced);const report=el('pre','experiment-status');tools.append(report);
  const show=()=>{const t=latest.autotune||{},c=latest.coast||{};report.textContent=[
   text('Autotune: ','Автоподбор: ')+(t.phase||'—')+(t.reason?' · '+t.reason:''),
   text('Validation error: ','Ошибка проверки: ')+number(t.validationError)+'°',
   text('Coast: ','Выбег: ')+(c.phase??'—')+(c.reason?' · '+c.reason:''),
   ...(c.degrees||[]).map((v,i)=>(i?'EL':'AZ')+' − '+number(v[0])+'° / + '+number(v[1])+'°')].join('\n');};show();
  button(tools,text('Center axis','Поставить ось в центр'),()=>invoke('motion/autotune',{action:'center',axis:axis.value}));
  button(tools,text('Start autotune','Начать автоподбор'),()=>invoke('motion/autotune',{action:'start',axis:axis.value,mode:mode.value,travel:Number(travel.value),outputLimit:Number(limit.value),id:latest.autotune?.id??0,...Object.fromEntries(Object.entries(options).map(([k,v])=>[k,Number(v.value)]))}),'primary');
  button(tools,text('Cancel autotune','Отменить автоподбор'),()=>invoke('motion/autotune',{action:'cancel',id:latest.autotune?.id??0}));
  button(tools,text('Apply autotune result','Применить результат автоподбора'),()=>invoke('motion/autotune',{action:'apply',id:latest.autotune?.id??0}));
  for(const direction of [0,1])button(tools,text('Measure coast ','Измерить выбег ')+(direction?'+':'−'),()=>invoke('motion/coast',{action:'start',axis:axis.value==='el'?1:0,direction,travel:Number(travel.value)}));
  button(tools,text('Cancel coast','Отменить измерение выбега'),()=>invoke('motion/coast',{action:'cancel'}));
  button(tools,text('Apply coast result','Применить измеренный выбег'),()=>invoke('motion/coast',{action:'apply',axis:axis.value==='el'?1:0}));
  button(tools,'STOP',()=>command(id,'stop'),'danger');button(tools,text('Refresh results','Обновить результаты'),async()=>{latest=await read();show();});body.append(tools);
  if(!remote&&device.axes?.length){
   const calibration=el('details');calibration.append(el('summary','',text('Multipoint calibration','Многоточечная калибровка')));const draft=structuredClone(device.axes);
   for(const [index,a]of draft.entries()){
    calibration.append(el('h3','',index?'EL':'AZ'));const rows=el('div');calibration.append(rows);a.points??=[];
    const draw=()=>{rows.replaceChildren();a.points.forEach((p,i)=>{const row=el('div','form-grid'),raw=input(row,text('Sensor 0–1','Датчик 0–1'),'number',p.raw),angle=input(row,text('Angle (degrees)','Угол (градусы)'),'number',p.angle);raw.step=angle.step='any';raw.onchange=()=>p.raw=Number(raw.value);angle.onchange=()=>p.angle=Number(angle.value);
     button(row,text('Capture sensor','Считать датчик'),async()=>{const state=await read();if(!Number.isFinite(state.raw?.[index]))throw Error(text('Sensor unavailable','Датчик недоступен'));p.raw=state.raw[index];raw.value=p.raw;});button(row,'×',()=>{a.points.splice(i,1);draw();});rows.append(row);});};draw();
    button(calibration,text('Add calibration point','Добавить точку калибровки'),()=>{if(a.points.length<32){a.points.push({raw:a.points.length?1:0,angle:a.points.length?a.maximum:a.minimum});draw();}});
    button(calibration,text('Use endpoint calibration','Использовать калибровку по концам'),()=>{a.points=[];draw();});
   }
   button(calibration,text('Save calibration','Сохранить калибровку'),async()=>{const next=structuredClone(getConfig()),d=next.devices.find(d=>d.id===id);d.axes=draft;await saveConfig(next);dialog.close();},'primary');body.append(calibration);
  }
 }
 function faults(){const {body}=openDialog(text('All faults','Все ошибки'));const s=getState();const all=[s.fault,...s.devices.flatMap(d=>[d.fault&&`${d.label}: ${d.fault}`,!d.connected&&`${d.label}: ${text('offline','нет связи')}`])].filter(Boolean);for(const e of all)body.append(el('p','fault',e));if(!all.length)body.append(el('p','',text('No faults','Ошибок нет')));}
 function axisDiagram(axis){
  const svg=(tag,attrs={})=>{const node=document.createElementNS('http://www.w3.org/2000/svg',tag);for(const [key,value]of Object.entries(attrs))node.setAttribute(key,value);return node;};
  const figure=el('figure','rotator-gauge'),caption=el('figcaption','',axis.toUpperCase()),dial=el('button','position-diagram'+(axis==='az'?' web-dial':''));
  dial.type='button';dial.dataset.axis=axis;dial.setAttribute('aria-label',axis==='az'?text('Set azimuth','Задать азимут'):text('Set elevation','Задать элевацию'));
  dial.title=axis==='az'?text('Click a direction to move the antenna','Нажмите направление для движения антенны'):text('Click an elevation to move the antenna','Нажмите угол для движения антенны');
  const drawing=svg('svg',{viewBox:'0 0 240 240','aria-hidden':'true'}),cy=axis==='az'?120:160;
  const tick=(label,x,y)=>{const t=svg('text',{x,y,'text-anchor':'middle','dominant-baseline':'middle'});t.textContent=label;drawing.append(t);};
  if(axis==='az'){
   drawing.append(svg('circle',{cx:120,cy,r:86,class:'gauge-track'}));
   for(const [label,x,y]of [[text('N','С'),120,19],[text('E','В'),222,120],[text('S','Ю'),120,223],[text('W','З'),18,120]])tick(label,x,y);
   for(let angle=0;angle<360;angle+=30){const r=angle*Math.PI/180;drawing.append(svg('line',{x1:120+80*Math.sin(r),y1:120-80*Math.cos(r),x2:120+87*Math.sin(r),y2:120-87*Math.cos(r),class:'gauge-tick'}));}
  }else{
   drawing.append(svg('path',{d:'M 34 160 A 86 86 0 0 1 206 160',class:'gauge-track'}));
   drawing.append(svg('line',{x1:30,y1:160,x2:210,y2:160,class:'gauge-baseline'}));
   for(let angle=0;angle<=180;angle+=30){const r=angle*Math.PI/180;drawing.append(svg('line',{x1:120+80*Math.cos(r),y1:160-80*Math.sin(r),x2:120+87*Math.cos(r),y2:160-87*Math.sin(r),class:'gauge-tick'}));}
   tick('0°',224,164);tick('90°',120,52);tick('180°',18,164);
  }
  const current=svg('g',{class:'gauge-current'}),target=svg('g',{class:'gauge-target',hidden:''});
  current.append(svg('line',axis==='az'?{x1:120,y1:cy,x2:120,y2:cy-68}:{x1:120,y1:cy,x2:188,y2:cy}));
  current.append(svg('path',{d:axis==='az'?'M 120 42 L 114 55 L 126 55 Z':'M 198 160 L 185 154 L 185 166 Z'}));
  target.append(svg('path',{d:'M 0 -7 L 7 0 L 0 7 L -7 0 Z'}));
  drawing.append(current,svg('circle',{cx:120,cy,r:4,class:'gauge-hub'}),target);
  dial.append(drawing);const range=el('div','gauge-range');figure.append(caption,dial,range);
  return {figure,dial,current,target,range,axis,cy};
 }
 function updateDiagram(g,d,value){
  const axis=g.axis,min=d[axis==='az'?'minimumAz':'minimumEl'],max=d[axis==='az'?'maximumAz':'maximumEl'];
  g.dial.disabled=!d.connected||getStateAge()>500||d.ageMs>1000||![value,min,max].every(Number.isFinite)||min>=max;
  g.current.toggleAttribute('hidden',!Number.isFinite(value));
  if(Number.isFinite(value))g.current.setAttribute('transform','rotate('+(axis==='az'?value:-value)+' 120 '+g.cy+')');
  g.range.textContent=number(min)+'–'+number(max)+'°';
  const target=d[axis==='az'?'targetAz':'targetEl'],pending=d[axis==='az'?'pendingAz':'pendingEl'];
  g.target.toggleAttribute('hidden',g.dial.disabled||!Number.isFinite(target));g.target.classList.toggle('pending',!!pending);
  if(Number.isFinite(target)){
   const r=target*Math.PI/180,x=120+86*(axis==='az'?Math.sin(r):Math.cos(r)),y=g.cy-86*(axis==='az'?Math.cos(r):Math.sin(r));
   g.target.setAttribute('transform','translate('+x+' '+y+')');g.target.dataset.value=String(target);
  }else delete g.target.dataset.value;
 }
 async function diagramTarget(c,axis,e){
  if(c.diagrams[axis].dial.disabled||e.button>0)return;
  const d=getState().devices.find(d=>d.id===c.w.device);if(!d?.connected||getStateAge()>500||d.ageMs>1000)return;
  const min=d[axis==='az'?'minimumAz':'minimumEl'],max=d[axis==='az'?'maximumAz':'maximumEl'];
  if(![min,max,d.az,...(d.capabilities.el?[d.el]:[])].every(Number.isFinite))return;
  let value;
  if(e.detail===0){if(c[axis].value==='')return;value=Number(c[axis].value);}
  else{
   const b=c.diagrams[axis].dial.getBoundingClientRect(),x=(e.clientX-b.x)*240/b.width-120,y=(e.clientY-b.y)*240/b.height-(axis==='az'?120:160),radius=Math.hypot(x,y);
   if(radius<12||radius>112||(axis==='el'&&y>1))return;
   value=axis==='az'?(Math.atan2(x,-y)*180/Math.PI+360)%360:Math.atan2(-y,x)*180/Math.PI;
   if(axis==='az'){
    const first=Math.ceil((min-value)/360),last=Math.floor((max-value)/360);
    const turn=Math.round((d.az-value)/360);
    value+=360*(first<=last?Math.max(first,Math.min(last,turn)):turn);
   }
  }
  if(!Number.isFinite(value))return;
  value=Math.max(min,Math.min(max,Math.round(value*10)/10));
  // Preserve the other axis's accepted destination, never an unsent form draft.
  // Сохраняем принятую цель другой оси, а не несохранённое значение формы.
  const a=axis==='az'?value:d.busy&&!d.pendingAz&&Number.isFinite(d.targetAz)?d.targetAz:d.az;
  const b=!d.capabilities.el?0:axis==='el'?value:d.busy&&!d.pendingEl&&Number.isFinite(d.targetEl)?d.targetEl:d.el;
  stopJog();keys.clear();await command(d.id,'target',{a,b,external:false});
 }
 function makeCard(w,d){const card=el('article','card web-widget '+(w.size||'full'));card.dataset.device=d.id;card.dataset.kind=d.kind;card.dataset.widget=w.id;card.tabIndex=0;card.setAttribute('aria-label',d.label);const c={card,w,buttons:[]};
  const head=el('div','section-title');c.title=el('h2');head.append(c.title);button(head,'⚙',()=>settings(d.id));card.append(head);c.status=el('div','badge');card.append(c.status);c.reading=el('div','reading');card.append(c.reading);
  const controls=el('div','widget-controls');card.append(controls);c.controls=controls;
  const cmd=(label,op,args={},cls='')=>{const b=button(controls,label,()=>command(d.id,op,typeof args==='function'?args():args),cls);c.buttons.push({b,op,index:args.index});return b;};
  if(d.kind==='tuner'&&w.type!=='value'&&w.type!=='button'&&w.type!=='status'){
   c.history=el('details','telemetry-history');c.history.append(el('summary','',text('Power and SWR history','История мощности и КСВ')));c.chart=el('canvas');c.chart.width=640;c.chart.height=180;c.history.append(c.chart);c.minutes=30;
   const range=el('select');for(const m of [1,5,15,30]){const o=el('option','',m+' min');o.value=m;range.append(o);}range.value=30;range.onchange=()=>c.minutes=Number(range.value);c.history.append(range);button(c.history,text('Clear','Очистить'),()=>histories.delete(d.id));c.card.append(c.history);
   const tx=input(c.history,text('TX time only','Только время TX'),'checkbox');tx.checked=historyModes.get(d.id)||false;tx.onchange=()=>{historyModes.set(d.id,tx.checked);histories.delete(d.id);};
   c.history.append(el('p','',text('FWD blue · REF amber · SWR pink · marks: mode / antenna / band','FWD синий · REF жёлтый · КСВ розовый · отметки: режим / антенна / диапазон')));
  }
  if(w.type==='value'){c.reading.dataset.parameter=w.parameter;return c;}
  if(w.type==='status'){button(controls,text('Details','Подробнее'),faults);return c;}
  if(w.type==='button'){cmd(w.parameter||actionTitle(w.action,w.index||0),w.action,{index:w.index||0,input:w.input||0});return c;}
  if(d.kind==='rotator'){
   const position=el('div','rotator-position'+(!d.capabilities.el?' single-axis':''));c.diagrams={};
   for(const axis of d.capabilities.el?['az','el']:['az']){const g=axisDiagram(axis);c.diagrams[axis]=g;g.dial.onclick=e=>diagramTarget(c,axis,e).catch(e=>notice(e.message,true));position.append(g.figure);}
   card.insertBefore(position,c.reading);c.targetReading=el('div','rotator-target');card.insertBefore(c.targetReading,controls);
   const legend=el('div','gauge-legend');legend.append(el('span','current-key',text('Arrow: position','Стрелка: положение')),el('span','target-key',text('Diamond: target','Ромб: цель')));card.insertBefore(legend,controls);
   const targets=el('div','pair');c.az=input(targets,'AZ','number',d.targetAz??d.az??0);c.el=input(targets,'EL','number',d.targetEl??d.el??0);for(const i of [c.az,c.el])i.oninput=()=>i.dataset.dirty='1';controls.append(targets);
   c.el.parentElement.hidden=!d.capabilities.el;if(!d.capabilities.el)c.az.parentElement.style.gridColumn='1 / -1';
   cmd(text('Go to target','К цели'),'target',()=>({a:Number(c.az.value),b:d.capabilities.el?Number(c.el.value):0}));const stop=cmd('STOP','stop',{},'danger axis-stop');c.confirm=cmd(text('Confirm','Подтвердить'),'confirm');
   cmd(text('Manual','Ручной'),'mode',{index:0});cmd(text('Auto','Авто'),'mode',{index:1});cmd(text('Auto 1 hour','Авто 1 час'),'mode',{index:2});
   const held=el('div','manual-controls'+(!d.capabilities.el?' single-axis':''));
   for(const [direction,glyph,a,b,description]of [
    ['up','↑',0,1,text('Elevation up','Элевация вверх')],['left','←',-1,0,text('Azimuth left','Азимут влево')],
    ['right','→',1,0,text('Azimuth right','Азимут вправо')],['down','↓',0,-1,text('Elevation down','Элевация вниз')]
   ]){if(b&&!d.capabilities.el)continue;const button=hold(held,glyph,d.id,a,b,description);button.dataset.direction=direction;c.buttons.push({b:button,op:'jog'});}
   held.append(stop);controls.append(held);
   c.swipe=el('div','swipe-pad',text('Drag for speed · release to stop','Тяните для скорости · отпустите для остановки'));let origin;
   c.swipe.onpointerdown=e=>{origin={x:e.clientX,y:e.clientY};c.swipe.setPointerCapture(e.pointerId);startJog(d.id,0,0,true);};
   c.swipe.onpointermove=e=>{if(origin&&jog?.device===d.id){jog.az=Math.max(-1,Math.min(1,(e.clientX-origin.x)/100));jog.el=d.capabilities.el?Math.max(-1,Math.min(1,(origin.y-e.clientY)/100)):0;}};
   c.swipe.onpointerup=c.swipe.onpointercancel=c.swipe.onlostpointercapture=()=>{origin=null;stopJog();};controls.append(c.swipe);
   if(d.capabilities.speed){const speeds=el('div','pair speed-controls');for(const [axis,key] of [[0,'speedAz'],[1,'speedEl']]){if(axis&&!d.capabilities.el)continue;const i=input(speeds,axis?'EL %':'AZ %','range',d[key]??50);i.min=1;i.max=100;i.onchange=()=>command(d.id,'speed',{index:axis,a:Number(i.value)}).catch(e=>notice(e.message,true));}controls.append(speeds);}
   const presets=el('div','preset-controls');for(let i=0;i<4;i++){const b=button(presets,'P'+(i+1),()=>command(d.id,'preset',{index:i}));c.buttons.push({b,op:'preset',index:i});}controls.append(presets);
  }else if(d.kind==='tuner'){
   c.meters=el('div','web-meters');c.bars=[];for(const key of ['forward','reflected']){const box=el('div','meter');box.append(el('span','',key==='forward'?'FWD':'REF'));const track=el('div','meter-track'),bar=el('div','meter-fill');track.append(bar);const value=el('strong');box.append(track,value);c.meters.append(box);c.bars.push({bar,value,key});}card.insertBefore(c.meters,c.reading);
   cmd('MEM TUNE','memory_tune',{},'primary');cmd('FULL TUNE','full_tune');cmd('BYPASS','bypass');for(let i=0;i<d.capabilities.ports;i++)cmd(getConfig().devices.find(x=>x.id===d.id)?.antennaNames?.[i]||'ANT '+(i+1),'antenna',{index:i});
   for(const [i,m] of ['manual','auto','controlled'].entries())cmd(m,'mode',{index:i});
  }else for(let input=0;input<d.capabilities.inputs;input++){
   const group=el('div','route-row');group.append(el('span','','IN '+(input+1)));for(let i=0;i<d.capabilities.ports;i++){const b=button(group,'ANT '+(i+1),()=>command(d.id,'route',{index:i,input}));c.buttons.push({b,op:'route',index:i,input});}
   const ground=button(group,'GND',()=>command(d.id,'disconnect',{input}));c.buttons.push({b:ground,op:'disconnect',input});controls.append(group);
  }
  return c;
 }
 function render(state,config){
  if(!config)return;const ids=new Set();
  for(const w of widgets()){
   const d=state.devices.find(d=>d.id===w.device);if(!d)continue;ids.add(w.id);const signature=JSON.stringify([w,d.capabilities,language(),config.devices.find(x=>x.id===d.id)?.antennaNames]);let c=cache.get(w.id);
   if(c&&c.signature!==signature){c.card.remove();cache.delete(w.id);c=null;}
   if(!c){c=makeCard(w,d);c.signature=signature;cache.set(w.id,c);root.append(c.card);}
   c.title.textContent=d.label;c.status.textContent=[d.simulated?'SIM':'',d.connected?d.mode:text('Offline','Нет связи'),d.band,d.frequencyHz?number(d.frequencyHz/1e6)+' MHz':'',d.busy?'BUSY':'',d.fault].filter(Boolean).join(' · ');
   const s=d.kind==='rotator'?shown(d):d;c.reading.classList.toggle('high-swr',d.kind==='tuner'&&d.swr>2);c.reading.classList.toggle('raised-swr',d.kind==='tuner'&&d.swr>1.5&&d.swr<=2);
   c.reading.textContent=w.type==='value'?(w.parameter==='route'?(d.routes[w.index||0]<0?'GND':'ANT '+(d.routes[w.index||0]+1)):w.parameter.toUpperCase()+' '+number(d[w.parameter])):d.kind==='rotator'?'AZ '+number(s.az)+'°'+(d.capabilities.el?' / EL '+number(s.el)+'°':''):d.kind==='tuner'?`SWR ${number(d.swr)}`:d.routes.map(r=>r<0?'GND':'ANT '+(r+1)).join(' / ');
   for(const {b,op,index,input}of c.buttons){b.disabled=!d.connected&&op!=='stop';const selected=op==='antenna'&&d.antenna===index||op==='route'&&d.routes[input]===index||op==='disconnect'&&d.routes[input]<0||op==='bypass'&&d.mode==='bypass';b.classList.toggle('selected',selected);b.setAttribute('aria-pressed',String(selected));}
   if(c.az){
    for(const [i,n]of[[c.az,d.targetAz??d.az],[c.el,d.targetEl??d.el]])if(!i.dataset.dirty&&document.activeElement!==i)i.value=n??'';
    c.confirm.hidden=!(d.pendingAz||d.pendingEl);
    for(const [axis,g]of Object.entries(c.diagrams))updateDiagram(g,d,s[axis]);
    const targets=(d.capabilities.el?['az','el']:['az']).filter(axis=>Number.isFinite(d[axis==='az'?'targetAz':'targetEl']));
    c.targetReading.hidden=!d.connected||!targets.length;
    c.targetReading.textContent=(d.pendingAz||d.pendingEl?text('Awaiting confirmation: ','Ожидает подтверждения: '):text('Target: ','Цель: '))+targets.map(axis=>axis.toUpperCase()+' '+number(d[axis==='az'?'targetAz':'targetEl'])+'°').join(' / ');
   }
   if(c.bars){const cfg=config.devices.find(x=>x.id===d.id),scale=cfg.meterScale||1000;c.meters.classList.toggle('needle-style',cfg.meterStyle==='needle');for(const {key,bar,value}of c.bars){const n=Math.max(0,d[key]||0),fraction=cfg.meterLog?Math.log1p(n)/Math.log1p(scale):n/scale;bar.style.height=Math.min(100,fraction*100)+'%';value.textContent=number(d[key])+' W';}}
  }
  for(const [id,c]of cache)if(!ids.has(id)){c.card.remove();cache.delete(id);}
  for(const d of state.devices.filter(d=>d.kind==='tuner')){
   let h=histories.get(d.id);if(!h||h.epoch!==d.epoch){h={epoch:d.epoch,samples:[],at:state.now,clock:0,segment:0,tx:false,mark:''};histories.set(d.id,h);}
   if(((state.now-h.at)>>>0)>=500){const elapsed=Math.min(1000,(state.now-h.at)>>>0);h.at=state.now;const tx=d.txKnown?d.txActive:d.connected&&d.forward>0,only=historyModes.get(d.id)||false;
    if(tx!==h.tx){h.segment++;h.tx=tx;}if(!only||tx){h.clock+=elapsed;const mark=[d.mode,d.antenna,d.band].join(' / ');h.samples.push({at:only?h.clock:state.now,sourceAt:state.now,segment:h.segment,mark:mark!==h.mark?mark:'',fwd:d.forward,ref:d.reflected,swr:d.swr,valid:d.connected});h.mark=mark;}
    const now=only?h.clock:state.now;while(h.samples.length&&now-h.samples[0].at>1800000)h.samples.shift();}
  }
  for(const c of cache.values())if(c.history?.open){const h=histories.get(c.w.device);if(!h)continue;const ctx=c.chart.getContext('2d'),width=640,height=180;ctx.clearRect(0,0,width,height);ctx.strokeStyle='#294359';ctx.strokeRect(0,0,width,height);const from=(historyModes.get(c.w.device)?h.clock:state.now)-c.minutes*60000,rows=h.samples.filter(p=>p.at>=from),scale=Math.max(1,...rows.map(p=>p.fwd||0));
   for(const [key,color,max]of[['fwd','#64cfff',scale],['ref','#f0b85c',scale],['swr','#eb87b5',5]]){ctx.beginPath();ctx.strokeStyle=color;let previous=null;for(const p of rows){if(!p.valid||!Number.isFinite(p[key])){previous=null;continue;}const x=(p.at-from)/(c.minutes*60000)*width,y=height-Math.min(1,p[key]/max)*(height-8);if(!previous||p.sourceAt-previous.sourceAt>1500||p.segment!==previous.segment)ctx.moveTo(x,y);else ctx.lineTo(x,y);previous=p;}ctx.stroke();}
   ctx.strokeStyle='#98aac1';ctx.font='10px system-ui';ctx.fillStyle='#98aac1';for(const p of rows)if(p.mark){const x=(p.at-from)/(c.minutes*60000)*width;ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,height);ctx.stroke();ctx.fillText(p.mark,x+3,12);}
  }
  const errors=state.devices.filter(d=>d.fault||!d.connected);document.getElementById('webFaults').textContent=text('Faults','Ошибки')+': '+errors.length;
 }
 function editLayout(){const snapshot=structuredClone(getConfig());const {dialog,body}=openDialog(text('Web widget layout','Раскладка веб-виджетов'));const rows=structuredClone(widgets());
  const draw=()=>{body.replaceChildren();rows.forEach((w,i)=>{const row=el('div','web-layout-row');row.append(el('strong','',getConfig().devices.find(d=>d.id===w.device)?.label||w.device));
   const select=(values,current,onchange)=>{const s=el('select');for(const [v,label]of values){const o=el('option','',label);o.value=v;s.append(o);}s.value=current;s.onchange=()=>onchange(s.value);row.append(s);};
   const kind=getConfig().devices.find(d=>d.id===w.device)?.kind;
   select([['full',text('Full','Полный')],['medium',text('Medium','Средний')],['small',text('Small','Маленький')]],w.size||'full',v=>{w.size=v;if(v==='small'&&!['value','button','status'].includes(w.type)){w.type='value';w.parameter=kind==='rotator'?'az':kind==='tuner'?'swr':'route';}draw();});
   select([[w.device&&getConfig().devices.find(d=>d.id===w.device)?.kind+'.full',text('Control widget','Управление')],['value',text('Reading','Показание')],['button',text('Action','Действие')],['status',text('Status','Состояние')]],w.type,v=>{w.type=v;if(v==='button')w.parameter='';draw();});
   if(w.type==='value')select((kind==='rotator'?['az','el','speedAz','speedEl']:kind==='tuner'?['forward','reflected','swr']:['route']).map(v=>[v,v]),w.parameter||'az',v=>w.parameter=v);
   if(w.type==='button'){const ops=kind==='rotator'?['stop','confirm','mode','preset']:kind==='tuner'?['memory_tune','full_tune','bypass','antenna','mode']:['route','disconnect','reset_fault'];if(!ops.includes(w.action))w.action=ops[0];select(ops.map(v=>[v,actionTitle(v,w.index||0)]),w.action,v=>w.action=v);const ix=input(row,text('Port / preset / mode from 1','Порт / пресет / режим с 1'),'number',(w.index||0)+1);ix.min=1;ix.onchange=()=>w.index=Number(ix.value)-1;if(kind==='matrix'){const i=input(row,text('Input from 1','Вход с 1'),'number',(w.input||0)+1);i.min=1;i.onchange=()=>w.input=Number(i.value)-1;}}
   button(row,'↑',()=>{if(i){[rows[i-1],rows[i]]=[rows[i],rows[i-1]];draw();}});button(row,'↓',()=>{if(i+1<rows.length){[rows[i],rows[i+1]]=[rows[i+1],rows[i]];draw();}});button(row,'×',()=>{rows.splice(i,1);draw();});body.append(row);
  });
  const add=el('div','actions');for(const d of getConfig().devices)button(add,'+ '+d.label,()=>{rows.push({id:'web-'+Date.now()+'-'+rows.length,device:d.id,type:d.kind+'.full',size:'full',parameter:d.kind==='rotator'?'az':'swr',action:'stop',index:0});draw();});body.append(add);
  button(body,text('Save web layout','Сохранить веб-раскладку'),async()=>{const next=structuredClone(snapshot);next.setup??={};next.setup.webWidgets=rows;await saveConfig(next);dialog.close();},'primary');};draw();
 }
 async function addDevice(){
  const {dialog,body}=openDialog(text('Add a device','Добавить устройство'));
  const form=el('div','form-grid');body.append(form);const kind=el('select');kind.setAttribute('aria-label',text('Device type','Тип устройства'));
  for(const [v,en,ru]of[['rotator','Rotator','Поворотка'],['tuner','Tuner','Тюнер'],['matrix','Antenna switch','Переключатель антенн']]){const o=el('option','',text(en,ru));o.value=v;kind.append(o);}form.append(kind);
  const backend=el('select');backend.setAttribute('aria-label',text('Connection','Подключение'));form.append(backend);
  const backends={rotator:['simulation','yaesu','separate_pwm','dir_pwm','bts7960'],tuner:['simulation','ldg'],matrix:['simulation','gpio','pcf8575','pca9685','74hc595']};
  const update=()=>{backend.replaceChildren();for(const v of backends[kind.value]){const o=el('option','',v);o.value=v;backend.append(o);}};kind.onchange=update;update();
  const name=input(form,text('Name','Имя'),'text',''),axes=input(form,text('Axes 1–2','Осей 1–2'),'number',2),antennas=input(form,text('Antennas 1–32','Антенн 1–32'),'number',4),address=input(form,text('I2C address (decimal)','Адрес I2C (десятичный)'),'number',0);
  axes.min=1;axes.max=2;antennas.min=1;antennas.max=32;address.min=0;address.max=127;
  const activeLow=input(form,text('Active low','Активный низкий уровень'),'checkbox'),ptt=input(form,'PTT','checkbox'),inhibit=input(form,'TX inhibit','checkbox');
  const signalSource=(label)=>{const row=el('label','',label),s=el('select');s.setAttribute('aria-label',label);
   for(const [value,title]of [['gpio','GPIO'],['relay',text('Relay expander','Расширитель реле')],...(getConfig().hardware.io||[]).filter(i=>i.driver==='pcf8575').map(i=>[i.id,i.id]),['newpcf',text('New PCF8575','Новый PCF8575')]]){const o=el('option','',title);o.value=value;s.append(o);}row.append(s);form.append(row);return s;};
  const pttIo=signalSource(text('PTT input source','Источник входа PTT')),inhibitIo=signalSource(text('TX inhibit output source','Источник выхода TX inhibit'));
  const sources=()=>{for(const [select,inputSignal]of [[pttIo,true],[inhibitIo,false]]){const option=select.querySelector('option[value="relay"]');option.disabled=kind.value!=='matrix'||!(inputSignal?backend.value==='pcf8575':['pcf8575','pca9685','74hc595'].includes(backend.value));if(option.disabled&&select.value==='relay')select.value='gpio';select.disabled=kind.value!=='matrix'||!(inputSignal?ptt.checked:inhibit.checked);}};
  form.addEventListener('change',sources);sources();
  const wiring=el('div');body.append(wiring);let candidate=null,assignments=[];
  form.oninput=()=>{candidate=null;assignments=[];wiring.replaceChildren();};
  const preview=async()=>{candidate=await api('config/propose-device',{expectedRevision:getState().revision,options:{kind:kind.value,backend:backend.value,label:name.value,axes:Number(axes.value),antennas:Number(antennas.value),address:Number(address.value),activeLow:activeLow.checked,ptt:ptt.checked,inhibit:inhibit.checked,pttIo:pttIo.value,inhibitIo:inhibitIo.value},pins:assignments});
   const draw=async()=>{wiring.replaceChildren();for(const w of candidate.wiring){const row=el('label','',w.label);wiring.append(row);if(w.scope==='signal'){await digitalChannelField(row,{config:candidate.config,locator:{device:candidate.id,signal:w.field,index:w.index},api,language,onChange:async next=>{candidate.config=next;await draw();},label:w.label});}else if(w.gpio>=0){const select=el('select');for(const gpio of w.choices){const o=el('option','','GPIO '+gpio);o.value=gpio;select.append(o);}select.value=w.gpio;select.disabled=!w.editable;select.onchange=async()=>{assignments=assignments.filter(p=>p.wire!==w.wire);assignments.push({wire:w.wire,gpio:Number(select.value)});try{await preview();}catch(e){notice(e.message,true);}};row.append(select);}}};await draw();
  };
  button(body,text('Show wiring','Показать подключение'),preview);
  button(body,text('Add and save','Добавить и сохранить'),async()=>{if(!candidate)await preview();await saveConfig(candidate.config);dialog.close();},'primary');
 }
 document.getElementById('webFaults').onclick=faults;document.getElementById('editWebLayout').onclick=editLayout;
 document.getElementById('addDeviceWeb').onclick=addDevice;
 return {render,settings,stopJog};
}
