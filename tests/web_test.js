// Exercise the helpers from the decompressed response produced by services_test.
const fs=require('node:fs'), assert=require('node:assert/strict'), vm=require('node:vm');
const html=fs.readFileSync('page.html','utf8');
const status=JSON.parse(fs.readFileSync('status.json','utf8'));
const js=html.split('<script>')[1].split('</script>')[0];
const ids=Array.from(html.matchAll(/\bid="([^"]+)"/g),m=>m[1]);
assert.equal(new Set(ids).size,ids.length);
for(const [,id] of js.matchAll(/\$\('([^']+)'\)/g)) assert(ids.includes(id),id);
const ctx=vm.createContext({TextEncoder,TextDecoder});
const run=src=>vm.runInContext(src,ctx,{timeout:2000});
run(js.split('// Browser bindings')[0]);
assert.equal(run('modes.length'),13);
assert.equal(ctx.screenName('儿童房床头灯','灯',2),'儿童房床头灯');
assert.equal(ctx.screenName('榕树🌿','空调',1),'空调 · 02');
assert.equal(status.motor_ready,true);
assert.equal(status.feedback_enabled,true);
assert.equal(status.temp,-1.5);
assert.equal(run('deviceLine("一二三四五六","灯")'),'一二三四五六,灯');
for(const str of ['',' ，','a,b','一二三四五六七']) assert.throws(()=>ctx.deviceLine(str,'灯'));
const h={anchor:new Date(2026,11,30,0,0,5).getTime(),age_s:Array.from({length:1440},(_,i)=>(1439-i)*60),iv_s:60,co2:Array(1440).fill(700),temp:Array(1440).fill(-15),rh:Array(1440).fill(546)};
for(const t of [1,6,24]) {
  const lines=ctx.csvText(h,t).split('\r\n');
  assert.equal(lines.length,t*60+1);
  assert.equal(lines.at(-1),'2026-12-30 00:00:05,700,-1.5,54.6');
  assert.equal(lines[1],[ctx.localTime(h.anchor-(t*60-1)*60000),700,-1.5,54.6].join(','));
}
h.age_s[1438]=193;
assert(ctx.csvText(h,1).includes('2026-12-29 23:56:52,700'));
const head=Buffer.alloc(112);
head[0]=0xe9;head[12]=9;head.writeUInt32LE(0xabcd5432,32);head.write('SmartKnob',80);
const file={name:'app.bin',size:2000000};
ctx.checkFirmware(file,head);
assert.throws(()=>ctx.checkFirmware({...file,size:3145729},head));
for(const pos of [0,12,13,32,80]) {
  const invalid=Buffer.from(head);
  invalid[pos]^=1;
  assert.throws(()=>ctx.checkFirmware(file,invalid));
}
console.log('Web bundle, status, fields, history ranges, CSV and OTA header checks passed');
