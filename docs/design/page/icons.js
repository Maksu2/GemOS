'use strict';
// The signs of GemOS: solid shapes of one colour on a 64-unit grid, the
// details cut out of them. An outline is an SVG path, turned into points here.

const R = (x, y, w, h, r = 0) => r ? `M${x + r} ${y}H${x + w - r}A${r} ${r} 0 0 1 ${x + w} ${y + r}V${y + h - r}A${r} ${r} 0 0 1 ${x + w - r} ${y + h}H${x + r}A${r} ${r} 0 0 1 ${x} ${y + h - r}V${y + r}A${r} ${r} 0 0 1 ${x + r} ${y}Z` : `M${x} ${y}H${x + w}V${y + h}H${x}Z`;
const O = (x, y, r) => `M${x - r} ${y}A${r} ${r} 0 0 1 ${x + r} ${y}A${r} ${r} 0 0 1 ${x - r} ${y}Z`;
const GEAR = (() => { // eight round teeth
  const P = [], n = 8, at = (r, a) => [32 + r * Math.cos(a), 32 + r * Math.sin(a)]; for (let i = 0; i < n; i++) { const a = i * 2 * Math.PI / n, w = Math.PI / n; for (const [r, o] of [[20.5, -.62], [27, -.40], [28, -.30], [28, .30], [27, .40], [20.5, .62]]) P.push(at(r, a + o * w)); for (const o of [.8, 1, 1.2]) P.push(at(20, a + o * w)); }
  return 'M' + P.map(p => p.map(v => v.toFixed(2)).join(' ')).join('L') + 'Z'; })();
const PALETTE = 'M32 6C17.1 6 5 17.2 5 31.3S17.1 58 31 58c4.3 0 6.6-2.7 6.6-6 0-3.6-2.9-4.8-2.9-8.2 0-3 2.5-5.3 5.9-5.3h7.6C54.4 38.5 59 34.3 59 28 59 15.6 46.9 6 32 6z'.replace('S17.1 58 31 58', 'C5 45.9 17.1 58 31 58');
const LETTER = 'M29.4 17h5.2a1.5 1.5 0 0 1 1.4 1L45.6 45.2a1.2 1.2 0 0 1-1.1 1.6h-4.2a1.5 1.5 0 0 1-1.4-1l-1.9-5.6H27l-1.9 5.6a1.5 1.5 0 0 1-1.4 1h-4.2a1.2 1.2 0 0 1-1.1-1.6L28 18a1.5 1.5 0 0 1 1.4-1zM28.8 34.6h6.4L32 25z';
const PROMPT = 'M15.5 24.2l3.3-3.3a1 1 0 0 1 1.4 0l10.4 10.4a1 1 0 0 1 0 1.4L20.2 43.1a1 1 0 0 1-1.4 0l-3.3-3.3a1 1 0 0 1 0-1.4L21.9 32l-6.4-6.4a1 1 0 0 1 0-1.4z';
const HILLS = 'M11 45.5V44l11.6-11.6a3.5 3.5 0 0 1 5 0L35 39.8l8.6-9.6a3.5 3.5 0 0 1 5.2 0L53 35v10.5a3 3 0 0 1-3 3H14a3 3 0 0 1-3-3z';

