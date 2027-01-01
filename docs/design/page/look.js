'use strict';
// How GemOS 2.0 looks: white sheets on one deep colour. Here are the colours,
// the sizes and the controls; every program is put together from them.

const STONES = [ // the desktop above and below, the colour of the system, its light for the dark mode
  {pl: 'Szmaragd', en: 'Emerald', top: 0x0f7c61, bot: 0x064a3a, tint: 0x0b7a5e, light: 0x5dd3aa}, {pl: 'Szafir', en: 'Sapphire', top: 0x2c5fd4, bot: 0x14357f, tint: 0x2558cf, light: 0x8fb2ff},
  {pl: 'Rubin', en: 'Ruby', top: 0xb82753, bot: 0x6d0f2f, tint: 0xbd2450, light: 0xff9cb4}, {pl: 'Ametyst', en: 'Amethyst', top: 0x7146bd, bot: 0x3f2176, tint: 0x6d3fc0, light: 0xc5a8ff},
  {pl: 'Bursztyn', en: 'Amber', top: 0xbd7010, bot: 0x7a3f05, tint: 0x9c5606, light: 0xffc46e}, {pl: 'Onyks', en: 'Onyx', top: 0x414859, bot: 0x1c202a, tint: 0x414a5e, light: 0xb7bfd2},
];
const SIZE = {bar: 40, row: 32, side: 138, place: 31, file: 20, sign: 17, dock: 38, pace: 22, head: 34, field: 48, find: 40, app: 26, tip: 28, ctl: 28};
const ROUND = {win: 12, ctl: 7, dock: 16, pop: 14};
const LINES = { // small buttons, on a 24-unit grid
  close: [[[6.5, 6.5], [17.5, 17.5]], [[17.5, 6.5], [6.5, 17.5]]], min: [[[6, 12], [18, 12]]], max: [outline(R(6.5, 6.5, 11, 11, 2.5))[0].concat([[9, 6.5]])], plus: [[[12, 5], [12, 19]], [[5, 12], [19, 12]]], back: [[[14.5, 5.5], [8, 12], [14.5, 18.5]]], next: [[[9.5, 5.5], [16, 12], [9.5, 18.5]]], down: [[[7, 9.8], [12, 14.8], [17, 9.8]]], check: [[[5, 12.6], [9.9, 17.4], [19, 7.2]]],
  search: [outline(O(10.5, 10.5, 6.3))[0], [[15.2, 15.2], [20, 20]]], power: [[[12, 3.5], [12, 11]], outline('M7.2 6.6A8 8 0 1 0 16.8 6.6')[0]], restart: [outline('M19.2 9.5A8 8 0 1 0 20 12')[0], [[19.8, 4.5], [19.6, 9.6], [14.6, 9.4]]], undo: [[[8.6, 5], [4.2, 9.4], [8.6, 13.8]], outline('M4.4 9.4H14.6A4.9 4.9 0 0 1 14.6 19.2H9')[0]], redo: [[[15.4, 5], [19.8, 9.4], [15.4, 13.8]], outline('M19.6 9.4H9.4A4.9 4.9 0 0 0 9.4 19.2H15')[0]], fit: [[[4.5, 9.5], [4.5, 4.5], [9.5, 4.5]], [[14.5, 4.5], [19.5, 4.5], [19.5, 9.5]], [[19.5, 14.5], [19.5, 19.5], [14.5, 19.5]], [[9.5, 19.5], [4.5, 19.5], [4.5, 14.5]]],
};
const RED = 0xcf3f3f;

class Look extends Desk {
  constructor(g) { super(g); this.m = SIZE; this.r = ROUND; this.tint(); }
  palette(dark) {
    const q = STONES[this.g.stone], body = dark ? mix(0x1c1f20, q.bot, .12) : 0xffffff;
    return dark
      ? {dark, body, side: mix(0x25292a, q.bot, .14), ink: 0xf2f5f4, dim: 0xb2bcb8, line: 0xffffff, la: .11, hover: .07, pick: mix(body, q.tint, .50), accent: q.light, fill: mix(q.tint, 0xffffff, .04), field: mix(0x15181a, q.bot, .10), knob: 0xe9eeec, red: 0xff8d86, top: mix(q.bot, 0, .30), bot: mix(q.bot, 0, .66), shade: 0}
      : {dark, body, side: mix(0xf5f6f6, q.tint, .03), ink: mix(0x15191b, q.bot, .20), dim: mix(0x5c6568, q.bot, .12), line: mix(0x0c1412, q.bot, .3), la: .12, hover: .055, pick: mix(0xffffff, q.tint, .135), accent: q.tint, fill: q.tint, field: 0xffffff, knob: 0xffffff, red: 0xb92f2f, top: q.top, bot: q.bot, shade: mix(q.bot, 0, .72)};
  }
  tint() { const key = `${this.g.stone}${this.g.dark}`; if (this.is === key) return; this.is = key; this.c = this.palette(this.g.dark); const n = this.palette(true), q = STONES[this.g.stone]; this.night = {...n, body: mix(0x0a1210, q.bot, .30), field: mix(0x0a1210, q.bot, .30)}; }

