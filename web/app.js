import {createStationUi} from '/controls.js';
import {renderPinout,occupiedChannels,createPeripherals} from '/peripherals.js';
const $=id=>document.getElementById(id);
// getRandomValues also works on LAN HTTP. / Работает и по HTTP в локальной сети.
function newId(){
 const bytes=crypto.getRandomValues(new Uint8Array(16));
 bytes[6]=(bytes[6]&15)|64;bytes[8]=(bytes[8]&63)|128;
 return Array.from(bytes,(b,i)=>([4,6,8,10].includes(i)?'-':'')+b.toString(16).padStart(2,'0')).join('');
}
const ru={firmwareUpdates:"Обновление прошивки",serialConnections:"Последовательные подключения",physicalControls:"Физические органы управления",displayOptions:"Автоматическая яркость",ioEditor:"Шины и каналы оборудования",brightness:"Яркость экрана (%)",saveBrightness:"Сохранить яркость",addDeviceWeb:"Добавить устройство",editWebLayout:"Раскладка веб-виджетов",displayMirror:"Экран устройства",reloadDevices:'Обновить с устройства',removeDevice:'Удалить',advancedDevices:'Расширенные настройки JSON',login:'Подключиться',restart:'Перезапустить контроллер',peerJson:'Удалённые устройства и TCI (JSON)',automationJson:'Правила маршрутизации по диапазонам (JSON)',operate:'Управление',layout:'Раскладка дисплея',devices:'Устройства и I/O',network:'Сеть',station:'Ваш шек',stationHint:'Состояние и управление устройствами',gestureHint:'Тяните заголовок или нижнюю полоску для прокрутки. Свайп по углу управляет антенной. Владелец жеста сохраняется до отпускания.',workspace:'Рабочее пространство',workspaceHint:'Видимая сетка внутри большого прокручиваемого поля',apply:'Применить пробно',confirm:'Сохранить изменения',rollback:'Вернуть сохранённое',page:'Страница',addPage:'Добавить страницу',deletePage:'Удалить',pageName:'Название страницы',visibleCols:'Столбцов на экране',visibleRows:'Строк на экране',fieldCols:'Столбцов в поле',fieldRows:'Строк в поле',addWidget:'Добавить виджет',device:'Устройство',widget:'Виджет',selection:'Выбранный виджет',width:'Ширина',height:'Высота',scaling:'Масштабирование',fit:'Пропорционально',stretch:'Растянуть',adaptive:'Адаптивно / пропорционально',parameter:'Параметр или надпись кнопки',action:'Действие',index:'Порт / пресет (с 0)',deleteWidget:'Удалить виджет',configHint:'Удаляйте устройства и их привязки кнопкой в списке. Примените изменения и сохраните их.',addRotor:'Добавить симулятор поворотки',addTuner:'Добавить симулятор тюнера',deviceJson:'Устройства',hardwareJson:'Шины и каналы I/O',networkHint:'Изменения сети вступают в силу после перезагрузки. Сохраняйте проверенные параметры.',wifiPassword:'Пароль Wi-Fi',editorHint:'Изменения сохраняются только после подтверждения.'};
const en=new Map([...document.querySelectorAll('[data-i]')].map(e=>[e.dataset.i,e.textContent]));
let lang=localStorage.getItem('usc-language')||'en';
function translate(){document.documentElement.lang=lang;document.querySelectorAll('[data-i]').forEach(e=>e.textContent=lang==='ru'?(ru[e.dataset.i]||en.get(e.dataset.i)):en.get(e.dataset.i));$('language').value=lang;}
$('language').onchange=()=>{lang=$('language').value;localStorage.setItem('usc-language',lang);translate();if(config){deviceList();structuredNetwork();hardwareEditor();}};translate();
let config,appliedConfig,stateReceivedAt=0,catalog=[],state={devices:[]},pageIndex=0,selected='',tab='operate',revision=0,dirty=false,busy=false;
let token=sessionStorage.getItem('usc-token')||'';
const actions=['stop','target','jog','release','mode','preset','save_preset','speed','memory_tune','full_tune','bypass','antenna','route','disconnect','reset_fault'];
function message(s,error=false){$('notice').textContent=s;$('notice').classList.toggle('error',error);}
async function api(path,body){const r=await fetch('/api/v1/'+path,{method:body===undefined?'GET':'POST',headers:{'Content-Type':'application/json','X-USC-Request':'1','Authorization':token?'Bearer '+token:''},body:body===undefined?undefined:JSON.stringify(body)});const d=await r.json();if(r.status===403)$('login').hidden=false;if(!r.ok){const error=Error(d.error||d.detail||d.result||r.status);error.status=r.status;throw error;}return d;}
$('loginButton').onclick=async()=>{token=$('loginToken').value;sessionStorage.setItem('usc-token',token);try{await load();$('login').hidden=true;await poll();}catch(e){message(e.status===409?(lang==='ru'?'Настройки изменились на устройстве. Обновите проект с устройства и повторите действие.':'Settings changed on the controller. Reload the draft and retry.'):e.message,true);}};
const handle=fn=>async(...args)=>{try{await fn(...args);}catch(e){message(e.status===409?(lang==='ru'?'Настройки изменились на устройстве. Обновите проект с устройства и повторите действие.':'Settings changed on the controller. Reload the draft and retry.'):e.message,true);}};
const option=(value,text)=>{let e=document.createElement('option');e.value=value;e.textContent=text;return e;};
function fill(select,items,value){select.replaceChildren(...items.map(([v,t])=>option(v,t)));if(value!==undefined)select.value=value;}
function page(){return config.layout.pages[pageIndex];}
function widget(){return page().widgets.find(w=>w.id===selected);}
function changed(){dirty=true;$('stage').disabled=false;}
function fields(){const p=page();for(const k of ['pageName','viewportCols','viewportRows','cols','rows'])$(k).value=p[k==='pageName'?'name':k];fill($('page'),config.layout.pages.map((p,i)=>[i,p.name]),pageIndex);fill($('screenPage'),config.layout.pages.map((p,i)=>[i,p.name]),pageIndex);fill($('widgetDevice'),config.devices.map(d=>[d.id,d.label||d.id]));widgetTypes();selection();draw();}
function widgetTypes(){const device=config.devices.find(d=>d.id===$('widgetDevice').value);fill($('widgetType'),catalog.filter(c=>['value','button','status'].includes(c.type)||c.kind===device?.kind).map(c=>[c.type,`${c.name} · ${c.cols}×${c.rows}`]));}
$('widgetDevice').onchange=widgetTypes;
function selection(){const w=widget();$('widgetSettings').hidden=!w;if(!w)return;for(const [field,key] of Object.entries({col:'col',row:'row',widgetCols:'cols',widgetRows:'rows',scale:'scale',parameter:'parameter',action:'action',widgetIndex:'index'}))$(field).value=w[key]??'';}
function fits(w,others=page().widgets){const p=page(),spec=catalog.find(c=>c.type===w.type);return Number.isInteger(w.col)&&Number.isInteger(w.row)&&w.col>=0&&w.row>=0&&w.cols>=spec.cols&&w.rows>=spec.rows&&w.col+w.cols<=p.cols&&w.row+w.rows<=p.rows&&!others.some(o=>o.id!==w.id&&w.col<o.col+o.cols&&w.col+w.cols>o.col&&w.row<o.row+o.rows&&w.row+w.rows>o.row);}
function draw(){const p=page(),field=$('field');field.style.width=p.cols*120+'px';field.style.height=p.rows*120+'px';field.replaceChildren();const outline=document.createElement('div');outline.className='viewport-outline';outline.style.width=p.viewportCols*120+'px';outline.style.height=p.viewportRows*120+'px';field.append(outline);
for(const w of p.widgets){const tile=document.createElement('div');tile.className='tile'+(w.id===selected?' selected':'');tile.dataset.id=w.id;Object.assign(tile.style,{left:w.col*120+4+'px',top:w.row*120+4+'px',width:w.cols*120-8+'px',height:w.rows*120-8+'px'});const dev=config.devices.find(d=>d.id===w.device),s=state.devices.find(d=>d.id===w.device);for(const [cls,text] of [['name',dev?.label||w.device],['type',w.type],['reading',w.type.startsWith('rotator')?fmt(s?.az)+'°':w.type.startsWith('tuner')?'SWR '+fmt(s?.swr):w.type==='button'?w.parameter:w.parameter||'—'],['foot',`${w.cols}×${w.rows} · ${w.scale}`]]){const e=document.createElement('div');e.className=cls;e.textContent=text;tile.append(e);}const resize=document.createElement('div');resize.className='resize';tile.append(resize);tile.onpointerdown=e=>startDrag(e,w,resize.contains(e.target));field.append(tile);}}
function startDrag(e,w,resize){e.preventDefault();selected=w.id;selection();const start={x:e.clientX,y:e.clientY,col:w.col,row:w.row,cols:w.cols,rows:w.rows};const tile=e.currentTarget;tile.setPointerCapture(e.pointerId);tile.onpointermove=e=>{const dx=Math.round((e.clientX-start.x)/120),dy=Math.round((e.clientY-start.y)/120),next={...w,...(resize?{cols:start.cols+dx,rows:start.rows+dy}:{col:start.col+dx,row:start.row+dy})};if(fits(next)){Object.assign(w,next);changed();Object.assign(tile.style,{left:w.col*120+4+'px',top:w.row*120+4+'px',width:w.cols*120-8+'px',height:w.rows*120-8+'px'});selection();}};tile.onpointerup=()=>draw();tile.onpointercancel=()=>draw();}
for(const k of ['pageName','viewportCols','viewportRows','cols','rows'])$(k).onchange=()=>{const p=page(),key=k==='pageName'?'name':k,old=p[key];p[key]=k==='pageName'?$(k).value:Number($(k).value);if(p.viewportCols<1||p.viewportCols>16||p.viewportRows<1||p.viewportRows>16||p.cols<p.viewportCols||p.rows<p.viewportRows||p.cols>64||p.rows>64||p.widgets.some(w=>!fits(w))){p[key]=old;message('Invalid grid dimensions',true);}else changed();fields();};
for(const [field,key] of Object.entries({col:'col',row:'row',widgetCols:'cols',widgetRows:'rows',scale:'scale',parameter:'parameter',action:'action',widgetIndex:'index'}))$(field).onchange=()=>{const w=widget();if(!w)return;const candidate={...w,[key]:['scale','parameter','action'].includes(key)?$(field).value:Number($(field).value)};if(fits(candidate)){Object.assign(w,candidate);changed();}else message('Widget overlaps or exceeds the grid',true);selection();draw();};
$('page').onchange=()=>{pageIndex=Number($('page').value);selected='';fields();};
$('addPage').onclick=()=>{if(config.layout.pages.length>=16)return;config.layout.pages.push({id:newId(),name:`Page ${config.layout.pages.length+1}`,viewportCols:5,viewportRows:3,cols:5,rows:3,widgets:[]});pageIndex=config.layout.pages.length-1;changed();fields();};
$('deletePage').onclick=()=>{if(config.layout.pages.length<=1)return;config.layout.pages.splice(pageIndex,1);pageIndex=0;changed();fields();};
$('deleteWidget').onclick=()=>{page().widgets=page().widgets.filter(w=>w.id!==selected);selected='';changed();fields();};
// Keep default placement in sync with usc::defaultWidgetPlacement.
// Размещение по умолчанию соответствует usc::defaultWidgetPlacement.
function defaultWidgetPlacement(p,spec){
 const runs=new Uint8Array(p.cols*p.rows).fill(1);
 for(const w of p.widgets)for(let y=w.row;y<Math.min(p.rows,w.row+w.rows);y++)for(let x=w.col;x<Math.min(p.cols,w.col+w.cols);x++)runs[y*p.cols+x]=0;
 for(let y=0;y<p.rows;y++){let run=0;for(let x=p.cols-1;x>=0;x--)runs[y*p.cols+x]=runs[y*p.cols+x]?++run:(run=0);}
 for(let y=0;y+spec.rows<=p.rows;y++)for(let x=0;x+spec.cols<=p.cols;x++){
  let fits=true;
  for(let h=0;h<spec.rows;h++)if(runs[(y+h)*p.cols+x]<spec.cols){fits=false;break;}
  if(fits)return {col:x,row:y,cols:spec.cols,rows:spec.rows};
 }
 return null;
}
$('addWidget').onclick=()=>{
 const spec=catalog.find(c=>c.type===$('widgetType').value);if(!spec)return;
 const placement=defaultWidgetPlacement(page(),spec);
 if(!placement){message(lang==='ru'?'Недостаточно свободного места':'No free space',true);return;}
 const w={id:newId(),type:spec.type,device:$('widgetDevice').value,...placement,scale:'fit',parameter:spec.type==='value'?(config.devices.find(d=>d.id===$('widgetDevice').value)?.kind==='rotator'?'az':'swr'):'',action:'stop',index:0};
 page().widgets.push(w);selected=w.id;changed();fields();
};
async function stage(){const result=await api('config/stage',{expectedRevision:revision,config});revision=result.revision;config.revision=revision;config.layout.revision=revision;dirty=false;appliedConfig=structuredClone(config);message(lang==='ru'?'Пробная конфигурация применена. Подтвердите её в течение 3 минут.':'Trial applied. Confirm within 3 minutes.');}
$('stage').onclick=handle(stage);$('confirm').onclick=handle(async()=>{if(dirty)await stage();const live=await api('state');if(live.revision!==revision){const error=Error('config_conflict');error.status=409;throw error;}if(live.trial)await api('config/confirm',{revision});message(lang==='ru'?'Конфигурация сохранена':'Configuration saved');});$('rollback').onclick=handle(async()=>{await api('config/rollback',{});await load();message(lang==='ru'?'Сохранённая конфигурация восстановлена':'Saved configuration restored');});
function jsonFields(){$('devicesJson').value=JSON.stringify(config.devices,null,2);$('hardwareJson').value=JSON.stringify(config.hardware,null,2);deviceList();hardwareEditor();}
function deviceList(){
 const root=$('configDeviceList');root.replaceChildren();
 if(!config.devices.length){const empty=document.createElement('p');empty.textContent=lang==='ru'?'Нет устройств':'No devices';root.append(empty);}
 for(const device of config.devices){
  const row=document.createElement('div');row.className='device-row';row.dataset.device=device.id;
  const title=document.createElement('span');title.textContent=`${device.label||device.id} [${device.id}]`;
  const remove=document.createElement('button');remove.className='danger';remove.textContent=lang==='ru'?ru.removeDevice:'Remove';
  remove.onclick=handle(async()=>{
   remove.disabled=true;
   try{
    if(!dirty)await load({automatic:true});
    const preview=()=>api('config/preview-remove-device',{expectedRevision:revision,device:device.id,config:{...config,devices:JSON.parse($('devicesJson').value),hardware:JSON.parse($('hardwareJson').value)}});
    if(!dirty&&!config.devices.some(d=>d.id===device.id))return;
    try{config=await preview();}catch(error){if(error.status!==409||dirty)throw error;await load({automatic:true});if(!config.devices.some(d=>d.id===device.id))return;config=await preview();}
    selected='';fields();jsonFields();changed();
    $('networkJson').value=JSON.stringify(Object.fromEntries(Object.entries(config.network).filter(([key])=>!['wifiSsid','wifiPassword','mqttUri','mqttUser','mqttPassword','nodeId'].includes(key))),null,2);
    $('automationJson').value=JSON.stringify(config.automation||[],null,2);
    message(lang==='ru'?'Устройство удалено из проекта. Примените и сохраните изменения.':'Device removed from the draft. Apply and keep your changes.');
   }finally{remove.disabled=false;}
  });
  const edit=document.createElement('button');edit.textContent=lang==='ru'?'Настроить':'Settings';edit.onclick=handle(()=>stationUi.settings(device.id));
  row.append(title,edit,remove);root.append(row);
 }
}
$('confirmDevices').onclick=handle(async(...args)=>{if(dirty){config.devices=JSON.parse($('devicesJson').value);config.hardware=JSON.parse($('hardwareJson').value);}await $('confirm').onclick(...args);});
$('rollbackDevices').onclick=(...args)=>$('rollback').onclick(...args);
$('restartDevices').onclick=(...args)=>$('restart').onclick(...args);
$('reloadDevices').onclick=handle(async()=>{await load();message(lang==='ru'?'Проект обновлён с устройства':'Draft reloaded from the controller');});
for(const section of ['layout','devices','network'])$(section).addEventListener('input',()=>changed());
$('saveDevices').onclick=handle(async()=>{config.devices=JSON.parse($('devicesJson').value);config.hardware=JSON.parse($('hardwareJson').value);jsonFields();await stage();fields();});
for(const [button,kind] of [['addRotor','rotator'],['addTuner','tuner']])$(button).onclick=()=>{config.devices=JSON.parse($('devicesJson').value);config.devices.push({id:kind+'-'+Date.now(),label:kind,kind,driver:'simulation'});jsonFields();changed();};
$('saveNetwork').onclick=handle(async()=>{config.network={...config.network,...JSON.parse($('networkJson').value)};config.automation=JSON.parse($('automationJson').value);for(const i of document.querySelectorAll('[data-network-key]'))config.network[i.dataset.networkKey]=i.type==='checkbox'?i.checked:i.type==='number'?Number(i.value):i.value;for(const k of ['wifiSsid','mqttUri','mqttUser','nodeId'])config.network[k]=$(k).value;for(const k of ['wifiPassword','mqttPassword'])if($(k).value)config.network[k]=$(k).value;token=$('apiToken').value;sessionStorage.setItem('usc-token',token);await stage();});
$('saveBrightness').onclick=handle(async()=>{await api('display-settings',{brightness:Number($('brightness').value),expectedRevision:revision});await load();});
$('restart').onclick=handle(()=>api('restart',{}));
function fmt(n){return typeof n==='number'&&Number.isFinite(n)?n.toFixed(1):'—';}
async function command(id,op,args={}){const fresh=await api('state');const d=fresh.devices.find(d=>d.id===id);if(!d)throw Error('Device missing');const reply=await api('command',{device:id,request:newId(),owner:'web',epoch:d.epoch,expires:(fresh.now+1500)>>>0,op,...args});message(`${id}: ${reply.result}`);}
// Keep controls mounted while telemetry changes, including during a press or edit.
// Обновление телеметрии сохраняет кнопки и введённые пользователем значения.
const stationUi=createStationUi({api,command,getConfig:()=>appliedConfig,getState:()=>state,getStateAge:()=>performance.now()-stateReceivedAt,reload:()=>load({automatic:true}),notice:message,language:()=>lang});
const peripherals=createPeripherals({api,getConfig:()=>appliedConfig,reload:()=>load({automatic:true}),notice:message,language:()=>lang});
$('firmwareUpdates').onclick=handle(peripherals.firmware);$('serialConnections').onclick=handle(peripherals.serial);$('displayOptions').onclick=handle(peripherals.display);$('physicalControls').onclick=handle(peripherals.controls);
function cards(){stationUi.render(state,appliedConfig);}
for(const b of document.querySelectorAll('nav button'))b.onclick=()=>{tab=b.dataset.tab;for(const e of document.querySelectorAll('.tab'))e.hidden=e.id!==tab;document.querySelectorAll('nav button').forEach(e=>e.classList.toggle('active',e===b));if(tab==='devices'&&config&&!dirty)jsonFields();};
$('displayMirror').ontoggle=()=>{if(!$('displayMirror').open)frameAbort?.abort();};
$('screenPage').onchange=handle(()=>api('page',{index:Number($('screenPage').value)}));
const screen=$('screen'),ctx=screen.getContext('2d'),image=ctx.createImageData(800,480);let touching=false,lastPoint={x:0,y:0},touchPending=false;
async function touch(down){if(touchPending)return;touchPending=true;const started=performance.now();try{await api('touch',{...lastPoint,down});uscPerformance.touchRequests++;uscPerformance.lastTouchMs=performance.now()-started;uscPerformance.maxTouchMs=Math.max(uscPerformance.maxTouchMs,uscPerformance.lastTouchMs);}finally{touchPending=false;}}
function point(e){const r=screen.getBoundingClientRect();lastPoint={x:(e.clientX-r.left)*800/r.width,y:(e.clientY-r.top)*480/r.height};}
window.addEventListener('blur',()=>{touching=false;const release=()=>touchPending?setTimeout(release,10):touch(false).catch(()=>{});release();});
screen.onpointerdown=handle(async e=>{point(e);touching=true;screen.setPointerCapture(e.pointerId);await touch(true);});screen.onpointermove=e=>{if(touching)point(e);};screen.onpointerup=screen.onpointercancel=handle(async e=>{point(e);touching=false;while(touchPending)await new Promise(r=>setTimeout(r,10));await touch(false);});
setInterval(()=>{if(touching)touch(true).catch(()=>{touching=false;});},50);
// USF1 RGB565, lossless runs/literals; decode into one reusable canvas buffer.
// USF1 RGB565: серии/литералы без потерь, один повторно используемый буфер canvas.
const rgba=new Uint32Array(image.data.buffer),colors=new Uint32Array(65536),keyPixels=new Uint16Array(800*480);let baseSequence=null;
for(let p=0;p<65536;p++)colors[p]=(255<<24)|(Math.round((p&31)*255/31)<<16)|(Math.round((p>>5&63)*255/63)<<8)|Math.round((p>>11)*255/31);
const uscPerformance=window.uscPerformance={frames:0,uniqueFrames:0,lastSequence:null,lastFrameMs:0,frameBytes:0,totalFrameBytes:0,touchRequests:0,lastTouchMs:0,maxTouchMs:0,frameErrors:0};
function decodeFrame(buffer){
 const v=new DataView(buffer);if(v.byteLength<20||v.getUint32(0,true)!==0x31465355||v.getUint16(4,true)!==800||v.getUint16(6,true)!==480||v.getUint8(16)>2)throw Error('Invalid frame');
 const codec=v.getUint8(16),sequence=v.getUint32(8,true),delta=codec===2;
 if(delta&&(v.byteLength<24||baseSequence===null||v.getUint32(20,true)!==baseSequence))throw Error('Missing keyframe');
 let i=delta?24:20,p=0;
 const pixel=()=>{if(i+2>v.byteLength)throw Error('Truncated frame');const n=v.getUint16(i,true);i+=2;return n;};
 const put=value=>{if(!delta)keyPixels[p]=value;rgba[p]=colors[delta?keyPixels[p]^value:value];p++;};
 if(codec===0){if(v.byteLength!==20+rgba.length*2)throw Error('Invalid raw frame');for(;p<rgba.length;)put(pixel());}
 else while(i<v.byteLength){const tag=pixel(),count=(tag&32767)+1;if(p+count>rgba.length)throw Error('Frame overflow');if(tag&32768){const value=pixel();for(let n=0;n<count;n++)put(value);}else for(let n=0;n<count;n++)put(pixel());}
 if(p!==rgba.length)throw Error('Incomplete frame');if(!delta)baseSequence=sequence;return sequence;
}
let pendingFrame=null,paintPending=false;
function paintFrame(){
 paintPending=false;const f=pendingFrame;if(!f)return;pendingFrame=null;
 ctx.putImageData(image,0,0);uscPerformance.frames++;
 if(f.sequence!==uscPerformance.lastSequence)uscPerformance.uniqueFrames++;
 uscPerformance.lastSequence=f.sequence;uscPerformance.lastFrameMs=performance.now()-f.started;uscPerformance.frameBytes=f.bytes;
}
function receivedFrame(bytes,started){
 const sequence=decodeFrame(bytes);uscPerformance.totalFrameBytes+=bytes.byteLength;
 pendingFrame={sequence,started,bytes:bytes.byteLength};
 if(!paintPending){paintPending=true;requestAnimationFrame(paintFrame);}
}
// Four-byte packet lengths allow arbitrary TCP/chunk boundaries without image queues.
// Длина пакета из четырёх байт позволяет принимать произвольные части TCP без очереди кадров.
async function readFrameStream(reader,receive){
 const header=new Uint8Array(4);let h=0,packet=null,n=0;
 for(;;){const {done,value}=await reader.read();if(done){if(h||packet)throw Error('Truncated stream');return;}
  let at=0;while(at<value.length){
   if(!packet){const count=Math.min(4-h,value.length-at);header.set(value.subarray(at,at+count),h);h+=count;at+=count;
    if(h<4)continue;const size=new DataView(header.buffer).getUint32(0,true);
    if(size<20||size>800*480*2+20)throw Error('Invalid stream packet size');packet=new Uint8Array(size);n=0;h=0;
   }
   const count=Math.min(packet.length-n,value.length-at);packet.set(value.subarray(at,at+count),n);n+=count;at+=count;
   if(n===packet.length){receive(packet.buffer);packet=null;n=0;}
  }
 }
}
let streamAvailable=true,frameAbort=null;
document.addEventListener('visibilitychange',()=>{if(document.hidden)frameAbort?.abort();});
async function frame(){
 const started=performance.now();let retry=0;
 try{if(tab==='operate'&&!document.hidden&&$('displayMirror').open){
  const headers={Authorization:token?'Bearer '+token:''};
  if(streamAvailable){
   frameAbort=new AbortController();baseSequence=null;
   const r=await fetch('/api/v1/frame/stream',{cache:'no-store',headers,signal:frameAbort.signal});
   if(r.status===404||r.status===405){streamAvailable=false;await r.body?.cancel();}
   else{if(!r.ok||!r.body)throw Error('Frame stream unavailable');
    const reader=r.body.getReader();
    try{await readFrameStream(reader,bytes=>{if(tab!=='operate'||document.hidden||!$('displayMirror').open){frameAbort.abort();return;}receivedFrame(bytes,performance.now());});}
    finally{await reader.cancel().catch(()=>{});}
   }
  }else{
   const r=await fetch('/api/v1/frame?base='+(baseSequence??0),{cache:'no-store',headers});if(!r.ok)throw Error('Frame unavailable');
   receivedFrame(await r.arrayBuffer(),started);
  }
 }}catch(e){baseSequence=null;retry=500;if(e.name!=='AbortError')uscPerformance.frameErrors++;}
 finally{frameAbort=null;setTimeout(frame,Math.max(document.hidden?500:0,retry,33-(performance.now()-started)));}
}
async function poll(){if(busy)return;busy=true;const started=performance.now();try{state=await api('state');stateReceivedAt=(started+performance.now())/2;if(appliedConfig&&state.revision!==appliedConfig.revision)await load({automatic:true});$('restartDevices').hidden=!state.restartRequired||state.trial;$('connection').textContent=state.restartRequired?(lang==='ru'?'Нужна перезагрузка':'Restart required'):state.trial?(lang==='ru'?'Пробный режим':'Trial'):(lang==='ru'?'Подключено':'Connected');if(tab==='operate')cards();}catch(e){$('connection').textContent=lang==='ru'?'Нет связи':'Offline';}finally{busy=false;}}
async function pollLoop(){const started=performance.now();await poll();setTimeout(pollLoop,Math.max(0,50-(performance.now()-started)));}
async function load({automatic=false}={}){const [fresh,nextCatalog]=await Promise.all([api('config'),api('catalog')]);appliedConfig=structuredClone(fresh);if(automatic&&dirty)return;config=fresh;$('brightness').value=config.setup?.brightness??100;catalog=nextCatalog;revision=config.revision;dirty=false;pageIndex=Math.min(pageIndex,config.layout.pages.length-1);fields();jsonFields();for(const k of ['wifiSsid','mqttUri','mqttUser','nodeId'])$(k).value=config.network[k]||'';$('apiToken').value=token;const {wifiSsid,wifiPassword,mqttUri,mqttUser,mqttPassword,nodeId,...extra}=config.network;$('networkJson').value=JSON.stringify(extra,null,2);$('automationJson').value=JSON.stringify(config.automation||[],null,2);structuredNetwork();}
fill($('action'),actions.map(a=>[a,a]));handle(async()=>{try{await load();}finally{pollLoop();frame();}})();