// -- turning a path into points
const OUTLINES = new Map();
function outline(d) {
  let o = OUTLINES.get(d); if (o) return o; o = []; const t = d.match(/[a-zA-Z]|-?(?:\d+\.?\d*|\.\d+)/g); let i = 0, c, x = 0, y = 0, sx = 0, sy = 0, cmd = 'M';
  const n = () => +t[i++], to = (a, b) => c.push([x = a, y = b]);
  while (i < t.length) {
    if (/[a-zA-Z]/.test(t[i])) cmd = t[i++]; const rel = cmd === cmd.toLowerCase(), X = rel ? x : 0, Y = rel ? y : 0;
    switch (cmd.toUpperCase()) {
      case 'M': o.push(c = []); to(X + n(), Y + n()); sx = x; sy = y; cmd = rel ? 'l' : 'L'; break;
      case 'L': to(X + n(), Y + n()); break; case 'H': to(X + n(), y); break; case 'V': to(x, Y + n()); break;
      case 'C': { const p = [x, y, X + n(), Y + n(), X + n(), Y + n(), X + n(), Y + n()]; for (let k = 1; k <= 16; k++) { const u = k / 16, v = 1 - u, f = j => v * v * v * p[j] + 3 * v * v * u * p[j + 2] + 3 * v * u * u * p[j + 4] + u * u * u * p[j + 6]; to(f(0), f(1)); } break; }
      case 'A': {
        let r = n(); n(); n(); const big = n(), dir = n(), ex = X + n(), ey = Y + n(), dx = (x - ex) / 2, dy = (y - ey) / 2, l = Math.hypot(dx, dy); r = Math.max(r, l); const h = Math.sqrt(Math.max(0, r * r - l * l)) / (l || 1) * (big === dir ? -1 : 1), cx = (x + ex) / 2 - h * -dy, cy = (y + ey) / 2 - h * dx;
        let a = Math.atan2(y - cy, x - cx), b = Math.atan2(ey - cy, ex - cx); if (dir && b < a) b += 2 * Math.PI; if (!dir && b > a) b -= 2 * Math.PI; const m = Math.max(2, Math.ceil(Math.abs(b - a) / .2)); for (let k = 1; k < m; k++) { const u = a + (b - a) * k / m; to(cx + r * Math.cos(u), cy + r * Math.sin(u)); } to(ex, ey); break; }
      case 'Z': x = sx; y = sy; break;
    }
  }
  OUTLINES.set(d, o); return o;
}
// a thick line with round ends, a turned shape, an oval
const bar = (x, y, X, Y, w) => { const a = Math.atan2(Y - y, X - x), u = Math.sin(a) * w / 2, v = -Math.cos(a) * w / 2, r = w / 2, f = n => n.toFixed(2); return `M${f(x + u)} ${f(y + v)}L${f(X + u)} ${f(Y + v)}A${r} ${r} 0 0 1 ${f(X - u)} ${f(Y - v)}L${f(x - u)} ${f(y - v)}A${r} ${r} 0 0 1 ${f(x + u)} ${f(y + v)}Z`; };
const spin = (d, deg, cx = 32, cy = 32) => { const a = deg * Math.PI / 180, c = Math.cos(a), s = Math.sin(a); return outline(d).map(p => 'M' + p.map(([x, y]) => `${(cx + (x - cx) * c - (y - cy) * s).toFixed(2)} ${(cy + (x - cx) * s + (y - cy) * c).toFixed(2)}`).join('L') + 'Z').join(''); };
const oval64 = (x, y, a, b) => 'M' + Array.from({length: 48}, (_, i) => `${(x + a * Math.cos(i * Math.PI / 24)).toFixed(2)} ${(y + b * Math.sin(i * Math.PI / 24)).toFixed(2)}`).join('L') + 'Z';