  // -- small parts
  wide(s, word, pad = 26) { return Math.ceil(s.widthOf('strong', word)) + pad; }
  glyph(s, name, x, y, z, ink, t = 1.7, a = 1) { const k = z / 24; s.layer(`l ${name} ${z} ${ink} ${t} ${a}`, x, y, z, z, o => o.stroke(LINES[name].map(p => p.map(([u, v]) => [u * k, v * k])), t, ink, a)); }
  // a small round button: a line drawing or a sign
  tool(u, id, name, x, y, z, on, {quiet, lit, force} = {}) {
    const s = u.s, c = this.c, st = force ?? (on ? u.hit(id, x, y, z, z, on) : 0), red = name === 'close' && st, solid = !LINES[name], r = solid ? this.r.ctl : z / 2; if (lit) s.round(x, y, z, z, r, c.pick); else if (st) s.round(x, y, z, z, r, red ? 0xdf4545 : c.line, red ? 1 : c.hover * (st + 1));
    const ink = red ? 0xffffff : lit ? c.accent : on && (st || !quiet) ? c.ink : c.dim; if (solid) { const g = Math.round(z * .58); s.sign(name, x + (z - g) / 2, y + (z - g) / 2, g, ink, on ? 1 : .4); } else { const g = z * .64; this.glyph(s, name, x + (z - g) / 2, y + (z - g) / 2, g, ink, 1.6, on ? 1 : .4); }
  }
  spot(s, x, y, w, h, st, lit) { const c = this.c; if (lit) s.round(x, y, w, h, this.r.ctl, c.pick); else if (st) s.round(x, y, w, h, this.r.ctl, c.line, c.hover * st); }
  icon(s, name, x, y, z) { s.icon(name, x, y, z, this.c.accent, this.c.dark); }
  hush(s, x, y, w, h, r = 9) { s.round(x, y, w, h, r, this.c.side); } // a quiet ground for lists and pictures
  rule(s, x, y, w) { s.rect(x, y, w, 1 / s.k, this.c.line, this.c.la + .02); }

