// the page's scripts without a browser
const fs = require('fs'), vm = require('vm'), zlib = require('zlib'), path = require('path'), dir = path.join(__dirname, 'page');
const ctx = vm.createContext({console, Math, atob, Uint8Array, Uint32Array, Uint8ClampedArray, Float32Array, Infinity, setTimeout, Date, performance}); ctx.self = ctx;
const load = f => vm.runInContext(fs.readFileSync(path.join(dir, f), 'utf8').replace(/^(const|let) (\w+)/gm, 'var $2').replace(/^class (\w+)/gm, 'var $1 = class $1'), ctx, {filename: f});
for (const f of ['font.js', 'engine.js', 'icons.js', 'content.js', 'look.js', 'words.js', 'apps.js', 'sheets.js']) if (fs.existsSync(path.join(dir, f))) load(f);
function png(w, h, rgba) {
  const T = new Uint32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c >>> 1 ^ (c & 1 ? 0xedb88320 : 0); return c; }), crc = b => { let c = ~0; for (const x of b) c = T[(c ^ x) & 255] ^ c >>> 8; return ~c >>> 0; };
  const chunk = (t, d) => { const b = Buffer.concat([Buffer.from(t), d]), l = Buffer.alloc(4), e = Buffer.alloc(4); l.writeUInt32BE(d.length); e.writeUInt32BE(crc(b)); return Buffer.concat([l, b, e]); }, head = Buffer.alloc(13); head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 6;
  const raw = Buffer.alloc((w * 4 + 1) * h); for (let y = 0; y < h; y++) Buffer.from(rgba.buffer, y * w * 4, w * 4).copy(raw, y * (w * 4 + 1) + 1); return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', head), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}
const run = s => vm.runInContext(s, ctx);
const zoom = (s, n) => { const W = s.W * n, H = s.H * n, o = new Uint32Array(W * H); for (let j = 0; j < H; j++) for (let i = 0; i < W; i++) o[j * W + i] = s.px[(j / n | 0) * s.W + (i / n | 0)]; return [W, H, new Uint8Array(o.buffer)]; };
module.exports = {ctx, run, png, zoom};
