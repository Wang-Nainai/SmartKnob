// All rows come from a single HTTP snapshot. Device ages account for sensor gaps.
function localTime(ms) {
  const d=new Date(ms), pad=v=>String(v).padStart(2,'0');
  return [d.getFullYear(),pad(d.getMonth()+1),pad(d.getDate())].join('-')+' '+
    [d.getHours(),d.getMinutes(),d.getSeconds()].map(pad).join(':');
}
function firstRow(data,hours) {
  const i=data.age_s.findIndex(age=>age<hours*3600);
  return i<0?data.age_s.length:i;
}
function windowData(data,key,hours) {
  return data[key].slice(firstRow(data,hours)).map(v=>v/metrics[key][2]);
}
function sampleRows(data,hours) {
  const start=firstRow(data,hours);
  return data.age_s.slice(start).map((age,i)=>[data.anchor-age*1000,
    data.co2[start+i],data.temp[start+i]/10,data.rh[start+i]/10]);
}
const headings=['采样时间（本地）','二氧化碳 (ppm)','温度 (°C)','相对湿度 (%)'];
function csvText(data,hours) {
  return '\ufeff'+[headings.join(','),...sampleRows(data,hours).map(([ms,...v])=>[localTime(ms),...v].join(','))].join('\r\n');
}

// Small store-only ZIP writer for the fixed spreadsheet parts. No remote libraries.
function zipStore(files) {
  const entries=[], directory=[], enc=new TextEncoder();
  let offset=0, size=0;
  for(const [path,content] of Object.entries(files)) {
    const name=enc.encode(path), bytes=enc.encode(content);
    let crc=-1;
    for(const byte of bytes) {
      crc^=byte;
      for(let b=0;b<8;b++)crc=(crc>>>1)^((crc&1)?0xedb88320:0);
    }
    const header=new DataView(new ArrayBuffer(30));
    header.setUint32(0,0x04034b50,true);
    header.setUint16(4,20,true);
    header.setUint16(12,33,true);
    header.setUint32(14,~crc,true);
    header.setUint32(18,bytes.length,true);
    header.setUint32(22,bytes.length,true);
    header.setUint16(26,name.length,true);
    entries.push(header.buffer,name,bytes);
    const central=new DataView(new ArrayBuffer(46));
    central.setUint32(0,0x02014b50,true);
    central.setUint16(4,20,true);
    new Uint8Array(central.buffer).set(new Uint8Array(header.buffer,4),6);
    central.setUint32(42,offset,true);
    directory.push(central.buffer,name);
    offset+=30+name.length+bytes.length;
    size+=46+name.length;
  }
  const end=new DataView(new ArrayBuffer(22));
  end.setUint32(0,0x06054b50,true);
  end.setUint16(8,directory.length/2,true);
  end.setUint16(10,directory.length/2,true);
  end.setUint32(12,size,true);end.setUint32(16,offset,true);
  return new Blob([...entries,...directory,end.buffer],{type:'application/vnd.openxmlformats-officedocument.spreadsheetml.sheet'});
}
function workbook(data,hours) {
  const ns='http://schemas.openxmlformats.org/spreadsheetml/2006/main';
  const rel='http://schemas.openxmlformats.org/officeDocument/2006/relationships';
  const pkg='http://schemas.openxmlformats.org/package/2006/relationships';
  const mime='application/vnd.openxmlformats-officedocument.spreadsheetml.';
  const rows=sampleRows(data,hours);
  const cells=rows.map(([ms,...values],i)=>{
    const local=ms-new Date(ms).getTimezoneOffset()*60000;
    const date=local/86400000+25569;
    return '<row r="'+(i+2)+'"><c s="2"><v>'+date+'</v></c>'+values.map(v=>'<c><v>'+v+'</v></c>').join('')+'</row>';
  }).join('');
  return zipStore({
    '[Content_Types].xml':'<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Override PartName="/xl/workbook.xml" ContentType="'+mime+'sheet.main+xml"/><Override PartName="/xl/styles.xml" ContentType="'+mime+'styles+xml"/><Override PartName="/xl/worksheets/sheet1.xml" ContentType="'+mime+'worksheet+xml"/></Types>',
    '_rels/.rels':'<Relationships xmlns="'+pkg+'"><Relationship Id="rId1" Type="'+rel+'/officeDocument" Target="xl/workbook.xml"/></Relationships>',
    'xl/workbook.xml':'<workbook xmlns="'+ns+'" xmlns:r="'+rel+'"><sheets><sheet name="环境记录" sheetId="1" r:id="rId1"/></sheets></workbook>',
    'xl/_rels/workbook.xml.rels':'<Relationships xmlns="'+pkg+'"><Relationship Id="rId1" Type="'+rel+'/worksheet" Target="worksheets/sheet1.xml"/><Relationship Id="rId2" Type="'+rel+'/styles" Target="styles.xml"/></Relationships>',
    'xl/styles.xml':'<styleSheet xmlns="'+ns+'"><numFmts count="1"><numFmt numFmtId="164" formatCode="yyyy-mm-dd hh:mm:ss"/></numFmts>'+
      '<fonts count="2"><font><sz val="11"/><name val="Calibri"/></font><font><b/><color rgb="FFFFFFFF"/><sz val="11"/></font></fonts>'+
      '<fills count="3"><fill><patternFill patternType="none"/></fill><fill><patternFill patternType="gray125"/></fill><fill><patternFill patternType="solid"><fgColor rgb="FF2255AA"/></patternFill></fill></fills>'+
      '<borders count="1"><border/></borders><cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>'+
      '<cellXfs count="3"><xf xfId="0"/><xf xfId="0" fontId="1" fillId="2" applyFill="1" applyFont="1"/><xf xfId="0" numFmtId="164" applyNumberFormat="1"/></cellXfs><cellStyles count="1"><cellStyle name="Normal" xfId="0" builtinId="0"/></cellStyles></styleSheet>',
    'xl/worksheets/sheet1.xml':'<worksheet xmlns="'+ns+'"><sheetViews><sheetView workbookViewId="0"><pane ySplit="1" topLeftCell="A2" activePane="bottomLeft" state="frozen"/></sheetView></sheetViews>'+
      '<cols><col min="1" max="1" width="26" customWidth="1"/><col min="2" max="4" width="21" customWidth="1"/></cols>'+
      '<sheetData><row r="1" ht="23" customHeight="1">'+headings.map(v=>'<c s="1" t="inlineStr"><is><t>'+v+'</t></is></c>').join('')+
      '</row>'+cells+'</sheetData><autoFilter ref="A1:D'+(rows.length+1)+'"/></worksheet>'
  });
}