  // -- controls. force shows one in a state it is not in, for the sheet
  // kind: main, plain, danger (asks before it hurts), red (hurts)
  btn(u, id, word, x, y, w, {kind = 'plain', h = 28, act, off, force, focus} = {}) {
    const s = u.s, c = this.c, r = this.r.ctl, st = off ? 0 : force ?? u.hit(id, x, y, w, h, {click: act}), solid = {main: c.fill, red: RED}[kind], a = off ? .4 : 1; if (focus) s.ring(x - 3, y - 3, w + 6, h + 6, r + 3, c.accent, .6, 2);
    if (solid !== undefined) s.round(x, y, w, h, r, mix(solid, 0, st * .09), a); else s.round(x, y, w, h, r, c.line, c.hover * (1.3 + st * 1.1) * (off ? .6 : 1)); s.label('strong', x, y, w, h, word, solid !== undefined ? 0xffffff : kind === 'danger' ? c.red : c.ink, .5, off && solid === undefined ? .45 : 1);
  }
  // buttons from the right edge leftwards: [id, word, options]
  row(u, right, y, list) { for (const [id, word, o] of list) { const w = Math.max(64, this.wide(u.s, word)); right -= w; this.btn(u, id, word, right, y, w, o); right -= 8; } return right; }
  field(u, id, x, y, w, text, {h = 30, focus, fresh, tail = '', hint = '', sign, bad, off, act, force} = {}) {
    const s = u.s, c = this.c, r = this.r.ctl, st = off ? 0 : force ?? u.hit(id, x, y, w, h, {click: act || (() => {})}); s.round(x, y, w, h, r, off ? c.side : c.field); if (bad || focus) s.ring(x, y, w, h, r, bad ? RED : c.accent, 1, 2); else s.ring(x, y, w, h, r, c.line, st ? .32 : .2, 1); let X = x + 10; if (sign) { this.glyph(s, sign, x + 8, y + (h - 16) / 2, 16, c.dim, 1.6); X += 19; }
    const W = s.widthOf('text', text); if (focus && fresh && text) s.round(X - 2, y + 5, W + 4, h - 10, 3, c.pick); const e = s.label('text', X, y, w - (X - x) - 8, h, text || hint, text && !off ? c.ink : c.dim); if (tail) s.label('text', e, y, 60, h, tail, c.dim); if (focus && !(fresh && text)) s.round((text ? e : X) + .5, y + h / 2 - 8, 1.5, 16, .7, c.accent);
  }
  seg(u, id, items, x, y, w, sel, pick, {h = 28, force, off} = {}) {
    const s = u.s, c = this.c, n = items.length, r = this.r.ctl; s.round(x, y, w, h, r, c.line, c.hover * 1.3); items.forEach((word, i) => { const X = x + 2 + i * (w - 4) / n, W = (w - 4) / n, st = off ? 0 : force ? force[i] || 0 : u.hit(id + i, X, y, W, h, {click: () => pick(i)}); if (i === sel) { s.shadow(X, y + 2, W, h - 4, r - 2, 3, .16, 1); s.round(X, y + 2, W, h - 4, r - 2, c.dark ? mix(c.side, 0xffffff, .14) : 0xffffff); } s.label(i === sel ? 'strong' : 'text', X, y, W, h, word, i === sel || st ? c.ink : c.dim, .5, off ? .5 : 1); });
  }
  tick(u, id, word, x, y, on, act, {force, off, focus, round} = {}) { // a box or, round, one of several
    const s = u.s, c = this.c, r = round ? 8 : 4.5, st = off ? 0 : force ?? u.hit(id, x - 4, y - 5, 28 + s.widthOf('text', word), 26, {click: act}), a = off ? .4 : 1; if (focus) s.ring(x - 3, y - 3, 22, 22, r + 3, c.accent, .6, 2); if (on) { s.round(x, y, 16, 16, r, mix(c.fill, 0, st * .09), a); if (round) s.circle(x + 8, y + 8, 3, 0xffffff); else this.glyph(s, 'check', x + 1, y + 1, 14, 0xffffff, 1.9); } else { s.round(x, y, 16, 16, r, c.field); s.ring(x, y, 16, 16, r, c.line, st ? .5 : .32, 1); }
    s.label('text', x + 25, y - 5, 220, 26, word, c.ink, 0, off ? .45 : 1);
  }
  flip(u, id, x, y, on, act, {force, off, focus} = {}) { const s = u.s, c = this.c, st = off ? 0 : force ?? u.hit(id, x, y, 34, 20, {click: act}), a = off ? .4 : 1; if (focus) s.ring(x - 3, y - 3, 40, 26, 13, c.accent, .6, 2); s.round(x, y, 34, 20, 10, on ? mix(c.fill, 0, st * .09) : c.line, on ? a : (c.dark ? .24 : .2 + st * .05) * a); s.circle(x + (on ? 24 : 10), y + 10, 7.5, 0xffffff); }
  slide(u, id, x, y, w, v, set, {force, off, focus} = {}) { const s = u.s, c = this.c, on = m => set(Math.max(0, Math.min(1, (m[0] - x) / w))), st = off ? 0 : force ?? u.hit(id, x - 8, y - 4, w + 16, 24, {down: on, drag: (dx, dy, m) => on(m)}), X = x + w * v, a = off ? .4 : 1; s.round(x, y + 6, w, 4, 2, c.line, .16 * a); s.round(x, y + 6, w * v, 4, 2, c.fill, a); if (focus) s.ring(X - 11, y - 3, 22, 22, 11, c.accent, .6, 2); s.shadow(X - 8, y, 16, 16, 8, 4, .22, 1); s.circle(X, y + 8, 7.5 + (st ? .6 : 0), c.knob); s.ring(X - 8, y, 16, 16, 8, c.line, .2); }
  going(s, x, y, w, v, ink = this.c.fill) { s.round(x, y, w, 6, 3, this.c.line, .12); if (v > 0) s.round(x, y, Math.max(6, w * v), 6, 3, ink); }
  pull(u, id, word, x, y, w, items, {h = 28, force, role = 'text'} = {}) { const s = u.s, c = this.c, st = force ?? u.hit(id, x, y, w, h, {click: () => this.menu = {id, x, y: y + h + 4, w: Math.max(w, 110), items}}), open = this.menu && this.menu.id === id; s.round(x, y, w, h, this.r.ctl, c.line, c.hover * (1.3 + (open ? 2 : st) * 1.1)); s.label(role, x + 10, y, w - 32, h, word, c.ink); this.glyph(s, 'down', x + w - 22, y + (h - 16) / 2, 16, c.dim, 1.8); }

