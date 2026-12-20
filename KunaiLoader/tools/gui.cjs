// Run from KunaiLoader with @napi-rs/canvas and @fontsource/lato installed.
// This optional offline step produces the packed, endian-independent XFB assets.
const { createCanvas, loadImage, GlobalFonts, Path2D } = require('@napi-rs/canvas');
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
async function pack() {
  const font = require.resolve('@fontsource/lato/latin-700.css').replace('latin-700.css','files/lato-latin-700-normal.woff');
  if(!GlobalFonts.registerFromPath(font,'Kunai')) throw Error('Missing Lato');
  const c=createCanvas(640,480).getContext('2d');
  const bg=c.createRadialGradient(479,205,0,479,205,425);
  bg.addColorStop(0,'#302560'); bg.addColorStop(1,'#111029');
  c.fillStyle=bg; c.fillRect(0,0,640,480);
  c.fillStyle='#494467'; c.fillRect(40,81,560,2); c.fillRect(40,408,560,2);
  mark(c,40,31,102);
  c.save(); c.transform(1,0,-.17,1,155,56); c.font='bold 26px Kunai';
  c.fillStyle='#f6f5ff'; c.fillText('Kunai',0,0); c.fillStyle='#b8acff';
  c.fillText('Loader',c.measureText('Kunai').width,0); c.restore();
  const blocks=[yuv(c,0,0,640,480)];
  c.drawImage(await loadImage('assets/console.png'),362,101,204,204);
  c.save(); c.translate(463,171); c.transform(.265,.034,-.068,.211,0,0);
  mark(c,-125,-40.5,250); c.restore();
  blocks.push(yuv(c,362,101,204,204));
  const mask=createCanvas(24,28).getContext('2d');
  function alpha() {
    return Buffer.from(mask.getImageData(0,0,24,28).data.filter((_,i)=>i%4===3));
  }
  for(const size of [15,18,22]) {
    mask.font='bold '+size+'px Kunai';
    for(let i=32;i<127;i++) {
      mask.clearRect(0,0,24,28);
      const ch=String.fromCharCode(i);
      mask.fillText(ch,1,14+Math.round(size*.35));
      blocks.push(Buffer.from([Math.round(mask.measureText(ch).width)]),alpha());
    }
  }
  for(const path of icons) {
    mask.clearRect(0,0,24,28); mask.lineWidth=2; mask.lineCap=mask.lineJoin='round';
    mask.save(); mask.translate(0,2); mask.stroke(new Path2D(path)); mask.restore();
    blocks.push(alpha());
  }
  fs.writeFileSync('assets/gui.bin',deflateSync(Buffer.concat(blocks),{level:9}));
}
pack().catch(e=>{console.error(e);process.exitCode=1});
