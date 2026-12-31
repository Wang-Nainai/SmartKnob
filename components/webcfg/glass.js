// Optical effects are local to this browser. No device state or API calls.
function setupGlass() {
  const preference=$('material');
  const reduce=matchMedia('(prefers-reduced-transparency: reduce)');
  const still=matchMedia('(prefers-reduced-motion: reduce)');
  const panes=all('nav,header .line,main section:not(#rooms section),.panel');
  const root=document.documentElement;
  const ns='http://www.w3.org/2000/svg';
  const cache=new WeakMap();
  const canBend=window.ResizeObserver && window.SVGFEDisplacementMapElement &&
    CSS.supports('backdrop-filter','url(#lens) blur(1px)');
  const observer=canBend && new ResizeObserver(entries=>{
    for(const {target} of entries) {
      const item=cache.get(target);
      clearTimeout(item.timer);
      if(!root.classList.contains('solid') && target.offsetWidth)
        item.timer=setTimeout(()=>fitLens(target,item),80);
    }
  });

  // Red and green encode the inward normal of a rounded rectangle.
  // Displace the backdrop only at the bevel, at half resolution.
  function fitLens(el,item) {
    const w=el.offsetWidth,h=el.offsetHeight;
    if(!w||!h||root.classList.contains('solid'))return;
    if(w*h>2000000) {
      el.style.removeProperty('--lens');
      item.key='';
      return;
    }
    const r=Math.min(parseFloat(getComputedStyle(el).borderTopLeftRadius),w/2,h/2);
    const key=[w,h,r].join('/');
    if(item.key===key)return;
    const cv=document.createElement('canvas');
    cv.width=Math.ceil(w/2);
    cv.height=Math.ceil(h/2);
    const ctx=cv.getContext('2d');
    if(!ctx)return;
    const map=ctx.createImageData(cv.width,cv.height);
    const width=Math.min(r*.64,14);
    for(let y=0;y<cv.height;y++) {
      const dy=1+2*y-h/2,ny=Math.sign(dy)*Math.max(0,Math.abs(dy)-h/2+r);
      for(let x=0;x<cv.width;x++) {
        const dx=1+2*x-w/2,nx=Math.sign(dx)*Math.max(0,Math.abs(dx)-w/2+r);
        const len=Math.sqrt(nx*nx+ny*ny),d=r-len;
        const a=d<width && len ? 126*Math.pow(1-Math.max(0,d)/width,2)/len : 0;
        const i=4*(y*cv.width+x);
        map.data[i]=128-nx*a;
        map.data[i+1]=128-ny*a;
        map.data[i+3]=255;
      }
    }
    ctx.putImageData(map,0,0);
    const url=cv.toDataURL();
    if(!url.startsWith('data:image/png'))return;
    if(!item.filter) {
      const node=document.createElementNS(ns,'filter');
      node.id='edge-'+item.index;
      node.setAttribute('color-interpolation-filters','sRGB');
      for(const attr of ['x','y','width','height'])
        node.setAttribute(attr,attr.length===1?'0%':'100%');
      const image=document.createElementNS(ns,'feImage');
      image.setAttribute('preserveAspectRatio','none');
      image.setAttribute('result','map');
      const bend=document.createElementNS(ns,'feDisplacementMap');
      for(const [attr,value] of Object.entries({in:'SourceGraphic',in2:'map',scale:44,xChannelSelector:'R',yChannelSelector:'G'}))
        bend.setAttribute(attr,value);
      node.append(image,bend);
      $('optics').append(node);
      item.filter=node;
    }
    item.filter.firstChild.setAttribute('href',url);
    el.style.setProperty('--lens','url(#'+item.filter.id+')');
    item.key=key;
  }
  for(const [index,pane] of panes.entries()) {
    cache.set(pane,{index});
    pane.addEventListener('pointermove',event=>{
      if(still.matches || root.classList.contains('solid') || event.pointerType!=='mouse')return;
      const {left,top}=pane.getBoundingClientRect();
      pane.style.setProperty('--px',Math.round(event.clientX-left)+'px');
      pane.style.setProperty('--py',Math.round(event.clientY-top)+'px');
    });
    pane.addEventListener('pointerleave',()=>{
      pane.style.removeProperty('--px');
      pane.style.removeProperty('--py');
    });
  }
  function update() {
    const solid=preference.value==='solid'||(preference.value==='auto' && reduce.matches);
    root.classList.toggle('solid',solid);
    if(!observer)return;
    observer.disconnect();
    if(!solid)for(const pane of panes)observer.observe(pane);
  }
  try {
    const saved=localStorage.getItem('smartknob.material');
    if(['auto','glass','solid'].includes(saved))preference.value=saved;
  } catch {}
  preference.onchange=()=>{
    update();
    try {localStorage.setItem('smartknob.material',preference.value)} catch {}
  };
  reduce.addEventListener?.('change',update);
  update();
}
setupGlass();
