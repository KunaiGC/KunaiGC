// Run from KunaiLoader with @napi-rs/canvas and @fontsource/lato installed.
// This optional offline step produces the packed, endian-independent XFB assets.
const { createCanvas, GlobalFonts, Path2D } = require('@napi-rs/canvas');
const fs = require('node:fs');
const { deflateSync } = require('node:zlib');
const logo = Buffer.from(fs.readFileSync('source/gfx/kunai_logo.h','utf8')
  .match(/0x[0-9a-f]{2}/gi).map(v => parseInt(v,16)));
function mark(ctx,x,y,width) {
  const scale = width/250;
  ctx.save();
  ctx.translate(x,y);
  ctx.scale(scale,scale);
  ctx.fillStyle = '#f3f0ff';
  ctx.beginPath();
  for(let j=0;j<81;j++) for(let i=0;i<250;i++)
    if(logo[j*32+(i>>3)] & (128>>(i%8))) ctx.rect(i,j,1,1);
  ctx.fill();
  ctx.restore();
}
const icons = [
  'M7 4v16l13-8Z',
  'M12 3v12m-5-5 5 5 5-5M4 16v5h16v-5',
  'M8 6h8c4 0 5 5 6 12 0 3-3 3-5 0l-2-3H9l-2 3c-2 3-5 3-5 0C3 11 4 6 8 6ZM6 11h5m-2.5-2.5v5M16 11h.2M19 9h.2',
  'M4 4h16v16H4zM8 8h8v8H8zM8 1v3m8-3v3M8 20v3m8-3v3M1 8h3m-3 8h3M20 8h3m-3 8h3',
  'M4 5h16v14H4zM7 9h10M7 13h5',
  'M2 5h8l2 3h10v12H2Z',
  'M3 4h18v13H3zM7 17v3h10v-3M7 8v4m3-4v4m4-4v4m3-4v4',
  'M9 6l6 6-6 6'
];
function yuv(ctx,x,y,w,h) {
  const src = ctx.getImageData(x,y,w,h).data, out = Buffer.alloc(w*h*2);
  for(let i=0;i<src.length;i+=8) {
    const [r,g,b,,R,G,B]=src.subarray(i,i+7);
    out[i/2] = Math.round(16+.257*r+.504*g+.098*b);
    out[i/2+1] = Math.round(128-.074*(r+R)-.1455*(g+G)+.2195*(b+B));
    out[i/2+2] = Math.round(16+.257*R+.504*G+.098*B);
    out[i/2+3] = Math.round(128+.2195*(r+R)-.184*(g+G)-.0355*(b+B));
  }
  return out;
}
// Controller sprites follow the order after NO_ICON in ui.h. Store Y, Cb,
// Cr and alpha per pixel so the same sprite works on a highlighted row.
function buttons() {
  const c = createCanvas(32,32).getContext('2d');
  const sprites = [];
  function save() {
    const pixels = c.getImageData(0,0,32,32).data;
    const out = Buffer.alloc(pixels.length);
    for(let i=0;i<out.length;i+=4) {
      const [r,g,b,a] = pixels.subarray(i,i+4);
      out[i] = Math.round(16+.257*r+.504*g+.098*b);
      out[i+1] = Math.round(128-.148*r-.291*g+.439*b);
      out[i+2] = Math.round(128+.439*r-.368*g-.071*b);
      out[i+3] = a;
    }
    sprites.push(out);
    c.clearRect(0,0,32,32);
  }
  function cap(path, light, face, edge) {
    c.save();
    c.lineJoin = 'round';
    c.translate(0,1.5);
    c.lineWidth = 3;
    c.strokeStyle = '#100f24';
    c.stroke(path);
    c.fillStyle = edge;
    c.fill(path);
    c.translate(0,-1.5);
    c.lineWidth = 2;
    c.strokeStyle = '#17172d';
    c.stroke(path);
    const gradient = c.createLinearGradient(12,2,18,29);
    gradient.addColorStop(0,light);
    gradient.addColorStop(.6,face);
    gradient.addColorStop(1,edge);
    c.fillStyle = gradient;
    c.fill(path);
    c.clip(path);
    c.translate(0,1);
    c.strokeStyle = '#ffffff88';
    c.lineWidth = 1;
    c.stroke(path);
    c.restore();
  }
  const silver = ['#fcfcff','#c6cad9','#858da7'];
  for(const key of ['A','B','X','Y','Z','START']) {
    const p = new Path2D();
    if(key==='A' || key==='B' || key==='START') {
      p.arc(16,15,key==='A'?13.5:key==='B'?11.5:9,0,Math.PI*2);
      cap(p,...(key==='A'?['#88ffe3','#34d8a4','#0b936f']:
                key==='B'?['#ffb8ac','#ff565e','#b92148']:silver));
    } else if(key==='Z') {
      cap(new Path2D('M3 9Q3 6 7 6H21Q29 6 30 14V20Q30 24 26 24H6Q2 24 2 20Z'),
          '#c0aaff','#8972f6','#563dc2');
    } else {
      cap(new Path2D(key==='X'?
        'M18 2C27 3 30 19 24 26C19 32 9 29 9 23C10 17 10 14 8 10C6 4 12 1 18 2Z':
        'M3 14C6 5 23 3 28 11C33 18 27 25 21 24C16 22 13 22 9 24C3 26 0 20 3 14Z'),...silver);
    }
    c.fillStyle = key==='Z'?'#ffffff':'#14152a';
    if(key==='START') {
      c.fill(new Path2D('M14 10L21 15L14 20Z'));
    } else {
      c.font='bold 16px Kunai';
      c.fillText(key, (key==='X'?17:16)-c.measureText(key).width/2,20.5);
    }
    save();
  }
  const cross = new Path2D('M10 2H22V9H30V21H22V29H10V21H2V9H10Z');
  for(const active of [[3],[1],[0],[2],[3,1],[0,2]]) {
    cap(cross,'#858799','#51556c','#303244');
    for(let i=0;i<4;i++) {
      c.save();
      c.translate(16,15.5);
      c.rotate(i*Math.PI/2);
      c.fillStyle = active.includes(i)?'#ffffff':'#282938';
      c.fill(new Path2D('M0 -12L4 -6H-4Z'));
      c.restore();
    }
    save();
  }
  return sprites;
}

