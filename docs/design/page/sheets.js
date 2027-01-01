'use strict';
// Two sheets: every control in every state, and every sign in three sizes.

Object.assign(Gem.prototype, {
  controls(u) {
    const s = u.s, c = this.c, t = k => this.t(k), X = i => 172 + i * 122, W = 108, none = () => {}; s.rect(0, 0, 800, 600, c.body); s.label('head', 32, 18, 300, 32, t('controls'), c.ink); ['normal', 'hover', 'pressed', 'focus', 'disabled'].forEach((k, i) => s.label('small', X(i), 24, W, 24, t(k), c.dim));
    const S = [{force: 0}, {force: 1}, {force: 2}, {force: 0, focus: true}, {off: true}], rows = [
      ['sheetMain', (y, i) => this.btn(u, 'x', t('save'), X(i), y, 84, {kind: 'main', ...S[i]})], ['sheetPlain', (y, i) => this.btn(u, 'x', t('cancel'), X(i), y, 84, S[i])], ['sheetDanger', (y, i) => this.btn(u, 'x', t('del'), X(i), y, 84, {kind: i === 2 ? 'red' : 'danger', ...S[i]})],
      ['sheetField', (y, i) => i !== 2 && this.field(u, 'x', X(i), y - 1, W, stem('Notatki.txt'), {tail: '.txt', ...S[i]})], ['sheetBad', (y, i) => !i && this.field(u, 'x', X(i), y - 1, W, 'a/b', {bad: true, force: 0})],
      ['sheetDrop', (y, i) => i < 3 && this.pull(u, 'x', 'Serif', X(i), y, W, [], S[i])], ['sheetSeg', (y, i) => i !== 3 && this.seg(u, 'x', ['PNG', 'BMP'], X(i), y, W, 0, none, {force: [0, i % 4], off: i === 4})],
      ['sheetTick', (y, i) => { this.tick(u, 'x', '', X(i), y + 6, true, none, S[i]); this.tick(u, 'x', '', X(i) + 34, y + 6, false, none, S[i]); }], ['sheetOne', (y, i) => { this.tick(u, 'x', '', X(i), y + 6, true, none, {round: true, ...S[i]}); this.tick(u, 'x', '', X(i) + 34, y + 6, false, none, {round: true, ...S[i]}); }], ['sheetFlip', (y, i) => { this.flip(u, 'x', X(i), y + 4, true, none, S[i]); this.flip(u, 'x', X(i) + 46, y + 4, false, none, S[i]); }],
      ['sheetSlide', (y, i) => this.slide(u, 'x', X(i) + 6, y + 6, W - 14, [.6, .6, .8, .35, .5][i], none, S[i])], ['sheetRow', (y, i) => { if (i === 4) return; this.spot(s, X(i) - 6, y - 1, W + 8, 30, [0, 1, 2, 0][i], i === 3); this.icon(s, 'text', X(i) + 2, y + 4, 20); s.label(i === 3 ? 'strong' : 'text', X(i) + 30, y - 1, 76, 30, stem('Notatki.txt'), c.ink); }], ['sheetGoing', (y, i) => i < 4 && this.going(s, X(i), y + 11, W, [.12, .4, .7, 1][i])],
    ];
    rows.forEach(([k, f], n) => { const y = 64 + n * 41; s.label('text', 32, y, 132, 28, t(k), c.ink); for (let i = 0; i < 5; i++) f(y, i); });
  },
  signs(u) {
    const s = u.s, c = this.c, groups = [['programs', ['gem', ...APPS]], ['things', ['folder', 'text', 'image', 'rich', 'pack', 'home', 'system', 'usb', 'cd', 'drive']], ['acts', ['brush', 'eraser', 'lineTool', 'rectTool', 'ellipse', 'bucket', 'trash', 'warn', 'info', 'done', 'clock']]]; s.rect(0, 0, 800, 600, c.body); s.label('head', 32, 18, 300, 32, this.t('signs'), c.ink);
    groups.forEach(([k, l], g) => { const Y = 70 + g * 176; s.label('strong', 32, Y, 300, 20, this.t(k), c.dim); l.forEach((n, i) => { const X = 32 + i * 69, own = HUE[n] && !['home', 'system', 'usb', 'cd'].includes(n) || n === 'gem', put = (z, x, y) => own ? this.icon(s, n, x, y, z) : s.sign(n, x, y, z, k === 'acts' ? c.ink : c.accent); put(48, X, Y + 30); put(32, X, Y + 90); put(16, X + 40, Y + 98); }); });
  },
});
