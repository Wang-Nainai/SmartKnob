'use strict';
const modes = [
  ['自由旋转','连续转动，无边界、无档位感。',10],
  ['有边界无制动','平滑旋转，范围 0–10。',10],
  ['多圈无制动','跨两圈调节，范围 0–72。',10],
  ['开关模式','两个位置，适合开关操作。',60],
  ['自动回中','松手后回到中心。',60],
  ['精细无制动','平滑细调，范围 0–255。',1],
  ['精细有制动','细密刻度，范围 0–255。',1],
  ['粗略强制动','明显的档位感，范围 0–31。',255/31],
  ['粗略弱制动','较轻的档位感，范围 0–31。',255/31],
  ['磁性制动','在 2、10、21、22 档有吸附感。',7],
  ['回中带制动','带档位感的回中操作。',60],
  ['无边界棘轮','双向连续转动，适合浏览列表。',255/31],
  ['调节器','一圈约 14 档，适合调节温度。',360/14]
];
const metrics = {
  co2:['二氧化碳','ppm',1,'#0969df'],
  temp:['温度','°C',10,'#b74a12'],
  rh:['相对湿度','%',10,'#00766d']
};
const bytes = s => new TextEncoder().encode(s).length;
function screenName(name,type,index) {
  return Array.from(name).every(c=>/^[ -~]$/.test(c)||'/* panel glyphs */'.includes(c))
    ? name : type+' · '+String(index+1).padStart(2,'0');
}
function deviceLine(name,type) {
  name=name.trim();
  if (!name || /[,，\r\n]/.test(name) || bytes(name)>18)
    throw Error('设备名不能为空、含逗号或超过 18 字节');
  return name+','+type;
}
/* export.js */
function checkFirmware(file,head) {
  if (!/\.bin$/i.test(file.name) || file.size>3*1024*1024 || head.length<112)
    throw Error('请选择不超过 3 MiB 的应用固件 .bin');
  // ESP image header + first segment header + esp_app_desc_t.project_name
  const name=new TextDecoder().decode(head.slice(80,112)).split('\0')[0];
  if (head[0]!==0xe9 || head[12]!==9 || head[13]!==0 || new DataView(head.buffer,head.byteOffset).getUint32(32,true)!==0xabcd5432 || name!=='SmartKnob')
    throw Error('文件头不匹配，请选择 ESP32-S3 的 SmartKnob 应用固件');
}
// Browser bindings
const $=id=>document.getElementById(id);
const all=query=>Array.from(document.querySelectorAll(query));
const text=(id,value)=>{$(id).textContent=value};
const paths={
  house:'M3 11l9-8 9 8v10h-7v-7h-4v7H3z',
  lamp:'M8 17c0-3-3-4-3-8a7 7 0 1 1 14 0c0 4-3 5-3 8H8zm1 3h6m-5 2h4',
  grid:'M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z',
  sliders:'M4 7h4m4 0h8M4 17h9m4 0h3M8 4h4v6H8zM13 14h4v6h-4z',
  wifi:'M2 8q10-9 20 0M5 12q7-6 14 0M8 16q4-3.5 8 0M12 19v.5',
  chip:'M5 5h14v14H5zM9 9h6v6H9zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3M19 9h3m-3 6h3',
  refresh:'M20 10a8 8 0 1 0-1 7M20 4v6h-6',right:'M4 12h16m-6-6 6 6-6 6',
  cloud:'M7 18a5 5 0 0 1-1-10 7 7 0 0 1 13 2 4 4 0 0 1 0 8H7z',
  ble:'M6 6l12 11-6 5V2l6 5L6 18',monitor:'M3 4h18v13H3zM12 17v4m-4 0h8',
  sun:'M16 12a4 4 0 1 1-8 0 4 4 0 0 1 8 0M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1 1m12 12 1 1M5 19l1-1M18 6l1-1',
  moon:'M21 14A9 9 0 0 1 10 3a9 9 0 1 0 11 11z',
  chart:'M3 19V4m0 15h18M6 14l5-6 4 4 6-8',download:'M12 3v12m-5-5 5 5 5-5M4 15v5h16v-5',
  air:'M3 8h9a3 3 0 1 0-3-3M2 12h17a2.5 2.5 0 1 0-2.5-2.5M4 16h9a3 3 0 1 1-3 3',
  temp:'M9 14V5a3 3 0 0 1 6 0v9a5 5 0 1 1-6 0M12 10v8',
  drop:'M12 2q7 8 7 12a7 7 0 1 1-14 0q0-4 7-12z',
  upload:'M12 16V3m-5 5 5-5 5 5M4 15v5h16v-5',
  up:'M12 20V4m-6 6 6-6 6 6',down:'M12 4v16m-6-6 6 6 6-6',
  quieter:'M3 9h4l6-5v16l-6-5H3zM17 12h5',
  louder:'M3 9h4l6-5v16l-6-5H3zM17 12h5M19.5 9.5v5',
  mute:'M3 9h4l6-5v16l-6-5H3zM17 10l4 4m0-4-4 4',
  prev:'M5 5v14M19 5 8 12l11 7z',next:'M19 5v14M5 5l11 7-11 7z',play:'M4 5v14l9-7zM16 5v14M20 5v14'
};
for (const icon of all('i[data-icon]'))
  icon.innerHTML='<svg aria-hidden="true" viewBox="0 0 24 24"><path d="'+paths[icon.dataset.icon]+'"/></svg>';

