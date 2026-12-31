"""Offline Edge regression. Mock all network access. No requests reach a device."""
import json
import math
import random
import sys
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "components/webcfg"))
from pack import bundle

OUT = ROOT / "build/audit/web"
OUT.mkdir(parents=True, exist_ok=True)
status = dict(ip="192.168.1.26", ssid="Studio", mqtt_uri="mqtt://192.168.1.8:1883",
              mqtt_user="knob", hass_devices="卧室灯,灯,1\n客厅灯,灯,2\n过道灯,灯,3\n卧室空调,空调,4\n",
              states=[[0,-1,-1,1],[1,-1,-1,2],[-2,-1,-1,0],[1,26,0,3]],
              wifi=True, mqtt=True, ap=False, ap_ip="", ap_ssid="", ble=True, motor_ready=True,
              feedback_enabled=True, has_data=True, motor_mode=11, motor_pos=5, brightness=72,
              timeout=5, heap=4560000, rssi=-58, version="v1.1.0", uptime="1d 08h 26m")
random.seed(4)
hist = dict(iv_s=60,epoch_s=0,age_s=list(range(1439*60,-1,-60)), n=1440, co2=[], temp=[], rh=[])
for i in range(hist["n"]):
    peak = sum(h*math.exp(-((i-t)/w)**2) for h,t,w in
               [(290,180,110),(180,340,40),(360,885,120),(250,1050,50),(190,1350,150)])
    hist["co2"].append(round(475+peak+12*math.cos(i/9)+22*math.sin(i/36)+random.uniform(-6,6)))
    hist["temp"].append(round(230+19*math.sin(i/183)))
    hist["rh"].append(round(500+42*math.cos(i/113)))
status.update(co2=hist['co2'][-1], temp=hist['temp'][-1]/10, rh=hist['rh'][-1]/10)
html = bundle().decode()
demo = """<script>
const sample=STATE, records=HIST;
// Show the design in the standalone demo even on hosts with transparency off.
document.getElementById('material').value='glass';
window.fetch=async (url,options)=>{
  if(url==='/status'||url==='/api/envhist')return new Response(JSON.stringify(url==='/status'?sample:records));
  if(url==='/save' && options.body.has('hass_devices')){
    const old=sample.hass_devices.trim().split('\\n'), vals=sample.states;
    const rows=options.body.get('hass_devices').split('\\n').map((row,i)=>row.endsWith(',0')?row.slice(0,-1)+String(200000000+Date.now()%100000000+i):row);
    sample.hass_devices=rows.join('\\n')+'\\n';
    sample.states=rows.map(row=>vals[old.findIndex(r=>r.split(',')[2]===row.split(',')[2])]||[-2,-1,-1,0]);
    return new Response('OK');
  }
  if(url==='/api/set'){
    const {action,value}=Object.fromEntries(options.body);
    if(['motor_mode','timeout','brightness'].includes(action))sample[action]=Number(value);
    if(action==='motor_mode')sample.feedback_enabled=true;
    if(action==='estop')sample.feedback_enabled=false;
    if(action==='ble_disc')sample.ble=false;
    if(action==='home'){
      const [id,type,cmd]=value.split(':');
      const idx=sample.hass_devices.split('\\n').findIndex(r=>r.split(',')[2]===id);
      const v=sample.states[idx];
      if(v[0]===-2)v[0]=0;
      if(cmd==='on'||cmd==='off')v[0]=Number(cmd==='on');
      if(cmd[0]==='t')v[1]=Number(cmd.slice(1));
      if(cmd[0]==='f')v[2]=Number(cmd.slice(1));
      if(cmd.startsWith('sync'))v[4]=Number(cmd.slice(4));
      v[3]++;
    }
    return new Response('OK');
  }
  return new Response('演示模式不保存配置或重启',{status:400});
};
window.XMLHttpRequest=class {constructor(){this.upload={}} open(){} send(){this.status=400;this.responseText='演示模式禁止升级';this.onload()}};
</script>""".replace("STATE",json.dumps(status)).replace("HIST",json.dumps(hist))
(OUT/"preview.html").write_text(html.replace("<script>",demo+"<script>").replace(
    "<main class=\"wrap\">",'<main class="wrap"><p>离线演示 · 模拟数据，所有操作仅限本页</p>'),encoding="utf8")