export {decodeFrame,readFrameStream};

function structuredNetwork(){
 const root=$('structuredNetwork');root.replaceChildren();
 const fields=[['haDiscovery','Home Assistant discovery','Обнаружение Home Assistant','checkbox'],['reportDevice','Position report device','Поворотка для отчётов положения','select'],['reportHost','N1MM report IP','IP отчётов N1MM','text'],['reportPort','N1MM report port','Порт отчётов N1MM','number'],['reportIntervalMs','Report interval (ms)','Интервал отчётов (мс)','number'],['wifiDhcp','DHCP','DHCP','checkbox'],['wifiIp','IP address','Адрес IP','text'],['wifiNetmask','Netmask','Маска','text'],['wifiGateway','Gateway','Шлюз','text'],['wifiDns','DNS','DNS','text'],['tciUri','TCI WebSocket URI','Адрес TCI','text'],['tciReceiver','TCI receiver','Приёмник TCI','number'],['legacyDevice','Logger target','Поворотка для логгеров','select'],['n1mmPort','N1MM UDP port','Порт N1MM UDP','number'],['pstPort','PstRotator UDP port','Порт PstRotator UDP','number'],['gs232Port','GS-232 TCP port','Порт GS-232 TCP','number'],['rotctldPort','rotctld TCP port','Порт rotctld TCP','number']];
 for(const [key,en,ru,type]of fields){const l=document.createElement('label');l.textContent=lang==='ru'?ru:en;const i=document.createElement(type==='select'?'select':'input');i.dataset.networkKey=key;if(type==='select'){i.append(option('','—'));for(const d of config.devices.filter(d=>d.kind==='rotator'))i.append(option(d.id,d.label));i.value=config.network[key]||'';}else{i.type=type;if(type==='checkbox')i.checked=config.network[key]??true;else i.value=config.network[key]??({n1mmPort:12040,pstPort:1234,gs232Port:4533,rotctldPort:4534,tciReceiver:0,reportPort:12040,reportIntervalMs:1000}[key]??'');}
 l.append(i);root.append(l);i.onchange=()=>{config.network[key]=type==='checkbox'?i.checked:type==='number'?Number(i.value):i.value;changed();};}
 const rules=$('structuredRules');rules.replaceChildren();const title=document.createElement('h2');title.textContent=lang==='ru'?'Правила диапазонов':'Band routing rules';rules.append(title);
 const table=config.automation||[];
 for(const [index,rule]of table.entries()){const row=document.createElement('div');row.className='web-layout-row';for(const key of ['device','input','antenna','fromHz','toHz']){const l=document.createElement('label');l.textContent=key;const i=document.createElement('input');i.type=key==='device'?'text':'number';i.value=rule[key];i.onchange=()=>{rule[key]=key==='device'?i.value:Number(i.value);$('automationJson').value=JSON.stringify(table,null,2);changed();};l.append(i);row.append(l);}const remove=document.createElement('button');remove.textContent='×';remove.onclick=()=>{table.splice(index,1);config.automation=table;$('automationJson').value=JSON.stringify(table,null,2);changed();structuredNetwork();};row.append(remove);rules.append(row);}
 const add=document.createElement('button');add.textContent=lang==='ru'?'Добавить правило':'Add routing rule';add.onclick=()=>{const matrix=config.devices.find(d=>d.kind==='matrix');if(!matrix)return;table.push({device:matrix.id,input:0,antenna:0,fromHz:14000000,toHz:14350000});config.automation=table;$('automationJson').value=JSON.stringify(table,null,2);changed();structuredNetwork();};rules.append(add);
}

