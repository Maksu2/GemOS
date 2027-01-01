'use strict';
// The mock-up's drawing engine. It uses only what GemOS can do by itself: a
// buffer of pixels, spans of one colour, masks computed once and kept, and
// letters baked on the host. The browser draws none of it. Everything is
// measured in points; k says how many pixels a point has: 1 on the Toshiba,
// 2 on a Full HD screen.

const rgb = (r, g, b) => r << 16 | g << 8 | b;
const mix = (a, b, t) => rgb(Math.round((a >> 16) + ((b >> 16) - (a >> 16)) * t), Math.round((a >> 8 & 255) + ((b >> 8 & 255) - (a >> 8 & 255)) * t), Math.round((a & 255) + ((b & 255) - (a & 255)) * t));
const abgr = c => (0xff000000 | (c & 255) << 16 | c & 0xff00 | c >> 16 & 255) >>> 0;
const lum = c => { const f = v => (v /= 255) <= .04045 ? v / 12.92 : ((v + .055) / 1.055) ** 2.4; return .2126 * f(c >> 16) + .7152 * f(c >> 8 & 255) + .0722 * f(c & 255); };
const contrast = (a, b) => { const p = lum(a), q = lum(b); return (Math.max(p, q) + .05) / (Math.min(p, q) + .05); };
// an ink is a colour or a run of colours from y0 down to y1
const grad = (y0, y1, c0, c1) => ({y0, y1, c0, c1});
const inkAt = (ink, y) => typeof ink === 'number' ? ink : mix(ink.c0, ink.c1, Math.max(0, Math.min(1, (y - ink.y0) / (ink.y1 - ink.y0))));
// signed distance to a rounded box at 0,0: below zero inside
const boxDist = (x, y, w, h, r) => { const u = Math.abs(x - w / 2) - w / 2 + r, v = Math.abs(y - h / 2) - h / 2 + r; return Math.hypot(Math.max(u, 0), Math.max(v, 0)) + Math.min(Math.max(u, v), 0) - r; };

const MASKS = new Map(), LAYERS = new Map(), CUTS = new Map(), COVERS = new Map();
const ROLES = { // what each kind of text is set in: a typeface, points and weight
  small: 'hanken/12r', text: 'hanken/13r', strong: 'hanken/13s', title: 'hanken/15t', body: 'hanken/14r', head: 'hanken/20h', field: 'hanken/16r', big: 'hanken/30h', mono: 'mono/13r', log: 'mono/12r',
  doc: 'serif/14r', docb: 'serif/14b', doci: 'serif/14i', doch: 'book/26b',
};
// one cut of a typeface, unpacked when first used
function cut(role, k) {
  const [name, id] = (ROLES[role] || role).split('/'), key = `${name} ${id} ${k}`; let c = CUTS.get(key); if (c) return c;
  const face = FONTS[name], f = face.f[id][k], raw = atob(f.d); let at = 0; c = {cap: f.cap, x: f.x, size: parseInt(id) * k, kern: face.kern, g: {}};
  [...f.c].forEach((ch, n) => {
    const [adv, ...r] = f.g[n], cells = [];
    for (let i = 0; i < r.length; i += 4) { const [l, t, w, h] = r.slice(i, i + 4), row = w + 1 >> 1, cov = new Uint8Array(w * h); for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) cov[y * w + x] = raw.charCodeAt(at + y * row + (x >> 1)) >> (x & 1 ? 0 : 4) & 15; at += row * h; cells.push({l, t, w, h, cov}); }
    c.g[ch] = {adv: adv / 64, cells};
  });
  CUTS.set(key, c); return c;
}

class Surface {
  constructor(w, h, k = 1) {
    this.k = k; this.w = w; this.h = h; this.W = Math.round(w * k); this.H = Math.round(h * k);
    this.data = new Uint8ClampedArray(this.W * this.H * 4); this.px = new Uint32Array(this.data.buffer); this.clip = [0, 0, this.W, this.H]; this.stack = [];
  }
  // everything until pop() stays inside this box
  push(x, y, w, h) { const k = this.k, [a, b, c, d] = this.clip; this.stack.push(this.clip); this.clip = [Math.max(a, Math.round(x * k)), Math.max(b, Math.round(y * k)), Math.min(c, Math.round((x + w) * k)), Math.min(d, Math.round((y + h) * k))]; }
  pop() { this.clip = this.stack.pop(); }