const SIGN = {
  files: ['M6 18a7 7 0 0 1 7-7h11.4a7 7 0 0 1 5 2.1l3.7 3.9H51a7 7 0 0 1 7 7v1H6z', 'M6 28h52v18a8 8 0 0 1-8 8H14a8 8 0 0 1-8-8z'],
  editor: [R(11, 5, 42, 54, 9) + R(21, 18, 22, 5, 2.5) + R(21, 29, 22, 5, 2.5) + R(21, 40, 13, 5, 2.5)],
  terminal: [R(4, 9, 56, 46, 10) + PROMPT + R(34, 38, 15, 5, 2.5)],
  rich: [R(9, 5, 46, 54, 9) + LETTER],
  paint: [PALETTE + O(19.5, 31, 4.3) + O(24, 19.5, 4.3) + O(36.5, 16, 4.3) + O(47.5, 23, 4.3)],
  photos: [R(4, 9, 56, 46, 10) + O(19.5, 22.5, 5) + HILLS],
  tasks: [R(7, 33, 13, 23, 4.5), R(25.5, 8, 13, 48, 4.5), R(44, 22, 13, 34, 4.5)],
  versions: [R(5, 9, 54, 14, 5), 'M9 27h46v19a9 9 0 0 1-9 9H18a9 9 0 0 1-9-9z' + R(23, 33, 18, 6, 3)],
  settings: [GEAR + O(32, 32, 9)],
  log: [R(10, 5, 44, 54, 8) + 'M19.5 44H54v5H19.5a2.5 2.5 0 0 1 0-5z' + R(21, 15, 22, 5, 2.5) + R(21, 25, 14, 5, 2.5)],
  gem: ['M16.5 10H25L18.5 24H5.5L14 11.3A3 3 0 0 1 16.5 10z', 'M28.5 10h7L42 24H22z', 'M39 10h8.5a3 3 0 0 1 2.5 1.3L58.5 24h-13z', 'M5.5 27.5H18.7L28.5 54z', 'M22.2 27.5H41.8L32 56z', 'M45.3 27.5H58.5L35.5 54z'],
  home: ['M8 29.6a6 6 0 0 1 2-4.5L28 9.1a6 6 0 0 1 8 0l18 16a6 6 0 0 1 2 4.5V49a7 7 0 0 1-7 7h-8.5V43a3.5 3.5 0 0 0-3.5-3.5h-10A3.5 3.5 0 0 0 23.5 43v13H15a7 7 0 0 1-7-7z'],
  system: [R(10, 9, 44, 33, 6), 'M4 46h56v1a7 7 0 0 1-7 7H11a7 7 0 0 1-7-7z'],
  usb: ['M21 5h22a3 3 0 0 1 3 3v12H18V8a3 3 0 0 1 3-3z' + R(25, 10, 5, 5, 1) + R(34, 10, 5, 5, 1), 'M14 24h36v26a9 9 0 0 1-9 9H23a9 9 0 0 1-9-9z'],
  cd: [O(32, 32, 27) + O(32, 32, 14), O(32, 32, 10.5) + O(32, 32, 5)],
  // tools and things to do
  brush: [bar(54, 10, 34, 30, 10), 'M25 34.5C16.5 34.5 13.5 41 13.5 46.5 13.5 51.5 10 54.5 6 56 13 60.5 34 60 36 46.5 37 39.5 32 34.5 25 34.5z'], eraser: [spin(R(6, 20, 31, 24, 6), -45) + spin(R(41, 20, 15, 24, 6), -45), R(31, 53, 28, 5.5, 2.7)], lineTool: [bar(11, 53, 53, 11, 7.5)], rectTool: [R(7, 11, 50, 42, 9) + R(14.5, 18.5, 35, 27, 3)], ellipse: [O(32, 32, 26) + O(32, 32, 18.5)],
  bucket: [spin(R(12, 12, 33, 33, 6), 45, 28.5, 28.5) + 'M12 32.5H45L30.5 47a2.8 2.8 0 0 1-4 0z', 'M56 36C60 42.5 62 46 62 49.5A6 6 0 0 1 50 49.5C50 46 52 42.5 56 36z'],
  trash: [R(10, 11, 44, 7.5, 3.7), R(24, 5, 16, 9, 3.5), 'M14 23h36l-2.6 29.5a6.5 6.5 0 0 1-6.5 5.5H23.1a6.5 6.5 0 0 1-6.5-5.5z' + R(24.5, 30, 4.5, 20, 2.2) + R(35, 30, 4.5, 20, 2.2)],
  warn: ['M27.3 9.7a5.4 5.4 0 0 1 9.4 0L58.5 47a5.4 5.4 0 0 1-4.7 8H10.2a5.4 5.4 0 0 1-4.7-8z' + R(29.3, 21, 5.4, 17, 2.7) + O(32, 45.5, 3.2)], info: [O(32, 32, 26) + R(29.3, 28, 5.4, 18, 2.7) + O(32, 20, 3.4)],
  done: [O(32, 32, 26) + 'M18.6 32.8l3.7-3.7a1.4 1.4 0 0 1 2 0L29.5 34.3 40.7 23.1a1.4 1.4 0 0 1 2 0l3.7 3.7a1.4 1.4 0 0 1 0 2L30.5 44.7a1.4 1.4 0 0 1-2 0L18.6 34.8a1.4 1.4 0 0 1 0-2z'],
  clock: [O(32, 32, 26) + 'M29.3 18a2.7 2.7 0 0 1 5.4 0V30.7L43 35.6a2.7 2.7 0 0 1-2.7 4.7L30.7 34.7A2.7 2.7 0 0 1 29.3 32.3z'],
  globe: [O(32, 32, 26) + oval64(32, 32, 13.5, 26.2) + oval64(32, 32, 9.5, 21.8) + R(6.6, 29.8, 11.8, 4.4) + R(23, 29.8, 18, 4.4) + R(45.6, 29.8, 11.8, 4.4)],
  drive: ['M14.5 10h35a7 7 0 0 1 6.8 5.3L60 31H4l3.7-15.7A7 7 0 0 1 14.5 10z', 'M4 35h56v11a8 8 0 0 1-8 8H12a8 8 0 0 1-8-8z' + O(48.5, 44.5, 3.4)],
};
SIGN.folder = SIGN.files; SIGN.text = SIGN.editor; SIGN.image = SIGN.photos; SIGN.pack = SIGN.versions; SIGN.look = SIGN.paint; SIGN.wallpaper = SIGN.photos; SIGN.language = SIGN.globe; SIGN.computer = SIGN.system; SIGN.about = SIGN.gem;