let view, statusData, online=false, reading=false, busy=false, uploading=false;
let toastTimer, historyData, historyTime=0, historyError=false, metric='co2', hours=24;
const dirty=new Set();
const forms=['wireless','broker','house'];
const sliders=['brightness','timeout'];
function toast(message,error=false) {
  clearTimeout(toastTimer);
  text('toast',message);
  $('toast').classList.toggle('error',error);
  $('toast').hidden=false;
  toastTimer=setTimeout(()=>$('toast').hidden=true,error?7000:3000);
}
function navigate() {
  const active=all('nav a').find(a=>a.hash===location.hash)||document.querySelector('nav a');
  view=active.hash.slice(1);
  active.parentElement.style.setProperty('--index',all('nav a').indexOf(active));
  for (const a of all('nav a')) {
    $('page-'+a.hash.slice(1)).hidden=a!==active;
    if (a===active) a.setAttribute('aria-current','page');
    else a.removeAttribute('aria-current');
  }
  text('title',({home:'设备概览',controls:'设备控制',living:'智能家居',network:'连接与配置',system:'系统维护'})[view]);
  document.title='SmartKnob · '+active.textContent;
  $('quick').hidden=view!=='home';
  window.scrollTo(0,0);
  if(view==='home') draw();
}
function availability() {
  const locked=!online||busy, s=statusData||{};
  for(const id of [...sliders,'apply','shake','stop','paint','off','restart','erase','flash','disconnect'])
    $(id).disabled=locked;
  for(const id of forms) {
    for(const el of $(id).elements) el.disabled=!statusData || busy;
    $(id).querySelector('.primary').disabled=locked;
  }
  $('mqtt_pass').disabled=!statusData||busy||$('clear_mqtt').checked;
  $('add').disabled=!statusData||busy||$('devices').childElementCount>=6;
  $('sync').disabled=reading||busy;
  $('sync').classList.toggle('busy',reading);
  $('file').disabled=busy;
  $('flash').disabled=locked||!$('file').files.length;
  $('mmode').disabled=busy||!statusData;
  $('apply').disabled=locked||!s.motor_ready;
  $('shake').disabled=locked||!s.feedback_enabled;
  $('stop').disabled=locked||!s.motor_ready||!s.feedback_enabled;
  for(const el of all('[data-hid],#disconnect')) el.disabled=locked||!s.ble;
  for(const el of all('#rooms .actions button,#rooms select')) el.disabled=locked||!s.mqtt;
  $('probe').disabled=locked||!s.mqtt;
  $('manage').disabled=!statusData||busy;
  updateRows();
}
function badge(id,label,on) {
  text(id,label);
  $(id).classList.toggle('on',!!on);
}
function showSlider(id) {
  const el=$(id), v=+el.value;
  el.style.setProperty('--fill',100*(v-el.min)/(el.max-el.min)+'%');
  const label=id==='brightness'?v+'%':v?v+' 分钟':'常亮';
  el.setAttribute('aria-valuetext',label);
  text(id==='brightness'?'lightval':'timeval',label);
}
function render(s) {
  statusData=s;
  online=true;
  badge('live','设备在线',true);
  $('notice').hidden=true;
  for(const key of ['wifi','mqtt','ble','computer']) {
    const ok=s[key==='computer'?'ble':key];
    badge(key,ok?'已连接':key==='wifi'&&s.ap?'配网中':'未连接',ok);
  }
  text('pair',s.ble?'遥控指令会发送至已连接的蓝牙主机。':'在电脑蓝牙设置里搜索 SmartKnob 并配对，连接后可遥控。');
  $('hotspot').hidden=!s.ap;
  text('aptext','配网热点 '+s.ap_ssid+' · '+s.ap_ip);
  const ip=s.wifi?s.ip:s.ap?s.ap_ip:'—';
  text('ip',ip);
  text('rssi',s.wifi && s.rssi?s.rssi+' dBm':'—');
  text('heap',(s.heap/1024).toFixed(1)+' KiB');
  text('uptime',s.uptime.replace('d',' 天').replace('h',' 时').replace('m',' 分'));
  text('version',s.version);
  text('summary',[ip,s.version,'已运行 '+$('uptime').textContent].join('　·　'));
  text('updated',new Date().toLocaleTimeString('zh-CN',{hour12:false}));
  const mode=modes[s.motor_mode];
  text('mode',s.motor_ready && mode?mode[0]:'暂无手感');
  text('position',s.motor_ready?s.motor_pos:'—');
  badge('motor',!s.motor_ready?'未就绪':s.feedback_enabled?'已启用':'已暂停',s.feedback_enabled);
  badge('feedback',$('motor').textContent,s.feedback_enabled);
  text('currentMode',s.motor_ready?'当前 · '+$('mode').textContent+'   /   档位 '+s.motor_pos:'电机未就绪，暂时无法切换手感。');
  $('marker').style.transform='rotate('+(s.motor_ready && mode?s.motor_pos*mode[2]:0)+'deg)';
  $('marker').hidden=!s.motor_ready;
  for (const key of Object.keys(metrics)) text(key,s.has_data?s[key].toFixed(key==='co2'?0:1):'—');
  $('sensor').hidden=s.has_data;
  if (!dirty.has('mmode')) {
    $('mmode').value=s.motor_mode;
    describe();
  }
  for(const id of sliders) if(!dirty.has(id)) {$(id).value=s[id]; showSlider(id)}
  if(!dirty.has('wireless') && $('wifi_ssid').value!==s.ssid) $('wifi_ssid').value=s.ssid;
  if(!dirty.has('broker')) {
    $('mqtt_uri').value=s.mqtt_uri;
    $('mqtt_user').value=s.mqtt_user;
  }

  if($('rooms').dataset.raw!==s.hass_devices) buildRooms(s.hass_devices);
  renderRooms(s);
  if(!dirty.has('house') && $('devices').dataset.raw!==s.hass_devices) loadRows(s.hass_devices);
}
async function request(url,body) {
  const controller=new AbortController();
  const timer=setTimeout(()=>controller.abort(),22000);
  try {
    const opts=body===undefined?{cache:'no-store'}:{method:'POST',body};
    if(url==='/api/set' && body.get('action')==='home')opts.headers={'X-SmartKnob':'home'};
    const response=await fetch(url,{...opts,signal:controller.signal});
    if(!response.ok) throw Error(await response.text()||'设备响应异常');
    return body===undefined?await response.json():await response.text();
  } finally {clearTimeout(timer)}
}
let revision=0;
async function refresh(force=false) {
  if(reading||busy||document.hidden)return;
  const token=revision;
  reading=true; availability();
  try {
    const s=await request('/status');
    if(token!==revision)return;
    render(s);
    if(view==='home' && (force||Date.now()-historyTime>=60000)) {
      try {
        const started=Date.now();
        const h=await request('/api/envhist');
        if(token!==revision)return;
        if(!(h.iv_s>0) || !Array.isArray(h.co2) || h.n!==h.co2.length ||
           !Number.isFinite(h.epoch_s) || h.epoch_s<0 || !['age_s',...Object.keys(metrics)].every(k=>Array.isArray(h[k]) && h[k].length===h.co2.length && h[k].every(Number.isFinite)))
          throw Error('历史数据不完整');
        if(!h.age_s.every((v,i)=>v>=0 && (!i||h.age_s[i-1]>v)))throw Error('时间顺序异常');
        h.anchor=h.epoch_s>0?h.epoch_s*1000:Math.floor(started/1000)*1000;
        historyData=h; historyTime=Date.now(); historyError=false;
      } catch {historyError=true}
      draw();
    }
  } catch {
    if(token!==revision)return;
    online=false;
    badge('live','连接中断',false);
    $('notice').hidden=false;
    text('notice','无法连接设备，正在重试。'+(statusData?'下方为 '+$('updated').textContent+' 的快照。':'请检查网络和设备地址。'));
    for(const id of ['wifi','mqtt','ble','computer','motor','feedback']) badge(id,'未知',false);
    for(const key of Object.keys(metrics)) text(key,'—');
    text('pair','等待设备重新连接。');
    text('livingInfo','连接中断，等待设备重新上线。');
    for(const el of all('#rooms .actions button'))el.setAttribute('aria-pressed','false');
    for(const room of rooms) {
      room.pending.clear();
      room.result='';
      const [t,f]=room.card.querySelectorAll('select');
      if(t) {t.options[0].text='设定温度';f.options[0].text='设定风速'}
      room.card.querySelector('small').textContent='等待设备重新连接';
    }
    if(binding)text('probeNote','等待设备重新连接');
    for(const el of all('#rooms .state')){el.classList.remove('on');el.textContent='未知'}
  } finally {
    reading=false; availability();
    if(!busy && (token!==revision || (view==='home' && online && !historyData && !historyError))) refresh();
  }
}
async function send(job,done) {
  if(busy||!online)return;
  busy=true; revision++; availability();
  try {
    await job();
    done();
  } catch(e) {
    toast(e.name==='AbortError'||e instanceof TypeError?'请求中断，结果未知，请核实设备状态。':e.message,true);
  } finally {
    busy=false; availability(); refresh();
  }
}
function api(action,value,msg,done=()=>{}) {
  return send(()=>request('/api/set',new URLSearchParams({action,value})),()=>{done();toast(msg)});
}
for(const id of sliders) {
  const el=$(id);
  el.oninput=()=>{dirty.add(id);showSlider(id)};
  el.onchange=async()=>{
    try {await api(id,el.value,'显示设置已保存')}
    finally {dirty.delete(id)}
  };
}
function describe(){text('desc',modes[$('mmode').value]?.[1]||'')}
modes.forEach(([name],i)=>$('mmode').add(new Option(name,i)));
$('mmode').onchange=()=>{dirty.add('mmode');describe()};
$('apply').onclick=()=>api('motor_mode',$('mmode').value,'已请求应用手感',()=>dirty.delete('mmode'));
$('shake').onclick=()=>api('shake','','已发送振动请求');
$('stop').onclick=()=>api('estop','','已请求暂停力反馈');
$('disconnect').onclick=()=>{if(confirm('断开当前蓝牙主机并重新广播？')) api('ble_disc','','已请求断开蓝牙')};
for(const el of all('[data-hid]')) el.onclick=()=>api('hid',el.dataset.hid,'已发送 · '+el.textContent);
$('color').oninput=()=>{$('hex').value=$('color').value.slice(1).toUpperCase()};
$('hex').oninput=()=>{if(/^[0-9a-f]{6}$/i.test($('hex').value)) $('color').value='#'+$('hex').value};
$('paint').onclick=()=>/^[0-9a-f]{6}$/i.test($('hex').value)?api('led',$('hex').value,'已应用颜色'):toast('请输入六位十六进制色值',true);
$('off').onclick=()=>api('led','000000','已发送关灯指令');