  // -- in pixels
  blend(i, c, a) { const o = this.px[i], q = a * 256 | 0, m = 256 - q; this.px[i] = 0xff000000 | (o >>> 16 & 255) * m + (c & 255) * q >> 8 << 16 | (o >>> 8 & 255) * m + (c >> 8 & 255) * q >> 8 << 8 | (o & 255) * m + (c >> 16 & 255) * q >> 8; }
  dot(X, Y, c, a) { const k = this.clip; if (a > .003 && X >= k[0] && X < k[2] && Y >= k[1] && Y < k[3]) this.blend(Y * this.W + X, c, a > 1 ? 1 : a); }
  run(X, Y, n, c, a) { const k = this.clip, p = Math.max(X, k[0]), q = Math.min(X + n, k[2]); if (Y < k[1] || Y >= k[3] || p >= q) return; if (a >= 1) this.px.fill(abgr(c), Y * this.W + p, Y * this.W + q); else for (let i = p; i < q; i++) this.blend(Y * this.W + i, c, a); }
  away(X, Y, W, H) { const k = this.clip; return X >= k[2] || Y >= k[3] || X + W <= k[0] || Y + H <= k[1]; }

  // -- in points
  rect(x, y, w, h, ink, a = 1) { const k = this.k, X = Math.round(x * k), Y = Math.round(y * k), W = Math.round((x + w) * k) - X, B = Math.round((y + h) * k); for (let j = Math.max(Y, this.clip[1]); j < Math.min(B, this.clip[3]); j++) this.run(X, j, W, inkAt(ink, j / k), a); }
  round(x, y, w, h, r, ink, a = 1) {
    const k = this.k, X = Math.round(x * k), Y = Math.round(y * k), W = Math.round((x + w) * k) - X, H = Math.round((y + h) * k) - Y; if (this.away(X, Y, W, H)) return;
    const [tl, tr, br, bl] = (typeof r === 'number' ? [r, r, r, r] : r).map(v => Math.min(Math.round(v * k), W >> 1, H >> 1));
    for (let j = Math.max(0, this.clip[1] - Y); j < Math.min(H, this.clip[3] - Y); j++) {
      const c = inkAt(ink, (Y + j) / k), side = (up, dn) => j < up ? [up, up - j - .5] : j >= H - dn ? [dn, j - H + dn + .5] : [0, 0], [l, u] = side(tl, bl), [q, v] = side(tr, br);
      for (let i = 0; i < l; i++) this.dot(X + i, Y + j, c, Math.min(1, l + .5 - Math.hypot(l - i - .5, u)) * a);
      for (let i = 0; i < q; i++) this.dot(X + W - 1 - i, Y + j, c, Math.min(1, q + .5 - Math.hypot(q - i - .5, v)) * a);
      this.run(X + l, Y + j, W - l - q, c, a);
    }
  }
  // a line along the inside of a rounded box; t in points, one pixel if left out
  ring(x, y, w, h, r, ink, a = 1, t = 1 / this.k) {
    const k = this.k, X = Math.round(x * k), Y = Math.round(y * k), W = Math.round((x + w) * k) - X, H = Math.round((y + h) * k) - Y, R = Math.min(r * k, W / 2, H / 2), T = t * k, e = Math.ceil(Math.max(R, T)); if (this.away(X, Y, W, H)) return;
    for (let j = 0; j < H; j++) for (let i = 0; i < W; i++) {
      if (i >= e && i < W - e && j >= T && j < H - T) { i = W - e - 1; continue; } if (j >= e && j < H - e && i >= T && i < W - T) { i = Math.max(i, W - Math.ceil(T) - 1); continue; }
      const d = -boxDist(i + .5, j + .5, W, H, R); this.dot(X + i, Y + j, inkAt(ink, (Y + j) / k), Math.min(1, Math.max(0, d + .5), Math.max(0, T - d + .5)) * a);
    }
  }
  // soft, dy lower than the box that casts it; what the box covers is left out
  shadow(x, y, w, h, r, size, a, dy = 0, c = 0) {
    const k = this.k, X = Math.round(x * k), Y = Math.round(y * k), w1 = Math.round((x + w) * k) - X, h1 = Math.round((y + h) * k) - Y, z = Math.round(size * k), D = Math.round(dy * k), R = r * k, W = w1 + 2 * z, H = h1 + 2 * z; if (this.away(X - z, Y + D - z, W, H)) return;
    const key = `${w1},${h1},${R},${z},${D}`; let m = MASKS.get(key);
    if (!m) {
      MASKS.set(key, m = new Uint8Array(W * H)); const e = Math.ceil(R);
      for (let j = 0; j < H; j++) for (let i = 0; i < W; i++) {
        const px = i - z, py = j - z + D; if (py >= e && py < h1 - e && px >= 0 && px < w1) { i = z + w1 - 1; continue; }
        const d = boxDist(px + .5, j - z + .5, w1, h1, R); if (d < z) { const f = Math.min(1, (z - d) / (2 * z)); m[j * W + i] = f * f * (3 - 2 * f) * 255; }
      }
    }
    const q = this.clip, ox = X - z, oy = Y + D - z, g = a * 1.6 / 255;
    for (let j = Math.max(0, q[1] - oy); j < Math.min(H, q[3] - oy); j++) for (let i = Math.max(0, q[0] - ox), n = Math.min(W, q[2] - ox); i < n; i++) { const v = m[j * W + i]; if (v) this.blend((oy + j) * this.W + ox + i, c, Math.min(1, v * g)); }
  }
  // outlines as lists of points, even-odd, 12 lines a pixel, exact sideways
  shape(contours, ink, a = 1) {
    const k = this.k, C = contours.map(c => c.map(([x, y]) => [x * k, y * k])); let x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9; for (const c of C) for (const [x, y] of c) { x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y); }
    if (this.away(Math.floor(x0), Math.floor(y0), x1 - x0 + 2, y1 - y0 + 2)) return; x0 = Math.floor(x0); const n = Math.ceil(x1) - x0 + 1, cov = new Float32Array(n + 1), S = 12;
    for (let j = Math.max(Math.floor(y0), this.clip[1]); j < Math.min(Math.ceil(y1), this.clip[3]); j++) {
      cov.fill(0);
      for (let q = 0; q < S; q++) {
        const yc = j + (q + .5) / S, xs = []; for (const c of C) for (let i = 0; i < c.length; i++) { const [ax, ay] = c[i], [bx, by] = c[(i + 1) % c.length]; if (ay <= yc !== by <= yc) xs.push(ax + (yc - ay) * (bx - ax) / (by - ay) - x0); }
        xs.sort((p, r) => p - r);
        for (let i = 0; i + 1 < xs.length; i += 2) { const l = xs[i], r = xs[i + 1], p = Math.floor(l), e = Math.floor(r); if (p === e) cov[p] += (r - l) / S; else { cov[p] += (p + 1 - l) / S; for (let m = p + 1; m < e; m++) cov[m] += 1 / S; cov[e] += (r - e) / S; } }
      }
      const c = inkAt(ink, (j + .5) / k); for (let i = 0; i < n; i++) if (cov[i] > .004) this.dot(x0 + i, j, c, Math.min(1, cov[i]) * a);
    }
  }
  // lines with round ends and joints; t in points
  stroke(paths, t, ink, a = 1) {
    const k = this.k, T = t * k, segs = []; let x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (const p of paths) for (let i = 0; i < Math.max(1, p.length - 1); i++) { const s = [...p[i], ...(p[i + 1] || p[i])].map(v => v * k); segs.push(s); x0 = Math.min(x0, s[0], s[2]); x1 = Math.max(x1, s[0], s[2]); y0 = Math.min(y0, s[1], s[3]); y1 = Math.max(y1, s[1], s[3]); }
    if (this.away(Math.floor(x0 - T), Math.floor(y0 - T), x1 - x0 + 2 * T + 2, y1 - y0 + 2 * T + 2)) return;
    const q = this.clip; for (let j = Math.max(q[1], Math.floor(y0 - T)); j <= Math.min(q[3] - 1, y1 + T); j++) for (let i = Math.max(q[0], Math.floor(x0 - T)); i <= Math.min(q[2] - 1, x1 + T); i++) {
      let d = 1e9; for (const [ax, ay, bx, by] of segs) { const px = i + .5 - ax, py = j + .5 - ay, vx = bx - ax, vy = by - ay, l = vx * vx + vy * vy, u = l ? Math.max(0, Math.min(1, (px * vx + py * vy) / l)) : 0; d = Math.min(d, Math.hypot(px - u * vx, py - u * vy)); }
      this.dot(i, j, inkAt(ink, (j + .5) / k), Math.min(1, T / 2 + .5 - d) * a);
    }
  }
  circle(cx, cy, r, ink, a = 1) { const k = this.k, X = cx * k, Y = cy * k, R = r * k; if (this.away(Math.floor(X - R), Math.floor(Y - R), 2 * R + 2, 2 * R + 2)) return; for (let j = Math.floor(Y - R); j <= Y + R; j++) for (let i = Math.floor(X - R); i <= X + R; i++) this.dot(i, j, inkAt(ink, (j + .5) / k), Math.min(1, R + .5 - Math.hypot(i + .5 - X, j + .5 - Y)) * a); }

  // the ground: one run of colours, the steps between them scattered
  ground(top, bot) {
    const key = `ground ${top} ${bot} ${this.k}`; let m = MASKS.get(key);
    if (!m) { MASKS.set(key, m = new Uint32Array(this.W * this.H)); const B = [0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5]; for (let j = 0; j < this.H; j++) { const t = j / this.H, v = [16, 8, 0].map(n => (top >> n & 255) + ((bot >> n & 255) - (top >> n & 255)) * t); for (let i = 0; i < 4; i++) { const e = (B[(j & 3) * 4 + i] + .5) / 16, c = abgr(rgb(...v.map(x => Math.min(255, Math.floor(x + e))))); for (let x = i; x < this.W; x += 4) m[j * this.W + x] = c; } } }
    const [a, b, c, d] = this.clip; for (let j = b; j < d; j++) this.px.set(m.subarray(j * this.W + a, j * this.W + c), j * this.W + a);
  }

  // -- letters
  widthOf(role, s) { const f = cut(role, this.k); let w = 0, last = ''; for (const c of s) { const g = f.g[c] || f.g['?']; w += g.adv + (f.kern[last + c] || 0) * f.size / 1000; last = c; } return w / this.k; }
  // y is the baseline; returns where the next letter would go
  text(role, x, y, s, ink, a = 1) {
    const f = cut(role, this.k), [cx, cy, dx, dy] = this.clip, v = abgr(ink), Y = Math.round(y * this.k); let X = x * this.k, last = '';
    for (const c of s) {
      const g = f.g[c] || f.g['?'], n = g.cells.length; X += (f.kern[last + c] || 0) * f.size / 1000; last = c; const q = Math.floor(X * n + .5), b = g.cells[q % n], ox = Math.floor(q / n) + b.l; X += g.adv;
      if (ox < dx && ox + b.w > cx) for (let j = 0, i = 0; j < b.h; j++) { const Q = Y - b.t + j; if (Q < cy || Q >= dy) { i += b.w; continue; } for (let m = 0; m < b.w; m++, i++) { const t = b.cov[i], P = ox + m; if (t && P >= cx && P < dx) if (t === 15 && a === 1) this.px[Q * this.W + P] = v; else this.blend(Q * this.W + P, ink, t / 15 * a); } }
    }
    return X / this.k;
  }
  fit(role, s, w) { if (this.widthOf(role, s) <= w) return s; while (s && this.widthOf(role, s + '…') > w) s = s.slice(0, -1); return s.replace(/[ .,]+$/, '') + '…'; }
  base(role, y, h) { return Math.round((y + h / 2) * this.k + cut(role, this.k).cap / 2) / this.k; } // centres capitals in a box
  label(role, x, y, w, h, s, ink, align = 0, a = 1) { s = this.fit(role, s, w); return this.text(role, x + (w - this.widthOf(role, s)) * align, this.base(role, y, h), s, ink, a); } // align 0 left, .5 middle, 1 right

  // a picture, scaled to the box by averaging, its corners rounded
  picture(src, x, y, w, h, r = 0) {
    this.layer(`p${src.id} ${w} ${h} ${r}`, x, y, w, h, s => {
      const W = s.W, H = s.H, q = Math.min(src.W / W, src.H / H), ox = (src.W - W * q) / 2, oy = (src.H - H * q) / 2, n = Math.max(1, Math.ceil(q)), R = r * s.k;
      for (let j = 0; j < H; j++) for (let i = 0; i < W; i++) { let u = 0, v = 0, b = 0, c = 0; for (let m = 0; m < n; m++) for (let p = 0; p < n; p++) { const o = src.px[Math.min(src.H - 1, oy + (j + m / n) * q | 0) * src.W + Math.min(src.W - 1, ox + (i + p / n) * q | 0)]; u += o & 255; v += o >> 8 & 255; b += o >> 16 & 255; c++; } s.dot(i, j, rgb(Math.round(u / c), Math.round(v / c), Math.round(b / c)), R ? Math.min(1, .5 - boxDist(i + .5, j + .5, W, H, R)) : 1); }
    });
  }
  // a picture point for point; two pixels a point are averaged where the screen has one
  blit(src, x, y) {
    const k = this.k, X = Math.round(x * k), Y = Math.round(y * k), W = Math.round(src.w * k), H = Math.round(src.h * k), q = this.clip, a = Math.max(0, q[0] - X), b = Math.min(W, q[2] - X), n = src.k / k; if (a >= b) return;
    for (let j = Math.max(0, q[1] - Y); j < Math.min(H, q[3] - Y); j++) if (n === 1) this.px.set(src.px.subarray(j * src.W + a, j * src.W + b), (Y + j) * this.W + X + a); else for (let i = a; i < b; i++) { const o = j * n * src.W + i * n, p = [src.px[o], src.px[o + 1], src.px[o + src.W], src.px[o + src.W + 1]], m = v => p.reduce((t, c) => t + (c >>> v & 255), 0) + 2 >> 2; this.px[(Y + j) * this.W + X + i] = 0xff000000 | m(16) << 16 | m(8) << 8 | m(0); }
  }
  // a picture as large as the screen, computed once
  cover(src) {
    const key = `${src.id} ${this.k}`; let m = COVERS.get(key); if (!m) { COVERS.set(key, m = new Surface(this.w, this.h, this.k)); const q = Math.min(src.W / m.W, src.H / m.H), ox = (src.W - m.W * q) / 2, oy = (src.H - m.H * q) / 2; for (let j = 0; j < m.H; j++) { const v = Math.min(src.H - 1.001, oy + j * q), b = v | 0, f = v - b; for (let i = 0; i < m.W; i++) { const u = Math.min(src.W - 1.001, ox + i * q), a = u | 0, g = u - a, o = b * src.W + a, p = [src.px[o], src.px[o + 1], src.px[o + src.W], src.px[o + src.W + 1]], w = [(1 - g) * (1 - f), g * (1 - f), (1 - g) * f, g * f], z = n => Math.round(p.reduce((t, c, e) => t + (c >>> n & 255) * w[e], 0)); m.px[j * m.W + i] = 0xff000000 | z(16) << 16 | z(8) << 8 | z(0); } } }
    const [a, b, c, d] = this.clip; for (let j = b; j < d; j++) this.px.set(m.px.subarray(j * this.W + a, j * this.W + c), j * this.W + a);
  }
  // values 0..1 from left to right as a line over a wash
  plot(x, y, w, h, v, ink, wash = .12, t = 1.6) {
    const k = this.k, X = Math.round(x * k), W = Math.round(w * k), top = y * k, H = h * k, T = t * k / 2, at = i => { const p = i / (W - 1) * (v.length - 1), n = Math.min(v.length - 2, p | 0); return top + H - (v[n] + (v[n + 1] - v[n]) * (p - n)) * H; };
    for (let i = Math.max(0, this.clip[0] - X); i < Math.min(W, this.clip[2] - X); i++) { const c = at(i), m = (at(Math.min(W - 1, i + 1)) - at(Math.max(0, i - 1))) / 2, e = T * Math.sqrt(1 + m * m), a = c - e, b = c + e; for (let j = Math.floor(a); j < top + H; j++) { const q = Math.max(0, Math.min(b, j + 1) - Math.max(a, j)); if (j + 1 > b) this.dot(X + i, j, ink, wash * Math.min(1, j + 1 - b)); if (q) this.dot(X + i, j, ink, Math.min(1, q)); } }
  }
  // A thing drawn once and kept: fn paints it at 0,0 on black and on white, and
  // the difference tells how much of the ground shows through.
  layer(key, x, y, w, h, fn) {
    const k = this.k, X = Math.round(x * k), Y = Math.round(y * k), W = Math.ceil(w * k), H = Math.ceil(h * k); if (this.away(X, Y, W, H)) return; key += ' ' + k; let m = LAYERS.get(key);
    if (!m) {
      const a = new Surface(W / k, H / k, k), b = new Surface(W / k, H / k, k); a.px.fill(0xff000000); b.px.fill(0xffffffff); fn(a); fn(b); m = {c: new Uint32Array(W * H), a: new Float32Array(W * H)}; LAYERS.set(key, m);
      for (let i = 0; i < W * H; i++) { const p = a.px[i], q = b.px[i], t = 255 - Math.max((q & 255) - (p & 255), (q >> 8 & 255) - (p >> 8 & 255), (q >> 16 & 255) - (p >> 16 & 255)), f = v => t ? Math.min(255, Math.round(v * 255 / t)) : 0; m.a[i] = t / 255; m.c[i] = rgb(f(p & 255), f(p >> 8 & 255), f(p >> 16 & 255)); }
    }
    const q = this.clip; for (let j = Math.max(0, q[1] - Y); j < Math.min(H, q[3] - Y); j++) for (let i = Math.max(0, q[0] - X), n = Math.min(W, q[2] - X); i < n; i++) { const t = m.a[j * W + i]; if (t > .996) this.px[(Y + j) * this.W + X + i] = abgr(m.c[j * W + i]); else if (t > .004) this.blend((Y + j) * this.W + X + i, m.c[j * W + i], t); }
  }
}

