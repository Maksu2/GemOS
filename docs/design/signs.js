// The signs and small line drawings for GemOS: node signs.js writes
// include/gemos/signs.h and kernel/gfx/signs_data.h
const {run} = require('./env.js'), SIGN = run('SIGN'), LINES = run('LINES'), HUE = run('HUE'), outline = run('outline'), bar = run('bar');
const names = ['files', 'editor', 'terminal', 'rich', 'paint', 'photos', 'tasks', 'versions', 'settings', 'log', 'gem', 'home', 'system', 'usb', 'cd', 'folder', 'text', 'image', 'pack', 'trash', 'warn', 'info', 'done', 'clock', 'globe', 'drive', 'brush', 'eraser', 'lineTool', 'rectTool', 'ellipse', 'bucket'];
const lines = Object.keys(LINES), pts = [], ends = [], layers = [], signs = [], up = n => n.replace(/([A-Z])/g, '_$1').toUpperCase(), hex = c => '0x' + c.toString(16).padStart(6, '0');
const layer = cs => { for (const c of cs) { for (const [x, y] of c) pts.push([Math.round(x * 64), Math.round(y * 64)]); ends.push(pts.length); } layers.push(ends.length); };
for (const n of names) { SIGN[n].forEach(d => layer(outline(d))); const h = HUE[n] || ['a', 'a']; signs.push([n, h[0] === 'a' ? [0, 0] : h, 1]); signs.at(-1).push(layers.length); }
for (const n of lines) { const k = 64 / 24, t = 2.45 * k; for (const p of LINES[n]) for (let i = 0; i + 1 < p.length; i++) if (Math.hypot(p[i][0] - p[i + 1][0], p[i][1] - p[i + 1][1]) > .01) layer(outline(bar(p[i][0] * k, p[i][1] * k, p[i + 1][0] * k, p[i + 1][1] * k, t))); signs.push([n, [0, 0], 0, layers.length]); }
const rows = (a, n) => { let s = ''; for (let i = 0; i < a.length; i += n) s += '  ' + a.slice(i, i + n).join(',') + ',\n'; return s; };
const fs = require('fs'), path = require('path'), root = path.join(__dirname, '..', '..');
fs.writeFileSync(path.join(root, 'include/gemos/signs.h'), `/* Made by docs/design/signs.js: the signs programs can ask for. */
#ifndef GEMOS_SIGNS_H
#define GEMOS_SIGNS_H
${signs.map(([n], i) => `#define GEMOS_SIGN_${up(n)} ${i}`).join('\n')}
#define GEMOS_SIGN_COUNT ${signs.length}
#endif
`);
fs.writeFileSync(path.join(root, 'kernel/gfx/signs_data.h'), `/* Made by docs/design/signs.js from docs/design/page/icons.js and look.js. */
static const int16_t sign_points[][2] = {
${rows(pts.map(p => `{${p}}`), 12)}};
static const uint16_t sign_contours[] = {
${rows(ends, 20)}};
static const uint16_t sign_layers[] = {
${rows(layers, 20)}};
/* light, dark (0: the colour of the system), straight edges on whole pixels, end of its layers */
static const struct { uint32_t light, dark; uint16_t snap, end; } sign_table[] = {
${rows(signs.map(([, h, s, e]) => `{${h.map(hex)},${s},${e}}`), 3)}};
`);