function showScreenNames() {
  const aliases=[];
  all('.device').forEach((row,i)=>{
    const name=row.children[1].value.trim();
    const alias=screenName(name,row.children[2].value,i);
    if(alias!==name)aliases.push(name+' → '+alias);
  });
  $('screenNames').hidden=!aliases.length;
  text('screenNames',aliases.length?'旋钮字库有限，屏幕上将显示为 '+aliases.join('，'):'');
}
function updateRows() {
  showScreenNames();
  const rows=all('.device');
  rows.forEach((el,i)=>{
    const [slot,name,type,up,down,remove]=el.children;
    slot.textContent=String(i+1).padStart(2,'0');
    for(const [field,label] of [[name,'名称'],[type,'类型'],[up,'上移'],[down,'下移'],[remove,'删除']])
      field.setAttribute('aria-label',slot.textContent+' '+label);
    up.disabled=busy||!i;
    down.disabled=busy||i===rows.length-1;
    remove.disabled=busy||rows.length===1;
  });
}
function addRow(name='',type='灯',id='0') {
  const el=document.createElement('div');
  el.className='device';
  el.innerHTML='<span></span><input maxlength="18" placeholder="设备名称" required><select><option>灯</option><option>空调</option></select>'+
    '<button type="button">↑</button><button type="button">↓</button><button type="button">删除</button>';
  const [,field,kind,up,down,remove]=el.children;
  field.value=name; kind.value=type;
  el.dataset.id=id; el.dataset.type=type;
  function change(fn){fn(); dirty.add('house');availability()}
  up.onclick=()=>change(()=>el.previousElementSibling.before(el));
  down.onclick=()=>change(()=>el.nextElementSibling.after(el));
  remove.onclick=()=>change(()=>el.remove());
  $('devices').append(el);
  return field;
}
function loadRows(raw) {
  $('devices').replaceChildren();
  $('devices').dataset.raw=raw;
  for(const line of raw.split(/\r?\n/)) {
    const [name,type,id]=line.split(/[,，]/);
    if(name && type) addRow(name,['空调','ac'].includes(type.trim())?'空调':'灯',id);
  }
  if(!$('devices').childElementCount) addRow();
}
$('add').onclick=()=>{dirty.add('house');addRow().focus();availability()};
$('clear_mqtt').onchange=()=>{if($('clear_mqtt').checked)$('mqtt_pass').value='';availability()};
function payload(id) {
  if(id==='house') {
    if ($('devices').dataset.raw!==statusData.hass_devices) throw Error('其他页面已更新设备，请取消编辑后重试');
    const names=new Set();
    const lines=all('.device').map(el=>{
      const type=el.children[2].value,name=el.children[1].value.trim();
      if(names.has(name))throw Error('设备名称重复，请按房间区分');
      names.add(name);
      return deviceLine(name,type)+','+(type===el.dataset.type?el.dataset.id:'0');
    });
    return new URLSearchParams({hass_devices:lines.join('\n')});
  }
  const body=new URLSearchParams(new FormData($(id)));
  for(const [k,v] of body) {
    if(bytes(v)>$(k).maxLength && k!=='clear_mqtt')
      throw Error($(k).labels[0].textContent+'超出 '+$(k).maxLength+' 字节');
  }
  if(id==='broker') {
    const uri=body.get('mqtt_uri');
    if(!/^mqtts?:\/\/[^\s@/?#]+$/i.test(uri)) throw Error('请单独填写主机和端口，例如 mqtt://192.168.1.10:1883');
    try {if(!new URL(uri).hostname)throw Error()} catch {throw Error('请检查 MQTT 地址和端口')}
    if(uri!==statusData.mqtt_uri && !body.get('mqtt_pass')&&!body.has('clear_mqtt'))
      throw Error('更换服务器时，请重新输入密码或明确勾选清除密码');
  }
  return body;
}
for(const id of forms) {
  $(id).oninput=()=>{dirty.add(id);if(id==='house')showScreenNames()};
  $(id).onsubmit=event=>{
    event.preventDefault();
    let body;
    try {body=payload(id)} catch(e) {toast(e.message,true);return}
    if(id!=='house' && !confirm('保存'+({wireless:' Wi-Fi',broker:' MQTT',house:'设备列表'})[id]+' 并重新连接网络？'+
       (body.has('clear_mqtt')?' 将清除 MQTT 密码。':'')))return;
    send(()=>request('/save',body),()=>{
      dirty.delete(id);
      if(id==='wireless') $('wifi_pass').value='';
      if(id==='broker') {$('mqtt_pass').value='';$('clear_mqtt').checked=false}
      if(id==='house') {
        delete $('devices').dataset.raw;
        $('editor').hidden=true;
        toast('已保存。点“绑定与测试”即可接入 Home Assistant。');
        return;
      }
      toast('已保存，正在重连。地址变化后请查看旋钮的系统信息。');
    });
  };
}

let graphSample=-1;
function draw(cursor,step) {
  if(view!=='home')return;
  const cv=$('graph'),ctx=cv.getContext('2d'),w=cv.clientWidth,h=cv.clientHeight;
  if(!w||!h)return;
  const scale=Math.min(3,window.devicePixelRatio||1);
  cv.width=w*scale;cv.height=h*scale;ctx.scale(scale,scale);
  const [name,unit,div,color]=metrics[metric];
  const values=historyData?windowData(historyData,metric,hours):[];
  const n=values.length;
  document.querySelector('.env').style.setProperty('--tone',color);
  $('tip').hidden=true;
  $('export').disabled=!n;
  $('empty').hidden=!!n;
  if(!n) {
    text('stats','');text('caption','');
    graphSample=-1;
    cv.removeAttribute('tabindex');
    cv.setAttribute('aria-label',name+'暂无历史数据');
    const blank=historyData?.age_s.length?'最近 '+hours+' 小时暂无记录':historyData?'等待首条采样记录':'正在读取历史…';
    text('empty',historyError?'历史读取失败，请刷新':blank);
    return;
  }
  const low=Math.min(...values),high=Math.max(...values),avg=values.reduce((a,b)=>a+b,0)/n;
  const fmt=v=>v.toFixed(div===1?0:1);
  if(cursor==null && !step) {
    cv.tabIndex=0;
    const stats=$('stats');
    stats.replaceChildren();
    for(const [label,v] of [['最低',low],['平均',avg],['最高',high]]) {
      const group=document.createElement('span'), value=document.createElement('b');
      value.textContent=fmt(v);
      group.append(label+' ',value);
      stats.append(group);
    }
    stats.append(unit);
    text('caption',(historyError?'更新失败，显示上次记录 · ':'')+n+' 个采样点 · '+(historyData.epoch_s?'设备校时':'浏览器估时')+' · 重启后清空');
    cv.setAttribute('aria-label',name+'趋势，最低 '+fmt(low)+'，平均 '+fmt(avg)+'，最高 '+fmt(high)+' '+unit+'。用左右方向键查看采样时间和数值。');
  }
  const left=44,right=w-10,base=h-26,top=12;
  const pad=Math.max((high-low)*.12,1/div),lo=low-pad,hi=high+pad;
  const times=historyData.age_s.slice(-n).map(v=>historyData.anchor-v*1000);
  const x=i=>n===1?right:left+(times[i]-times[0])*(right-left)/(times[n-1]-times[0]);
  const y=v=>base-(v-lo)*(base-top)/(hi-lo);

  function line(x1,y1,x2,y2) {
    ctx.beginPath();ctx.moveTo(x1,y1);ctx.lineTo(x2,y2);ctx.stroke();
  }
  ctx.fillStyle='#686d76';ctx.strokeStyle='#dfe3ea';ctx.font='12px system-ui';
  ctx.setLineDash([3,4]);
  const steps=Math.min(4,Math.round((hi-lo)*div));
  for(let i=0;i<=steps;i++) {
    const v=lo+i*(hi-lo)/steps;
    ctx.fillText(fmt(v),0,y(v)+4);
    line(left,y(v),right,y(v));
  }
  const ticks=Math.min(n-1,Math.max(1,Math.floor((right-left)/89)));
  for(let i=0;i<=ticks;i++) {
    ctx.textAlign=i===ticks?'right':i?'center':'left';
    const frac=ticks?i/ticks:1;
    const tick=times[0]+(times[n-1]-times[0])*frac;
    ctx.fillText(localTime(tick).slice(11,16),left+frac*(right-left),h-3);
  }
  ctx.setLineDash([]);
  const fill=ctx.createLinearGradient(0,top,0,base);
  fill.addColorStop(0,color+'30');fill.addColorStop(1,color+'00');
  ctx.strokeStyle=color;ctx.lineWidth=2;ctx.lineJoin='round';
  let i=n-1, start=0;
  if(step) {
    const last=graphSample<0?n-1:graphSample;
    i=step==='Home'?0:step==='End'?n-1:Math.max(0,Math.min(n-1,last+(step==='ArrowRight'?1:-1)));
  }
  for(let j=0;j<n;j++) {
    if(cursor!=null && Math.abs(x(j)-cursor)<Math.abs(x(i)-cursor)) i=j;
    if(j===start){ctx.beginPath();ctx.moveTo(x(j),y(values[j]))}
    else ctx.lineTo(x(j),y(values[j]));
    if(j===n-1 || times[j+1]-times[j]>historyData.iv_s*1500) {
      if(j===start){ctx.fillStyle=color;ctx.arc(x(j),y(values[j]),2,0,2*Math.PI);ctx.fill()}
      else {
        ctx.stroke();ctx.lineTo(x(j),base);ctx.lineTo(x(start),base);ctx.closePath();
        ctx.fillStyle=fill;ctx.fill();
      }
      start=j+1;
    }
  }
  graphSample=i;
  if(cursor!=null || step) {
    ctx.lineWidth=1;line(x(i),top,x(i),base);
    text('tip',localTime(times[i])+' · '+fmt(values[i])+' '+unit);
    $('tip').hidden=false;
    $('tip').style.left=Math.max(0,Math.min(w-$('tip').offsetWidth,x(i)-60))+'px';
  }
  ctx.fillStyle=color;ctx.beginPath();ctx.arc(x(i),y(values[i]),4,0,2*Math.PI);ctx.fill();
}
for(const el of all('[data-metric],[data-hours]')) el.onclick=()=>{
  if(el.dataset.metric)metric=el.dataset.metric;else hours=+el.dataset.hours;
  for(const other of el.parentElement.children) other.setAttribute('aria-pressed',String(other===el));
  draw();
};
$('graph').onkeydown=e=>{
  if(!['ArrowLeft','ArrowRight','Home','End','Escape'].includes(e.key))return;
  e.preventDefault();
  draw(null,e.key==='Escape'?null:e.key);
};
$('graph').onblur=()=>draw();
$('graph').onpointerdown=$('graph').onpointermove=e=>draw(e.clientX-$('graph').getBoundingClientRect().left);
$('graph').onpointerleave=e=>{if(e.pointerType!=='touch')draw()};
let exporting;
$('export').onclick=()=>{
  exporting={data:historyData,hours};
  const rows=sampleRows(historyData,hours);
  text('exportInfo',localTime(rows[0][0])+' 至 '+localTime(rows.at(-1)[0])+' · '+rows.length+' 条'+
    (historyData.epoch_s?'':' · 按浏览器时间估算'));
  $('exportDialog').showModal();
};
$('closeExport').onclick=()=>$('exportDialog').close();
for(const type of ['xlsx','csv']) $(type).onclick=()=>{
  const {data,hours}=exporting;
  const link=document.createElement('a');
  link.download='SmartKnob-'+localTime(data.anchor).replaceAll(':','-').replace(' ','_')+'-'+hours+'h.'+type;
  link.href=URL.createObjectURL(type==='xlsx'?workbook(data,hours):new Blob([csvText(data,hours)],{type:'text/csv;charset=utf-8'}));
  link.click();setTimeout(()=>URL.revokeObjectURL(link.href),1000);
  $('exportDialog').close();
};
function rebooting(msg) {
  online=false; historyData=null;historyTime=0;historyError=false;
  draw();
  badge('live','等待重启',false);
  $('notice').hidden=false;text('notice',msg+'，正在等待设备重新上线。');
  toast(msg);
}
$('restart').onclick=()=>{
  if(confirm('现在重启设备？内存中的环境历史将清空。'))
    send(()=>request('/restart',''),()=>rebooting('已请求重启'));
};
$('erase').onclick=()=>{
  if(prompt('将清除网页配置并重启，可能需要重新配网。请输入 SmartKnob 确认。')==='SmartKnob')
    send(()=>request('/factory_reset',''),()=>{
      forms.forEach(id=>$(id).reset());dirty.clear();delete $('devices').dataset.raw;
      rebooting('已清除网页配置');
    });
};
function upload(file) {
  return new Promise((resolve,reject)=>{
    const xhr=new XMLHttpRequest();
    xhr.open('POST','/ota');
    xhr.timeout=300000;
    xhr.upload.onprogress=e=>{
      if(!e.lengthComputable)return;
      const pct=Math.floor(e.loaded/e.total*100);
      $('progress').value=pct;
      text('uploadmsg',pct===100?'上传完成，等待设备校验…':'正在上传 '+pct+'%');
    };
    xhr.onload=()=>xhr.status===200?resolve():reject(Error('升级失败 · '+xhr.responseText));
    xhr.onerror=xhr.ontimeout=xhr.onabort=()=>reject(Error('连接中断，请核对设备版本后再决定是否重试'));
    xhr.send(file);
  });
}
$('file').onchange=()=>{
  availability();
  $('progress').hidden=true;
  text('fileLabel',$('file').files[0]?.name||'选择 .bin 固件');
  text('uploadmsg',$('file').files.length?'升级成功后设备会自动重启。':'请选择应用固件');
};
$('flash').onclick=async()=>{
  const file=$('file').files[0];
  try {
    checkFirmware(file,new Uint8Array(await file.slice(0,112).arrayBuffer()));
  } catch(e) {text('uploadmsg',e.message);return}
  if(!confirm('确认安装 '+file.name+' 并重启？请核对固件来源和板型，期间请勿断电。'))return;
  send(async()=>{
    uploading=true;
    $('progress').hidden=false;$('progress').value=0;
    try {await upload(file)}
    catch(e) {text('uploadmsg',e.message);throw e}
    finally {uploading=false}
  },()=>{
    $('file').value='';text('fileLabel','选择 .bin 固件');text('uploadmsg','固件已写入，重启后请核对版本。');rebooting('升级成功');
  });
};
window.addEventListener('beforeunload',e=>{
  if(uploading||forms.some(id=>dirty.has(id))) {e.preventDefault();e.returnValue=''}
});
window.addEventListener('resize',()=>draw());
for(const anchor of all('a[href^="#"]')) anchor.addEventListener('click',()=>{
  if(anchor.hash===location.hash)window.scrollTo(0,0);
});
window.addEventListener('hashchange',()=>{navigate();refresh()});
document.addEventListener('visibilitychange',()=>refresh());
$('sync').onclick=()=>refresh(true);


const speeds=['自动','低速','中速','高速'];
let rooms=[],binding=null;
$('manage').onclick=()=>{
  $('editor').hidden=false;
  $('editor').scrollIntoView({block:'nearest'});
};
$('discard').onclick=()=>{
  dirty.delete('house');
  loadRows(statusData.hass_devices);
  $('editor').hidden=true;
  availability();
};
function sendHome(room,cmd) {
  const value=[room.id,room.ac?'A':'L',cmd,room.name].join(':');
  const seq=room.seq;
  send(()=>request('/api/set',new URLSearchParams({action:'home',value})),()=>{
    // Only supersede a previous command for the same property.
    const key=cmd.startsWith('sync')?'probe':cmd[0];
    room.pending.set(key,{cmd,seq,until:Date.now()+9000});
    room.result='';
    renderRooms(statusData);
  });
}
function buildRooms(raw) {
  if($('binding').open)$('binding').close();
  binding=null;
  rooms=[];
  $('rooms').replaceChildren();
  $('rooms').dataset.raw=raw;
  for(const line of raw.split(/\r?\n/)) {
    const [name,type,id]=line.split(/[,，]/);
    if(!name||!type||!/^[1-9]\d{0,8}$/.test(id))continue;
    const ac=type==='空调'||type==='ac';
    const card=document.createElement('section');
    const room={name,ac,id,card,result:'',seq:0,pending:new Map()};
    card.innerHTML='<div class="bar"><h2><i><svg aria-hidden="true" viewBox="0 0 24 24"><path d="'+paths[ac?'air':'lamp']+'"/></svg></i><span></span></h2><span class="state"></span></div>'+
      '<div class="actions"><button>开启</button><button>关闭</button></div>'+
      '<div class="bar tools"><small></small><button class="bind">绑定与测试</button></div>';
    card.querySelector('h2 span').textContent=name;
    const alias=screenName(name,ac?'空调':'灯',rooms.length);
    if(alias!==name) {
      const label=document.createElement('div');
      label.className='hint';
      label.textContent='旋钮显示 '+alias;
      card.firstElementChild.append(label);
    }
    const [on,off,bind]=card.querySelectorAll('button');
    for (const control of [on,off,bind]) control.setAttribute('aria-label',name+' '+control.textContent);
    on.onclick=()=>sendHome(room,'on');
    off.onclick=()=>sendHome(room,'off');
    bind.onclick=()=>openBinding(room);
    if(ac) {
      for(const [key,label,choices] of [
        ['t','设定温度',Array.from({length:15},(_,j)=>(j+16)+' °C')],
        ['f','设定风速',speeds]
      ]) {
        const sel=document.createElement('select');
        sel.setAttribute('aria-label',name+' '+label);
        sel.add(new Option(label,''));
        choices.forEach((v,j)=>sel.add(new Option(v,key+(j+(key==='t'?16:0)))));
        sel.onchange=()=>{
          if(sel.value)sendHome(room,sel.value);
          sel.value='';
        };
        card.querySelector('.tools').before(sel);
      }
    }
    rooms.push(room);
    $('rooms').append(card);
  }
}
function renderRooms(s) {
  let linked=0;
  rooms.forEach((room,i)=>{
    const {card,ac,pending}=room;
    const [power,temp,fan,seq,probe]=s.mqtt && s.states?.[i] || [-2,-1,-1,0];
    room.seq=seq;
    if(seq)linked++;
    let expired=false, confirmed=false, tested=false;
    for(const [key,request] of pending) {
      const {cmd}=request;
      const matches=(key==='probe' && probe===Number(cmd.slice(4)))||(cmd==='on' && power===1)||(cmd==='off'&&power===0)||
        (temp>=0&&cmd==='t'+temp)||(fan>=0&&cmd==='f'+fan);
      if(seq && seq!==request.seq && matches) {
        confirmed=true;
        tested ||= key==='probe';
        pending.delete(key);
      } else if(!s.mqtt || Date.now()>=request.until) {
        expired=true;
        pending.delete(key);
      }
    }
    if(expired)room.result='未收到确认，请检查绑定';
    else if(confirmed && !room.result.startsWith('未收到'))
      room.result=power<0?'已连接，实体不可用':tested?'读取成功':'状态已更新';
    if(!s.mqtt || (!seq && !room.result.startsWith('未收到')))room.result='';
    if(!pending.size && !confirmed && power<0 && !room.result.startsWith('未收到'))room.result='';
    if(power>=0 && room.result.includes('不可用'))room.result='';
    const status=card.querySelector('.state');
    status.textContent=!s.mqtt?'未连接':power===-2?'待同步':power<0?'不可用':power?'已开启':'已关闭';
    status.classList.toggle('on',power===1);
    const [on,off]=card.querySelectorAll('.actions button');
    on.setAttribute('aria-pressed',String(power===1));
    off.setAttribute('aria-pressed',String(power===0));
    if(ac) {
      const [t,f]=card.querySelectorAll('select');
      t.options[0].text=temp>=16?'目标 '+temp+' °C':'设定温度';
      f.options[0].text=fan>=0?'风速 · '+speeds[fan]:'设定风速';
    }
    const hint=!s.mqtt?'请先连接 MQTT':room.pending.size?'等待 HA 确认…':(seq||room.result.startsWith('未收到')?room.result:'')||
      (power===-2?'等待 Home Assistant':power<0?'检查 HA 实体':'已同步');
    card.querySelector('small').textContent=hint;
    if(binding===room)text('probeNote',hint+(power===-2?' · 请确认自动化已启用，且 MQTT 服务一致。':''));
  });
  text('livingInfo',s.mqtt?linked+' / '+rooms.length+' 台已回传状态':'MQTT 未连接，请前往“连接”页配置');
}
function openBinding(room) {
  binding=room;
  text('copyRule','复制自动化');
  text('bindTitle','绑定 · '+room.name);
  $('entity').value='';
  $('entity').placeholder=room.ac?'climate.bedroom':'light.bedroom';
  $('rule').hidden=true;
  $('rule').value='';
  $('acHelp').hidden=!room.ac;
  $('binding').querySelector('details').open=false;
  if(online)renderRooms(statusData);
  else text('probeNote','等待设备重新连接');
  $('binding').showModal();
}
function buildRule(room,entity='') {
  const source=$('blueprintData').textContent;
  const title=JSON.stringify('SmartKnob · '+room.name);
  const domain=room.ac?'climate':'light';
  const key='dev'+room.id;
  const body=source.slice(source.indexOf('mode: queued')).replaceAll('!input slot',key);
  if(entity) {
    if(!new RegExp('^'+domain+'\\.[a-z0-9_]+$').test(entity))
      throw Error('请填写 '+domain+'. 开头的实体 ID');
    return 'alias: '+title+'\n'+body.replaceAll('!input appliance',entity);
  }
  return 'blueprint:\n  name: '+title+'\n  domain: automation\n  input:\n    appliance:\n      name: 选择实体\n      selector:\n        entity:\n          filter:\n            - domain: '+domain+'\n'+body;
}
$('closeBind').onclick=()=>$('binding').close();
$('binding').onclose=()=>{binding=null};
$('entity').oninput=()=>{$('rule').hidden=true;$('rule').value=''};
$('probe').onclick=()=>sendHome(binding,'sync'+Math.floor(100000+Math.random()*900000));
$('copyRule').onclick=async()=>{
  const field=$('entity'),rule=$('rule');
  try {
    if(!field.value.trim())throw Error('请先填写实体 ID，或使用下方蓝图');
    rule.value=buildRule(binding,field.value.trim());
  } catch(e) {
    field.setCustomValidity(e.message);field.reportValidity();field.setCustomValidity('');return;
  }
  let copied=false;
  try {
    if(navigator.clipboard) {await navigator.clipboard.writeText(rule.value);copied=true}
    else {rule.hidden=false;rule.focus();rule.select();copied=document.execCommand('copy')}
  } catch {}
  rule.hidden=copied;
  if(!copied){rule.focus();rule.select()}
  text('copyRule',copied?'已复制 · 请在 HA 中保存':'已选中配置，请手动复制');
  setTimeout(()=>text('copyRule','复制自动化'),3200);
};
$('blueprint').onclick=()=>{
  const a=document.createElement('a');
  a.href=URL.createObjectURL(new Blob([buildRule(binding)],{type:'text/yaml;charset=utf-8'}));
  a.download='SmartKnob-'+binding.name.replace(/[\\/:*?"<>|]/g,'_')+'.yaml';
  a.click();setTimeout(()=>URL.revokeObjectURL(a.href),1000);
};
navigate();refresh();
setInterval(()=>refresh(),5000);
setInterval(()=>{if(view==='living' && rooms.some(r=>r.pending.size))refresh()},1200);

/* glass.js */