function hardwareEditor(){
 const root=$('ioEditor');root.replaceChildren();const words=(en,ru)=>lang==='ru'?ru:en;
 const touch=()=>{$('hardwareJson').value=JSON.stringify(config.hardware,null,2);changed();};
 function field(parent,item,key,en,ru,type='text',options){
  const label=document.createElement('label');label.textContent=words(en,ru);const i=document.createElement(options?'select':'input');
  if(options){for(const optionValue of options)i.append(option(optionValue,optionValue));i.value=item[key]??options[0];}
  else {i.type=type;i.value=Array.isArray(item[key])?item[key].join(', '):item[key]??'';}
  i.setAttribute('aria-label',label.textContent);i.dataset.ioKey=key;
  if(key==='id')i.readOnly=true;
  i.onchange=()=>{try{
   if(['pins','safe','outputs','pullups'].includes(key)){
    const values=i.value.split(',').map(s=>s.trim()).filter(Boolean);
    if(key==='pins'){if(values.some(v=>!/^\d+$/.test(v)))throw Error(words('Use GPIO numbers separated by commas','Введите номера GPIO через запятую'));item[key]=values.map(Number);}
    else if(key==='safe'&&['ledc','pca9685'].includes(item.driver)){if(values.some(v=>!Number.isFinite(Number(v))))throw Error(words('Use numeric levels from 0 to 1','Введите числовые уровни от 0 до 1'));item[key]=values.map(Number);}
    else {if(values.some(v=>!['0','1','true','false'].includes(v)))throw Error(words('Use 0 or 1 separated by commas','Введите 0 или 1 через запятую'));item[key]=values.map(v=>v==='1'||v==='true');}
   }else item[key]=type==='number'?Number(i.value):i.value;
   touch();if(key==='driver')hardwareEditor();
  }catch(e){message(e.message,true);}};
  label.append(i);parent.append(label);
 }
 for(const bus of config.hardware.buses||[]){const box=document.createElement('fieldset');const title=document.createElement('legend');title.textContent='I²C / '+bus.id;box.append(title);box.className='form-grid';
  for(const [key,en,ru]of [['port','Port','Порт'],['sda','SDA GPIO','SDA GPIO'],['scl','SCL GPIO','SCL GPIO']])field(box,bus,key,en,ru,'number');root.append(box);
 }
 for(const io of config.hardware.io||[]){const box=document.createElement('fieldset'),title=document.createElement('legend');title.textContent=io.id;box.append(title);box.className='form-grid';
  field(box,io,'driver','Driver','Драйвер','text',['gpio','adc','ledc','pcf8575','pca9685','74hc595','mt6701','as5600']);
  const driver=io.driver;
  if(['gpio','adc','ledc'].includes(driver))field(box,io,'pins','GPIOs in channel order','GPIO по порядку каналов');
  if(['pcf8575','pca9685','mt6701','as5600'].includes(driver)){field(box,io,'bus','I²C bus','Шина I²C','text',(config.hardware.buses||[]).map(b=>b.id));field(box,io,'address','I²C address (decimal)','Адрес I²C (десятичный)','number');}
  if(driver==='74hc595')for(const [key,en,ru]of [['data','DATA GPIO','DATA GPIO'],['clock','CLOCK GPIO','CLOCK GPIO'],['latch','LATCH GPIO','LATCH GPIO'],['oe','OE GPIO','OE GPIO'],['channels','Channels','Каналы']])field(box,io,key,en,ru,'number');
  if(['ledc','pca9685'].includes(driver))field(box,io,'frequency','PWM frequency (Hz)','Частота PWM (Гц)','number');
  if(['gpio','pcf8575'].includes(driver)){field(box,io,'outputs','Output mask (0/1)','Маска выходов (0/1)');field(box,io,'pullups','Pull-up mask (0/1)','Подтяжка входов (0/1)');}
  if(!['adc','mt6701','as5600'].includes(driver))field(box,io,'safe','Idle levels in channel order','Уровни покоя по порядку каналов');
  if(['pcf8575','pca9685','74hc595'].includes(driver)){
   const selector=document.createElement('select');selector.setAttribute('aria-label',words('Pinout channel','Канал распиновки'));for(let channel=0;channel<(io.channels||16);channel++)selector.append(option(channel,'CH '+channel));
   const diagram=document.createElement('div');diagram.className='pinout-container';box.append(selector,diagram);
   selector.onchange=()=>renderPinout(diagram,driver,Number(selector.value),api,()=>lang,occupiedChannels(config,io.id)).catch(e=>message(e.message,true));selector.onchange();
  }
  root.append(box);
 }
 const addBus=document.createElement('button');addBus.type='button';addBus.textContent=words('Add I²C bus','Добавить шину I²C');addBus.onclick=()=>{const buses=config.hardware.buses??=[];const port=[0,1].find(p=>!buses.some(b=>b.port===p));if(port===undefined){message(words('Both I²C ports are already assigned','Оба порта I²C уже назначены'),true);return;}buses.push({id:'i2c-'+Date.now(),port,sda:port===0?7:32,scl:port===0?8:33});touch();hardwareEditor();};root.append(addBus);
 if(root.children.length===1){const p=document.createElement('p');p.textContent=words('Add a local device to assign its buses and channels.','Добавьте местное устройство, чтобы назначить его шины и каналы.');root.append(p);}
}