  // -- windows
  frame(u, id, on, {title, dirty, body} = {}) { // returns where its buttons begin
    const s = u.s, c = this.c, r = this.r.win, {x, y, w, h, full} = this.win[id], H = this.m.bar; if (!full) s.shadow(x, y, w, h, r, on ? 32 : 18, on ? .30 : .19, on ? 12 : 5, this.palette(false).shade);
    u.hit(id, x, y, w, h, {down: () => { this.menu = null; this.start = false; this.named(); this.raise(id); }}); s.round(x, y, w, h, full ? 0 : r, body ?? c.body); u.hit(id + '.grip', x, y, w, H, this.grip(id));
    if (title) { const e = s.label('strong', x + 20, y, w - 260, H, title, c.dim); if (dirty) s.circle(e + 9, y + H / 2, 3, c.accent); } return x + w - 3 * 27 - 9;
  }
  caps(u, id) { const {x, y, w, h, full} = this.win[id], z = 26; let X = x + w - 10 - z; for (const [n, act] of this.buttons(id)) { this.tool(u, id + n, n, X, y + (this.m.bar - z) / 2, z, {click: act}, {quiet: true}); X -= z + 1; } if (!full) u.s.ring(x, y, w, h, this.r.win, this.c.line, this.c.la); }
  veil(u, id) { const {x, y, w, h, full} = this.win[id]; u.hit('veil', x, y, w, h, {}); u.s.round(x, y, w, h, full ? 0 : this.r.win, this.palette(false).shade, this.c.dark ? .5 : .20); }
  sheet(u, id, w, h) { // a question over a window: where it stands
    this.veil(u, id); const W = this.win[id], x = Math.round(Math.max(12, Math.min(788 - w, W.x + (W.w - w) / 2))), y = Math.round(Math.max(8, Math.min(530 - h, W.y + (W.h - h) / 2))), s = u.s, c = this.c; s.shadow(x, y, w, h, this.r.pop, 40, .40, 16, this.palette(false).shade); u.hit('sheet', x, y, w, h, {}); s.round(x, y, w, h, this.r.pop, c.body); s.ring(x, y, w, h, this.r.pop, c.line, c.la); return [x, y];
  }
  hang(u) { // the open menu; an item is [word, keys, action, chosen, typeface]
    const M = this.menu, s = u.s, c = this.c, H = this.m.tip; if (!M) return; const tick = M.items.some(i => i && i[3] !== undefined) ? 20 : 0, w = Math.max(M.w || 0, ...M.items.map(i => i ? s.widthOf(i[4] || 'text', this.t(i[0])) + (i[1] ? s.widthOf('small', i[1]) + 34 : 0) + 36 + tick : 0)), h = M.items.reduce((a, i) => a + (i ? H : 11), 12), x = Math.min(M.x, 794 - w), y = M.y + h > 594 ? Math.max(4, M.y - h) : M.y, r = this.r.win; let Y = y + 6;
    u.hit('away', 0, 0, 800, 600, {down: () => this.menu = null, menu: () => this.menu = null}); u.hit('menu', x, y, w, h, {}); s.shadow(x, y, w, h, r, 22, .34, 8, this.palette(false).shade); s.round(x, y, w, h, r, c.body); s.ring(x, y, w, h, r, c.line, c.la + .04);
    M.items.forEach((i, n) => { if (!i) { this.rule(s, x + 14, Y + 5, w - 28); Y += 11; return; } const st = u.hit('m' + n, x + 5, Y, w - 10, H, {click: () => { this.menu = null; if (i[2]) i[2](); }}); this.spot(s, x + 5, Y, w - 10, H, st && 1.4); if (i[3]) this.glyph(s, 'check', x + 12, Y + (H - 15) / 2, 15, c.accent, 2); s.label(i[4] || 'text', x + 17 + tick, Y, w, H, this.t(i[0]), i[0] === 'del' ? c.red : c.ink); if (i[1]) s.label('small', x, Y, w - 17, H, i[1], c.dim, 1); Y += H; });
  }
  cursor(s, x, y) { const p = [[0, 0], [0, 16.5], [4.1, 12.9], [6.8, 19], [9.4, 17.9], [6.8, 11.9], [12.2, 11.5]].map(([a, b]) => [x + a, y + b]); s.stroke([[...p, p[0]]], 2.6, 0xffffff); s.shape([p], 0x111417); }
}