async function pack() {
  const font = require.resolve('@fontsource/lato/latin-700.css').replace('latin-700.css','files/lato-latin-700-normal.woff');
  if(!GlobalFonts.registerFromPath(font,'Kunai')) throw Error('Missing Lato');
  const c=createCanvas(640,480).getContext('2d');
  const bg=c.createRadialGradient(479,205,0,479,205,425);
  bg.addColorStop(0,'#302560'); bg.addColorStop(1,'#111029');
  c.fillStyle=bg; c.fillRect(0,0,640,480);
  c.fillStyle='#494467'; c.fillRect(40,81,560,2); c.fillRect(40,408,560,2);
  mark(c,40,34,86);
  c.save(); c.transform(1,0,-.17,1,137,55); c.font='bold 22px Kunai';
  c.fillStyle='#f6f5ff'; c.fillText('Kunai',0,0); c.fillStyle='#b8acff';
  c.fillText('Loader',c.measureText('Kunai').width,0); c.restore();
  const blocks=[yuv(c,0,0,640,480)];
  const mask=createCanvas(24,28).getContext('2d');
  function alpha() {
    return Buffer.from(mask.getImageData(0,0,24,28).data.filter((_,i)=>i%4===3));
  }
  // Advances are in eighths of a pixel, so rounding does not add up along a
  // line. Lato's space is too narrow at these sizes.
  for(const size of [15,18,22]) {
    mask.font='bold '+size+'px Kunai';
    for(let i=32;i<127;i++) {
      mask.clearRect(0,0,24,28);
      const ch=String.fromCharCode(i);
      mask.fillText(ch,1,14+Math.round(size*.35));
      blocks.push(Buffer.from([Math.round((ch===' '?size/4:mask.measureText(ch).width)*8)]),alpha());
    }
  }
  // Kerning for every pair in 1/256 em. Spaces keep their width.
  const kerning=Buffer.alloc(95*95);
  mask.font='bold 256px Kunai';
  const single=[...Array(95).keys()].map(i=>mask.measureText(String.fromCharCode(i+32)).width);
  for(let i=1;i<95;i++) for(let j=1;j<95;j++)
    kerning.writeInt8(Math.max(-128,Math.min(127,Math.round(
      mask.measureText(String.fromCharCode(i+32,j+32)).width-single[i]-single[j]))),i*95+j);
  blocks.push(kerning);
  for(const path of icons) {
    mask.clearRect(0,0,24,28); mask.lineWidth=2; mask.lineCap=mask.lineJoin='round';
    mask.save(); mask.translate(0,2); mask.stroke(new Path2D(path)); mask.restore();
    blocks.push(alpha());
  }
  blocks.push(...buttons());
  fs.writeFileSync('assets/gui.bin',deflateSync(Buffer.concat(blocks),{level:9}));
}
pack().catch(e=>{console.error(e);process.exitCode=1});