calls, errors = [], []
offline = False
def route_config(route):
    req=route.request
    url=urlsplit(req.url)
    assert url.hostname=="smartknob.test"
    if url.path=="/":
        return route.fulfill(content_type="text/html; charset=utf-8",body=html)
    if offline:
        return route.abort()
    if url.path=="/status":
        return route.fulfill(json=status)
    if url.path=="/api/envhist":
        return route.fulfill(json=hist)
    assert req.method=="POST"
    v=parse_qs(req.post_data,keep_blank_values=True) if url.path!="/ota" else {}
    calls.append((url.path,v))
    if url.path=="/api/set":
        a=v['action'][0]
        if a=='home':assert req.headers.get('x-smartknob')=='home'
        if a in ("brightness","timeout","motor_mode"):
            status[a]=int(v['value'][0])
        if a=='estop':
            status['feedback_enabled']=False
    route.fulfill(body='OK')

with sync_playwright() as p:
    b=p.chromium.launch(channel="msedge",headless=True)
    page=b.new_page(viewport={"width":1360,"height":900})
    page.set_default_timeout(4500)
    page.on("pageerror",lambda e:errors.append(str(e)))
    page.route("**/*",route_config)
    page.goto('http://smartknob.test/')
    def settle():
        page.wait_for_function('!reading && !busy && !document.hidden')
        assert not errors,errors
    def tab(name):
        page.locator(f'nav [href="#{name}"]').click()
        page.wait_for_function(f'view==="{name}"')
        settle()
    settle()
    # Check both material modes regardless of the Windows desktop preference.
    def material(tab, value):
        session=tab.context.new_cdp_session(tab)
        session.send("Emulation.setEmulatedMedia",{"features":[
            {"name":"prefers-reduced-transparency","value":value}]})
        return session
    session=material(page,"reduce")
    page.wait_for_function("document.documentElement.classList.contains('solid')")
    page.screenshot(path=OUT/'reduced.png',animations='disabled')
    assert page.evaluate("getComputedStyle(document.querySelector('nav')).backdropFilter==='none'")
    tab('system')
    page.select_option('#material','glass')
    page.wait_for_function("getComputedStyle(document.querySelector('nav')).backdropFilter.includes('#edge-')")
    page.reload()
    settle()
    assert page.input_value('#material')=='glass'
    page.select_option('#material','solid')
    assert page.evaluate("getComputedStyle(document.querySelector('nav')).backdropFilter==='none'")
    page.select_option('#material','auto')
    tab('home')
    session.detach()
    glass=material(page,"no-preference")
    page.wait_for_function("getComputedStyle(document.querySelector('.motor')).backdropFilter.includes('#edge-')")
    page.mouse.move(350,180)
    assert page.evaluate("document.querySelector('.motor').style.getPropertyValue('--px').endsWith('px')")
    page.mouse.move(0,0)
    assert not calls
    for w in (1360,390,320,375,414,600,601,760,761,768,821,980,981,1024):
        page.set_viewport_size(dict(width=w,height=900))
        widths=[]
        for name in ('home','controls','living','network','system'):
            tab(name)
            if w in (1360,390,320):
                page.mouse.move(0,0)
                page.wait_for_function('''[...document.querySelectorAll("nav,header .line,main section:not(#rooms section),.panel")]
                  .filter(el=>el.offsetWidth).every(el=>el.style.getPropertyValue('--lens'))''')
                page.screenshot(path=OUT/f'{name}-{w}.png',animations='disabled')
            assert page.evaluate('document.body.scrollWidth<=innerWidth'),(w,name)
            assert page.evaluate('''() => {
                const box=sel=>document.querySelector(sel).getBoundingClientRect();
                const nav=box('nav'), main=box('main');
                if (innerWidth<=980 && (nav.left<0 || nav.right>document.documentElement.clientWidth+1))return false;
                if (innerWidth>980 && (nav.bottom>main.top || nav.left<box('.brand').right ||
                    nav.right>box('header .line').left))return false;
                return innerWidth>600 || box('.brand svg').right+102<box('#live').left;
            }'''),(w,name)
            widths.append(page.evaluate('''Array.from(document.querySelectorAll("main,header .wrap,.title")).map(el=>[el.getBoundingClientRect().x,el.getBoundingClientRect().width])'''))
        assert all(m==widths[0] for m in widths),(w,widths)
        tab('living')
        page.click('#manage')
        assert page.evaluate('document.body.scrollWidth<=innerWidth'),w
        page.click('#discard')
        page.locator('.bind').first.click()
        assert page.evaluate("document.querySelector('#binding').scrollWidth<=document.querySelector('#binding').clientWidth"),w
        page.click('#closeBind')
    tab('home')
    for key in ['temp','rh','co2']:
        page.click(f'[data-metric="{key}"]')
        page.hover('#graph')
        assert page.is_visible('#tip')
    page.press('#graph','Home')
    first=page.inner_text('#tip')
    page.press('#graph','ArrowRight')
    assert first!=page.inner_text('#tip')
    page.press('#graph','ArrowLeft')
    assert first==page.inner_text('#tip')
    page.press('#graph','End')
    assert page.inner_text('#tip').endswith(str(status['co2'])+' ppm')
    page.press('#graph','Escape')
    assert page.is_hidden('#tip')
    page.click('[data-hours="1"]')
    page.click('#export')
    with page.expect_download() as download:
        page.click('#xlsx')
    import openpyxl
    from datetime import datetime
    with download.value.path().open('rb') as f:
        ws=openpyxl.load_workbook(f).active
    assert ws.max_row==61 and isinstance(ws['A2'].value,datetime)
    assert ws['A2'].value.microsecond==0
    assert ws['A2'].number_format=='yyyy-mm-dd hh:mm:ss'
    assert (ws['A61'].value-ws['A2'].value).total_seconds()==3540
    assert ws['B61'].value==status['co2']
    page.click('#export')
    with page.expect_download() as download:
        page.click('#csv')
    lines=download.value.path().read_text(encoding='utf-8-sig').splitlines()
    assert len(lines)==61 and lines[0].startswith('采样时间')
    assert lines[1].split(',')[0]==ws['A2'].value.strftime('%Y-%m-%d %H:%M:%S')
    # Check an actual missing interval across midnight in both export formats.
    page.evaluate('''historyData={iv_s:60,anchor:new Date(2026,11,30,0,0,5).getTime(),epoch_s:1,age_s:[193,0],co2:[450,620],temp:[-15,200],rh:[506,505]};draw()''')
    page.click('#export')
    with page.expect_download() as dl:
        page.click('#xlsx')
    with dl.value.path().open('rb') as f:
        sheet=openpyxl.load_workbook(f).active
    assert sheet['A2'].value==datetime(2026,12,29,23,56,52) and sheet['C2'].value==-1.5
    assert sheet['A3'].value==datetime(2026,12,30,0,0,5)
    page.click('#sync')
    settle()
    # A stale snapshot stays labelled. Invalid or empty records cannot be exported as new data.
    hist['n']-=1
    page.click('#sync')
    settle()
    assert '更新失败' in page.inner_text('#caption')
    hist['n']+=1
    previous=hist
    hist=dict(iv_s=60,n=1,epoch_s=0,age_s=[3900],temp=[190],rh=[500],co2=[660])
    page.click('#sync')
    settle()
    page.click('[data-hours="1"]')
    assert page.is_disabled('#export') and '1 小时' in page.inner_text('#empty')
    page.click('[data-hours="24"]')
    assert page.is_enabled('#export')
    hist=previous
    page.click('#sync')
    settle()
    for name in ['brightness','timeout']:
        page.press('#'+name,'Home')
        settle()
        assert calls[-1][1]['action']==[name]
    tab('controls')
    assert page.input_value('#color')=='#'+page.input_value('#hex').lower()
    assert page.locator('#mmode option').count()==13
    page.select_option('#mmode','7')
    page.click('#apply')
    settle()
    assert status['motor_mode']==7
    assert page.evaluate('scrollY===0')
    for el in ['#shake','#stop','#off','#paint','[data-hid="play"]']:
        page.click(el)
        settle()
    assert page.is_disabled('#shake')
    status.update(has_data=False,ble=False)
    page.click('#sync')
    settle()
    assert page.is_disabled('[data-hid="play"]') and page.text_content('#co2')=='—'
    tab('living')
    page.locator('#rooms button').first.click()
    settle()
    assert calls[-1][1]['value']==['1:L:on:卧室灯']
    page.locator('#rooms select').first.select_option('t24')
    settle()
    assert calls[-1][1]['value']==['4:A:t24:卧室空调']
    page.locator('#rooms select').last.select_option('f2')
    settle()
    assert calls[-1][1]['value']==['4:A:f2:卧室空调']
    # Separate feedback: a fan report must not acknowledge an earlier thermostat request.
    status['states'][3]=[1,26,2,4]
    page.evaluate('refresh()')
    settle()
    assert '等待' in page.locator('#rooms small').last.inner_text()
    assert 'dev1' not in page.locator('body').inner_text()
    assert page.locator('#rooms .state').first.inner_text()=='已关闭'
    status['states'][0]=[1,-1,-1,4]
    status['states'][3]=[1,24,2,5]
    page.click('#sync')
    settle()
    assert page.locator('#rooms .state').first.inner_text()=='已开启'
    page.locator('.bind').last.click()
    page.screenshot(path=OUT/'binding.png',animations='disabled')
    page.click('#probe')
    settle()
    cmd=calls[-1][1]['value'][0].split(':')[2]
    assert cmd.startswith('sync') and len(cmd)==10
    status['states'][3][3]+=1
    page.evaluate('refresh()')
    settle()
    assert '读取成功' not in page.inner_text('#probeNote')
    status['states'][3].append(int(cmd[4:]))
    status['states'][3][3]+=1
    page.evaluate('refresh()')
    settle()
    assert '读取成功' in page.inner_text('#probeNote')
    page.fill('#entity','climate.bedroom')
    page.click('#copyRule')
    rule=page.input_value('#rule')
    assert 'climate.bedroom' in rule and '!input' not in rule and 'dev4' in rule
    (OUT/'automation.yaml').write_text(rule,encoding='utf8')
    page.click('summary')
    with page.expect_download() as download:
        page.click('#blueprint')
    rule=download.value.path().read_text(encoding='utf8')
    assert '卧室空调' in rule and '!input slot' not in rule and 'dev4' in rule
    (OUT/'blueprint.yaml').write_text(rule,encoding='utf8')
    page.click('#closeBind')
    offline=True
    page.click('#sync')
    settle()
    assert page.locator('#rooms select').first.locator('option').first.text_content()=='设定温度'
    page.locator('.bind').last.click()
    assert '重新连接' in page.inner_text('#probeNote') and page.is_disabled('#probe')
    assert page.locator('#rooms .state').last.text_content()=='未知'
    page.click('#closeBind')
    offline=False
    page.click('#sync')
    settle()
    assert page.locator('#rooms select').first.locator('option').first.text_content()=='目标 24 °C'
    status['mqtt']=False
    page.click('#sync')
    settle()
    assert page.locator('#rooms button').first.is_disabled()
    tab('network')
    page.fill('#wifi_ssid','测试 + &')
    page.fill('#wifi_pass','a+b&c=123')
    page.click('#sync')
    settle()
    assert page.input_value('#wifi_ssid')=='测试 + &'
    page.on('dialog',lambda d:d.accept())
    page.click('#wireless button')
    settle()
    assert calls[-1]==('/save',dict(wifi_ssid=['测试 + &'],wifi_pass=['a+b&c=123']))
    page.fill('#mqtt_uri','mqtt://broker:1883')
    previous=len(calls)
    page.click('#broker button')
    assert len(calls)==previous
    page.check('#clear_mqtt')
    page.click('#broker button')
    settle()
    assert calls[-1][1]['clear_mqtt']==['1'] and 'wifi_ssid' not in calls[-1][1]
    tab('living')
    page.click('#manage')
    page.click('#add')
    page.locator('.device input').last.fill('榕树🌿')
    assert '灯 · 05' in page.inner_text('#screenNames')
    page.locator('.device input').last.fill('新灯')
    assert page.is_hidden('#screenNames')
    page.locator('.device').last.locator('button').first.click()
    page.click('#house .primary')
    settle()
    assert calls[-1][1]['hass_devices'][0].endswith('新灯,灯,0\n卧室空调,空调,4')
    tab('system')
    page.click('#erase')
    assert calls[-1][0]=='/save'
    def fw(data):
        page.set_input_files('#file',dict(name='SmartKnob.bin',mimeType='application/octet-stream',buffer=data))
        page.click('#flash')
        settle()
    fw(bytes(112))
    page.wait_for_function("document.getElementById('uploadmsg').textContent.includes('文件头不匹配')")
    assert calls[-1][0]=='/save'
    # Test only a public header. Never send a real image.
    image=ROOT/'build/SmartKnob.bin'
    if image.exists():
        # Reading File.slice is asynchronous, so the network can still be idle
        # immediately after clicking. Wait for the mock POST before checking it.
        with page.expect_response('http://smartknob.test/ota'):
            fw(image.read_bytes()[:112]+bytes(1024))
        settle()
        assert calls[-1][0]=='/ota'
    offline=True
    page.click('#sync')
    settle()
    assert page.is_disabled('#restart') and page.is_visible('#notice')
    assert not page.locator('#rooms [aria-pressed="true"]').count()
    offline=False
    page.click('#sync')
    settle()
    assert page.is_enabled('#restart')
    # Mobile browser with overlay scrollbars and a narrow, short viewport.
    phone=b.new_page(is_mobile=True,has_touch=True,viewport={'width':320,'height':650})
    phone.route('**/*',route_config)
    phone.on('pageerror',lambda e:errors.append(str(e)))
    phone.emulate_media(reduced_motion='reduce')
    status.update(co2=10425,has_data=True,motor_mode=1,mqtt=True)
    status['hass_devices']=status['hass_devices'].replace('卧室灯','卧室衣柜顶灯')
    phone.goto('http://smartknob.test/')
    phone.wait_for_function('historyData!==undefined')
    for name in ('home','controls','living','network','system'):
        phone.tap(f'nav [href="#{name}"]')
        phone.wait_for_function(f'view==="{name}" && !reading')
        phone.evaluate('window.scrollTo(0,document.documentElement.scrollHeight)')
        assert phone.evaluate('''() => {
          const bounds=sel=>document.querySelector(sel).getBoundingClientRect();
          return bounds('footer').bottom<bounds('nav').top &&
            document.documentElement.scrollWidth<=innerWidth &&
            !Array.from(document.querySelectorAll('section,button,.title,.line,.metrics strong,h2')).some(
              el=>el.clientWidth && el.scrollWidth>el.clientWidth+1);
        }'''),name
        if name=='home':
            phone.tap('#export')
            assert phone.is_visible('#exportDialog')
            phone.tap('#closeExport')
        if name=='living':
            phone.locator('.bind').last.tap()
            assert phone.is_visible('#binding')
            phone.tap('#closeBind')
    phone.close()
    # Capture the offline demonstration with touch viewport and overlay scrollbars.
    preview=b.new_page(is_mobile=True,has_touch=True,device_scale_factor=2,viewport={'width':390,'height':1170})
    preview_glass=material(preview,"no-preference")
    preview.goto((OUT/'preview.html').as_uri())
    preview.wait_for_function("!reading && !!historyData")
    preview.screenshot(path=OUT/'mobile-overview.png',animations='disabled')
    preview.set_viewport_size({'width':390,'height':844})
    preview.evaluate('window.scrollTo(0,document.documentElement.scrollHeight)')
    preview.screenshot(path=OUT/'mobile-history.png',animations='disabled')
    preview.evaluate('location.hash="living"')
    preview.wait_for_function("view==='living' && !reading")
    preview.screenshot(path=OUT/'mobile-living.png',animations='disabled')
    preview.close()
    assert not errors,errors
    print('14 viewport widths x 5 tabs, chart, CSV, controls, forms, OTA, offline and reconnect passed')
    b.close()
