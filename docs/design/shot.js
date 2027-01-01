// shot(scene, switches, prep): one desktop as a picture
const {run, png, zoom} = require('./env.js'), fs = require('fs'); run('clock = () => new Date(2026, 11, 23, 10, 42); Date.now = () => 1798022520000');
run("{ const f = Surface.prototype.fit; self.shortened = new Set(); Surface.prototype.fit = function (r, s, w) { const o = f.call(this, r, s, w); if (o !== s) shortened.add(s + ' > ' + o); return o; }; }");
const BASE = {lang: 'pl', dark: false, stone: 0, k: 2, paper: null}, P = run('Screen').prototype;
function shot(scene, o = {}, prep) { const g = {...BASE, ...o, set(v) { Object.assign(g, v); }}, d = new (run('Gem'))(g); d.scene(scene); if (prep) prep(d); const s = new (run('Surface'))(800, 600, g.k), u = {s, zones: [], hot: null, held: null, mouse: null, hit: P.hit, pick: P.pick}; d.draw(u); return {s, d, u}; }
module.exports = {shot, run, png, zoom, BASE};
if (require.main === module) { // shot.js OUT COLS SHRINK 'json list of [scene, switches, prep]'
  const [out, cols, f, list] = process.argv.slice(2), L = JSON.parse(list), n = +cols, q = +f, cw = 1600 / q, ch = 1200 / q, W = n * (cw + 8) + 8, H = Math.ceil(L.length / n) * (ch + 8) + 8, px = new Uint8Array(W * H * 4).fill(255);
  L.forEach(([scene, o, prep], i) => { const {s} = shot(scene, o, prep && new Function('k', prep)), z = 1600 / s.W, X = 8 + i % n * (cw + 8), Y = 8 + (i / n | 0) * (ch + 8); for (let y = 0; y < ch; y++) for (let x = 0; x < cw; x++) for (let c = 0; c < 3; c++) { let v = 0; for (let b = 0; b < q; b++) for (let a = 0; a < q; a++) v += s.data[(((y * q + b) / z | 0) * s.W + ((x * q + a) / z | 0)) * 4 + c]; px[((Y + y) * W + X + x) * 4 + c] = v / q / q; } }); fs.writeFileSync(out, png(W, H, px));
}