const HUE = { // two shades for every program, light above
  files: [0x4aa8ff, 0x1673f0], editor: [0xffb640, 0xff8c1a], terminal: [0x5b6675, 0x252a32], rich: [0xff7468, 0xe23b37], paint: [0xc77dff, 0x8a3ffc], photos: [0x3fd3dc, 0x0fa0b8],
  tasks: [0x5bd978, 0x22ad4f], versions: [0x9a94ff, 0x6157ee], settings: [0xaeb6c0, 0x747e8a], log: [0xff8ac0, 0xe8488f], home: ['a', 'a'], system: [0x8c97a5, 0x67717e], usb: [0xffab4a, 0xf5871c], cd: [0xb58cff, 0x8a5cf0],
  folder: [0xffc545, 0xf5a51d], text: [0x93a0af, 0x6f7d8d], image: [0x3fd3dc, 0x0fa0b8], pack: [0xd29b63, 0xb27a42], gem: ['a', 'a'],
};

// Straight edges go to whole pixels, everything between them follows: what
// hinting does for letters. s: pixels a unit.
function snapped(all, s) {
  const axis = m => {
    const keys = []; for (const c of all) c.forEach((p, i) => { const q = c[(i + 1) % c.length]; if (Math.abs(p[m] - q[m]) < .01 && Math.abs(p[1 - m] - q[1 - m]) >= 3.5) keys.push(p[m]); });
    const K = [...new Set(keys.map(v => +v.toFixed(2)))].sort((a, b) => a - b), S = []; K.forEach((v, i) => { let r = Math.round(v * s); if (i && r <= S[i - 1] && (v - K[i - 1]) * s > .55) r = S[i - 1] + 1; S.push(r); });
    return v => { if (!K.length) return v * s; let i = K.findIndex(q => q >= v - .005); if (i < 0) return v * s + S.at(-1) - K.at(-1) * s; if (Math.abs(K[i] - v) < .01) return S[i]; if (!i) return v * s + S[0] - K[0] * s; return S[i - 1] + (S[i] - S[i - 1]) * (v - K[i - 1]) / (K[i] - K[i - 1]); };
  }, fx = axis(0), fy = axis(1);
  return all.map(c => c.map(([x, y]) => [fx(x), fy(y)]));
}
// layers into the box x, y, z; a: the colour of the system
Surface.prototype.art = function (layers, x, y, z, a) {
  const k = this.k, s = z * k / 64, all = layers.map(l => outline(l[0])), flat = snapped(all.flat(), s); let at = 0;
  layers.forEach(([, ink, op = 1], i) => {
    const pts = flat.slice(at, at += all[i].length).map(c => c.map(([u, v]) => [x + u / k, y + v / k])), ys = pts.flat().map(p => p[1]), hue = v => v === 'a' ? a : v; this.shape(pts, Array.isArray(ink) ? grad(Math.min(...ys), Math.max(...ys), hue(ink[0]), hue(ink[1])) : hue(ink), op);
  });
};
// a program's or a file's sign in its own colours; night: on a dark ground
Surface.prototype.icon = function (name, x, y, z, a, night) {
  this.layer(`icon ${name} ${z} ${a} ${!!night}`, x, y, z, z, s => { const h = night && name === 'terminal' ? [0xd3dae1, 0xa9b3be] : HUE[name] || HUE.settings; s.art(SIGN[name].map(d => [d, h[0] === 'a' ? 'a' : [mix(h[0], h[1], .55), h[1]]]), 0, 0, z, a); });
};
// one colour
Surface.prototype.sign = function (name, x, y, z, ink, op = 1) { this.layer(`sign ${name} ${z} ${ink} ${op}`, x, y, z, z, s => s.art(SIGN[name].map(d => [d, ink, op]), 0, 0, z, ink)); };