// One desktop: its buffer, its canvas and what can be clicked in it. Drawing is
// immediate: every frame runs the desk again, which calls hit() for every
// control from the back to the front; the last one under the pointer wins.
class Screen {
  constructor(canvas, desk) {
    this.canvas = canvas; this.desk = desk; this.ctx = canvas.getContext('2d', {alpha: false}); this.zones = []; this.hot = this.held = this.mouse = null; this.last = {id: null, t: 0}; canvas.screen = this;
    const at = e => { const r = canvas.getBoundingClientRect(); return canvas.dataset.turned ? [(e.clientY - r.top) * 800 / r.height, (r.right - e.clientX) * 600 / r.width] : [(e.clientX - r.left) * 800 / r.width, (e.clientY - r.top) * 600 / r.height]; }, on = (t, f) => canvas.addEventListener(t, f);
    on('pointermove', e => { this.touch = e.pointerType !== 'mouse'; this.mouse = at(e); const go = this.held && this.held.drag && !this.touch; if (go) this.held.drag(this.mouse[0] - this.from[0], this.mouse[1] - this.from[1], this.mouse); this.redraw(go); });
    on('pointerdown', e => {
      if (e.button || e.ctrlKey) return; canvas.dataset.by = 'pointer'; this.touch = e.pointerType !== 'mouse'; this.mouse = this.from = at(e); this.pick(); this.held = this.hot; canvas.focus({preventScroll: true});
      const act = this.held && this.held.down; if (this.held && this.held.drag && !this.touch) canvas.setPointerCapture(e.pointerId); if (act) this.held.down(this.mouse); this.redraw(!!act);
    });
    on('pointerup', e => {
      this.mouse = at(e); this.pick(); const z = this.held; this.held = null; if (z && z.up) z.up(this.mouse);
      if (z && this.hot && z.id === this.hot.id) { const twice = this.last.id === z.id && e.timeStamp - this.last.t < 450; this.last = {id: twice ? null : z.id, t: e.timeStamp}; if (twice && z.dbl) z.dbl(); else if (z.click) z.click(this.mouse); }
      if (this.touch) this.mouse = null; this.redraw(true);
    });
    on('pointercancel', () => { this.held = this.mouse = null; this.redraw(); }); on('pointerleave', () => { if (!this.held) { this.mouse = null; this.redraw(); } }); on('blur', () => delete canvas.dataset.by);
    on('contextmenu', e => { e.preventDefault(); this.mouse = at(e); this.pick(); if (this.hot && this.hot.menu) { this.hot.menu(this.mouse); this.redraw(true); } });
    on('keydown', e => { if (e.metaKey || e.ctrlKey || e.altKey || e.key === 'Tab') return; if (this.desk.key(e.key)) { e.preventDefault(); this.redraw(true); } });
  }
  // the density: how many pixels a point has
  dense(k) { if (this.s && this.s.k === k) return; this.s = new Surface(800, 600, k); this.canvas.width = 800 * k; this.canvas.height = 600 * k; this.image = new ImageData(this.s.data, 800 * k, 600 * k); this.clean = null; }
  pick() { this.hot = null; if (this.mouse) { const [x, y] = this.mouse; this.hot = this.zones.findLast(z => x >= z.x && x < z.x + z.w && y >= z.y && y < z.y + z.h) || null; } }
  // returns 2 while pressed, 1 under the pointer, 0 otherwise
  hit(id, x, y, w, h, on = {}) { this.zones.push({id, x, y, w, h, ...on}); const hot = this.hot && this.hot.id === id; return this.held ? this.held.id === id && hot ? 2 : 0 : hot && !this.touch ? 1 : 0; }
  // what a control paints when the pointer comes or goes
  mark(z) { if (z) { const p = 4, d = this.damage; this.damage = d ? [Math.min(d[0], z.x - p), Math.min(d[1], z.y - p), Math.max(d[2], z.x + z.w + p), Math.max(d[3], z.y + z.h + p)] : [z.x - p, z.y - p, z.x + z.w + p, z.y + z.h + p]; } }
  paint(d = [0, 0, 800, 600]) { const s = this.s; if (this.clean) s.px.set(this.clean); s.push(d[0], d[1], d[2] - d[0], d[3] - d[1]); this.zones = []; this.desk.draw(this); s.pop(); (this.clean ||= new Uint32Array(s.px.length)).set(s.px); }
  show() { this.s.px.set(this.clean); if (this.mouse && !this.touch) this.desk.cursor(this.s, this.mouse[0], this.mouse[1]); this.ctx.putImageData(this.image, 0, 0); if (this.after) this.after(); }
  // full: something changed. Otherwise only the pointer moved, and at most the
  // control it left and the one it reached are drawn again.
  redraw(full) {
    this.full ||= full; if (this.queued) return; this.queued = true;
    requestAnimationFrame(() => {
      this.queued = false; const was = this.hot, st = this.lastHeld; this.pick(); const moved = (a, b) => (a && a.id) !== (b && b.id);
      if (this.full || !this.clean) { this.full = false; this.paint(); const h = this.hot; this.pick(); if (moved(h, this.hot)) { this.damage = null; this.mark(h); this.mark(this.hot); this.paint(this.damage); } }
      else if (moved(was, this.hot) || st !== this.held) { this.damage = null; for (const z of [was, this.hot, st, this.held]) this.mark(z); if (this.damage) this.paint(this.damage); }
      this.lastHeld = this.held; this.show();
    });
  }
}
