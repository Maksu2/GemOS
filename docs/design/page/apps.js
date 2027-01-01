'use strict';
// The programs of GemOS 2.0, the questions they ask, and what comes before and
// after the desktop.

const HOME = {files: [26, 24, 498, 316], editor: [424, 208, 352, 306], terminal: [130, 70, 540, 330], rich: [84, 28, 632, 478], paint: [52, 22, 696, 490], photos: [96, 32, 608, 460], tasks: [130, 44, 540, 420], versions: [130, 46, 540, 418], settings: [96, 40, 608, 440], log: [96, 54, 608, 404]};
const stem = n => n.replace(/\.\w+$/, ''), noise = n => { const v = Math.sin(n * 127.1) * 43758.5453; return v - Math.floor(v); }, SPUN = new Map();
// a picture turned by quarters
const spun = (src, n) => { if (!n) return src; const key = `${src.id} ${n}`; let o = SPUN.get(key); if (o) return o; const side = n % 2; o = new Surface(side ? src.h : src.w, side ? src.w : src.h, src.k); o.id = ++pictures; for (let j = 0; j < src.H; j++) for (let i = 0; i < src.W; i++) { const [x, y] = n === 1 ? [src.H - 1 - j, i] : n === 2 ? [src.W - 1 - i, src.H - 1 - j] : [j, src.W - 1 - i]; o.px[y * o.W + x] = src.px[j * src.W + i]; } SPUN.set(key, o); return o; };

class Gem extends Look {
  constructor(g) {
    super(g); this.area = [0, 0, 800, 538]; for (const [id, [x, y, w, h]] of Object.entries(HOME)) this.win[id] = {open: false, mini: false, x, y, w, h};
    this.art = 'cat'; this.title = 'Kot w oknie.png'; this.used = 0; this.color = 5; this.width = 1; this.past = []; this.ahead = []; this.touched = true; this.turns = 0; this.size = 0;
    this.recipe = {...RECIPE(), name: 'Przepis na pierogi.rtf', face: 1, points: 3, dirty: false}; this.term = {out: [['', 'GemOS Terminal'], ['', '@typeHelp'], ['', ''], ['>', 'help'], ['', 'help  echo  clear  exit  pid  ticks'], ['>', 'ticks'], ['', '184203']], line: ''};
    this.tab = 0; this.job = 'paint'; this.news = {system: '', rich: ''}; this.section = 0; this.when = null; this.logs = {find: '', bad: false}; this.setup = null; this.sheetOf = null; this.born = 0; this.scene('desktop');
  }
  // what the list beside the desktop shows
  scene(name) {
    for (const [id, w] of Object.entries(this.win)) { [w.x, w.y, w.w, w.h] = HOME[id]; w.full = null; w.open = w.mini = false; } Object.assign(this, {start: false, menu: null, ask: null, choose: null, setup: null, sheetOf: null, halt: null, filter: null, naming: null, where: 'home', trail: [], sel: 'Notatki.txt'});
    const open = (...l) => l.forEach(id => this.openWin(id)), at = (id, x, y) => { this.win[id].x = x; this.win[id].y = y; };
    ({
      desktop: () => open('files', 'editor'), start: () => { open('files', 'editor'); this.openStart(); }, files: () => { open('files'); at('files', 151, 90); this.sel = 'Kot w oknie.png'; this.file(this.folders.home.find(f => f.kind === 'image' && f.art === 'cat')).menu([430, 214]); }, editor: () => { open('editor'); at('editor', 224, 90); },
      terminal: () => open('terminal'), rich: () => open('rich'), paint: () => open('paint'), photos: () => open('photos'), tasks: () => { open('files', 'editor', 'paint', 'tasks'); this.tab = 0; }, load: () => { open('files', 'tasks'); this.tab = 1; }, versions: () => open('versions'), settings: () => { open('settings'); this.section = 0; }, computer: () => { open('settings'); this.section = 3; }, log: () => open('log'),
      save: () => { open('paint'); this.saveAs('paint'); }, open: () => { open('paint'); this.openAs('paint'); }, question: () => { open('files', 'editor'); this.dirty = true; this.closeWin('editor'); }, remove: () => { open('files'); at('files', 151, 90); this.drop(this.folders.home.at(-1)); },
      setup: () => this.setup = {step: 0, disk: 0}, boot: () => this.bye('restart'), off: () => this.bye('off'), controls: () => this.sheetOf = 'controls', signs: () => this.sheetOf = 'signs',
    })[name]();
  }
  busy() { return this.halt === 'restart' || this.setup && this.setup.step === 2 || Object.values(this.news).some(v => v > 0); } // something moves by itself
  lives() { return this.seen('tasks') && this.tab === 1; } // changes every second

  // -- opening, closing, asking
  bye(how) { this.start = false; this.menu = null; this.setup = null; this.halt = how; this.born = Date.now(); }
  open(f) {
    if (f.kind === 'rich') { if (this.recipe.name !== f.name) this.recipe = {...RECIPE(), name: f.name, face: 1, points: 3, dirty: false}; this.openWin('rich'); } else if (f.kind === 'image') { this.photo = f; this.turns = 0; this.size = 0; this.openWin('photos'); } else super.open(f);
  }
  inPaint(f) { this.art = f.art; this.title = f.name; this.touched = false; this.past = []; this.ahead = []; this.openWin('paint'); }
  closeWin(id, sure) {
    const n = {editor: this.dirty && this.doc, paint: this.touched && this.title, rich: this.recipe.dirty && this.recipe.name}[id]; if (n && !sure) { const go = () => this.closeWin(id, true); this.raise(id); this.ask = {over: id, sign: 'warn', title: this.t('unsaved', stem(n)), text: this.t('unsavedText'), list: [['yes', this.t('save'), {kind: 'main', act: () => { this.ask = null; if (id === 'paint') this.saveAs('paint', go); else go(); }}], ['no', this.t('dont'), {act: () => { this.ask = null; go(); }}], ['back', this.t('cancel'), {act: () => this.ask = null}]]}; return; }
    if (id === 'editor') { this.dirty = false; } if (id === 'paint') this.touched = false; if (id === 'rich') this.recipe.dirty = false; if (this.ask && this.ask.over === id) this.ask = null; if (this.choose && this.choose.over === id) this.choose = null; super.closeWin(id);
  }
  drop(f) { if (this.own()) this.ask = {over: 'files', sign: 'trash', red: true, title: this.t('remove', f.name), text: this.t('removeText'), list: [['yes', this.t('del'), {kind: 'red', act: () => { this.ask = null; super.drop(f); }}], ['no', this.t('cancel'), {act: () => this.ask = null}]]}; }
  file(f) { const o = super.file(f), menu = o.menu; o.menu = m => { menu(m); if (f.kind === 'image') this.menu.items.splice(1, 0, ['inPaint', '', () => this.inPaint(f)], ['asWall', '', () => this.g.set({paper: f.art})]); }; return o; }
  floor() { const o = super.floor(), menu = o.menu; o.menu = m => { menu(m); if (this.menu) this.menu.items.splice(1, 0, ['newText', '', () => this.rename(this.add({name: this.t('textName'), kind: 'text', size: '0 B'}))]); }; return o; }
  saveAs(over, then) { const n = this.title, png = !n.endsWith('.bmp'); this.fresh = true; this.choose = {over, save: true, where: 'Zdjęcia', name: stem(n), ext: png ? '.png' : '.bmp', kinds: ['image'], then}; }
  openAs(over) { this.choose = {over, where: 'home', kinds: ['image']}; }
  settle() { // the main button of Save as and Open
    const P = this.choose, l = this.folders[P.where] ||= []; if (!P.save) { const f = l.find(o => o.name === P.sel); if (f) { this.choose = null; if (P.wall) this.g.set({paper: f.art}); else this.inPaint(f); } return; }
    const name = (P.name.trim() || stem(this.title)) + P.ext, done = () => { if (!l.some(o => o.name === name)) l.push({name, kind: 'image', size: P.ext === '.png' ? '43 KB' : '308 KB', art: this.art}); this.title = name; this.touched = false; this.choose = this.ask = null; if (P.then) P.then(); };
    if (l.some(o => o.name === name)) this.ask = {over: P.over, sign: 'warn', title: this.t('replace', name), text: this.t('replaceText'), list: [['yes', this.t('replaceIt'), {kind: 'main', act: done}], ['no', this.t('cancel'), {act: () => this.ask = null}]]}; else done();
  }
  para(s, role, x, y, w, pace, text, ink) { let line = ''; for (const q of text.split(' ')) { const n = line ? line + ' ' + q : q; if (s.widthOf(role, n) > w) { s.text(role, x, y, line, ink); y += pace; line = q; } else line = n; } s.text(role, x, y, line, ink); return y + pace; }
  question(u) { const A = this.ask, s = u.s, c = this.c, [x, y] = this.sheet(u, A.over, 380, 146), z = 32; s.sign(A.sign, x + 22, y + 22, z, A.red ? c.red : c.accent); s.label('title', x + 70, y + 17, 290, 24, A.title, c.ink); this.para(s, 'text', x + 70, y + 58, 290, 19, A.text, c.dim); this.row(u, x + 362, y + 102, A.list); }
  chooser(u) {
    const P = this.choose, s = u.s, c = this.c, w = 424, H = 27, n = 7, h = (P.save ? 190 : 148) + n * H, [x, y] = this.sheet(u, P.over, w, h), l = this.folders[P.where] ||= [], up = P.where === 'Listy' || P.where === 'Zdjęcia' ? 'home' : this.parents[P.where]; let Y = y + 16; s.label('title', x + 22, Y, 200, 24, this.t(P.save ? 'saveAs' : 'open'), c.ink); Y += 34;
    if (P.save) { this.field(u, 'name', x + 22, Y, w - 44, P.name, {focus: !this.ask, fresh: this.fresh, tail: P.ext, act: () => this.fresh = false}); Y += 42; }
    let X = x + 22; if (up) { this.tool(u, 'cup', 'back', X - 7, Y - 1, 26, {click: () => { P.where = up; P.sel = null; }}); X += 23; } s.label('strong', X, Y, 260, 24, this.t(P.where), c.ink); Y += 28; this.hush(s, x + 16, Y, w - 32, n * H + 8);
    l.slice(0, n).forEach((f, i) => { const ok = f.kind === 'folder' || P.kinds.includes(f.kind), R = Y + 4 + i * H, on = P.sel === f.name, st = ok ? u.hit('c' + i, x + 20, R, w - 40, H, {click: () => { if (f.kind === 'folder') return; P.sel = f.name; if (P.save) { P.name = stem(f.name); this.fresh = false; } }, dbl: () => { if (f.kind === 'folder') { this.parents[f.name] ??= P.where; P.where = f.name; P.sel = null; } else { P.sel = f.name; this.settle(); } }, ...(f.kind === 'folder' ? {click: () => { this.parents[f.name] ??= P.where; P.where = f.name; P.sel = null; }} : {})}) : 0; this.spot(s, x + 20, R, w - 40, H, st, on); this.icon(s, f.kind, x + 28, R + 4, 19); if (!ok) s.rect(x + 28, R + 4, 19, 19, c.side, .6); s.label(on ? 'strong' : 'text', x + 56, R, 250, H, f.name, ok ? c.ink : c.dim, 0, ok ? 1 : .6); if (f.size) s.label('small', x + 20, R, w - 52, H, f.size, c.dim, 1, ok ? 1 : .6); });
    Y = y + h - 44; if (P.save) this.seg(u, 'kind', ['PNG', 'BMP'], x + 22, Y, 116, P.ext === '.png' ? 0 : 1, i => P.ext = ['.png', '.bmp'][i]); this.row(u, x + w - 22, Y, [['go', this.t(P.save ? 'save' : 'open'), {kind: 'main', act: () => this.settle(), off: !P.save && !P.sel}], ['no', this.t('cancel'), {act: () => this.choose = null}]]);
  }

  // -- Files and the editor
  files(u, on) {
    const s = u.s, c = this.c, m = this.m, {x, y, w, h, full} = this.win.files, hunt = this.filter !== null, root = this.root(), side = m.side; this.frame(u, 'files', on); s.round(x, y, side, h, full ? 0 : [this.r.win, 0, 0, this.r.win], c.side); this.caps(u, 'files'); const R = x + w - 90;
    ['home', 'system', 'usb', 'cd'].forEach((k, i) => { const X = x + 8, Y = y + 12 + i * m.place + (i > 1 ? 12 : 0), H = m.place - 2, lit = root === k, st = u.hit('p' + k, X, Y, side - 16, H, {click: () => { this.named(); this.go(k); }}); this.spot(s, X, Y, side - 16, H, st, lit); s.sign(k, X + 9, Y + (H - m.sign) / 2, m.sign, c.accent); s.label(lit ? 'strong' : 'text', X + 18 + m.sign, Y, side - 40 - m.sign, H, this.t(k), c.ink); });
    let X = x + side + 20; if (this.trail.length) { this.tool(u, 'back', 'back', X - 8, y + 7, 28, {click: () => this.go(this.trail.pop(), false)}); X += 24; } const e = s.label('title', X, y + 1, R - X - 72, m.bar, this.head(), this.filter === '' ? c.dim : c.ink); if (hunt) s.rect(this.filter ? e + 1 : X - 3, y + 12, 1.5, 18, c.accent);
    this.tool(u, 'find', 'search', R - 68, y + 6, 28, {click: () => this.filter = hunt ? null : ''}); this.tool(u, 'new', 'plus', R - 38, y + 6, 28, this.own() && {click: () => this.newFolder()});
    const L = x + side + 10, W = w - side - 20, Y0 = y + m.bar + 5, l = this.list(), rows = Math.floor((y + h - Y0 - 6) / m.row), top = Math.max(0, l.findIndex(f => f.name === this.sel) - rows + 1); u.hit('floor', x + side, Y0, w - side, y + h - Y0, this.floor()); if (!l.length) { s.label('text', L, Y0, W, y + h - Y0 - m.bar, this.t(hunt ? 'none' : 'empty'), c.dim, .5); return; }
    l.slice(top, top + rows).forEach((f, i) => { const Y = Y0 + i * m.row, H = m.row - 2, sel = this.sel === f.name, st = u.hit('f' + i, L, Y, W, H, this.file(f)), z = m.file, Z = f.size ? s.widthOf('small', f.size) : 0; this.spot(s, L, Y, W, H, st, sel); this.icon(s, f.app || f.kind, L + 10, Y + (H - z) / 2, z); s.label(sel ? 'strong' : 'text', L + 20 + z, Y, W - 42 - z - Z, H, this.label(f), c.ink); if (Z) s.label('small', L, Y, W - 12, H, f.size, c.dim, 1); });
  }
  editor(u, on) {
    const s = this.s = u.s, c = this.c, m = this.m, {x, y, w, h} = this.win.editor, R = this.frame(u, 'editor', on, {title: stem(this.doc), dirty: this.dirty}), bw = this.wide(s, this.t('save')); this.caps(u, 'editor'); if (this.dirty) this.btn(u, 'save', this.t('save'), R - bw - 8, y + 6, bw, {kind: 'main', act: () => this.dirty = false});
    const Y0 = y + m.bar + 4, H = h - m.bar - 14, col = Math.min(w - 44, 520), X = x + Math.round((w - col) / 2), rows = this.rows(s, col), at = this.rowOf(this.caret), top = Math.max(0, at.y + at.pace - H); s.push(x, Y0, w, H); // a wide window keeps the text in a column
    u.hit('page', x, Y0, w, H, {down: p => { this.menu = null; this.start = false; this.named(); this.raise('editor'); this.word = false; const r = rows.findLast(q => q.y <= p[1] - Y0 + top) || rows[0]; this.caret = [r.p, this.column(this.s, r, p[0] - X)]; }});
    for (const r of rows) { const Y = Y0 + r.y - top, H1 = r.pace - (r.p ? 0 : 5); if (Y > Y0 + H || Y + r.pace < Y0) continue; const l = this.lines[r.p]; s.text(r.role, X, s.base(r.role, Y, H1), l.slice(r.from, r.to), c.ink); if (on && r === at && !this.ask) { const z = r.p ? 18 : 24; s.round(X - 1 + s.widthOf(r.role, l.slice(r.from, this.caret[1])), Y + (H1 - z) / 2, 2, z, 1, c.accent); } } s.pop();
  }

  // -- Terminal: always dark
  terminal(u, on) {
    const keep = this.c, c = this.c = this.night, s = u.s, {x, y, w, h} = this.win.terminal; this.frame(u, 'terminal', on, {title: this.t('terminal')}); this.caps(u, 'terminal'); const pace = 19, H = h - 54, all = [...this.term.out, ['>', this.term.line, true]], l = all.slice(-Math.floor(H / pace)); s.push(x, y + 40, w, H + 8);
    l.forEach(([p, q, last], i) => { const b = y + 58 + i * pace; let X = x + 20; if (p) X = s.text('mono', X, b, '> ', c.accent); const e = s.text('mono', X, b, q[0] === '@' ? this.t(q.slice(1)) : q, p ? c.ink : mix(c.ink, c.body, .18)); if (last && on) s.rect(e + 1, b - 11, 8, 15, c.accent); }); s.pop(); this.c = keep;
  }
  run(line) {
    const o = this.term.out, [cmd, ...a] = line.trim().split(/\s+/); o.push(['>', line]); if (cmd === 'clear') { this.term.out = []; return; } if (cmd === 'exit') { this.closeWin('terminal'); return; }
    if (cmd) o.push(['', {help: 'help  echo  clear  exit  pid  ticks', echo: a.join(' '), pid: '6', ticks: String(184203 + Math.round(performance.now()))}[cmd] ?? this.t('unknown', cmd)]);
  }

  // -- Rich Text
  rich(u, on) {
    const s = u.s, c = this.c, D = this.recipe, {x, y, w, h} = this.win.rich, R = this.frame(u, 'rich', on, {title: stem(D.name), dirty: D.dirty}), bw = this.wide(s, this.t('save')), run = D.text.flat().find(r => r.sel), T0 = y + 42; this.caps(u, 'rich'); if (D.dirty) this.btn(u, 'rsave', this.t('save'), R - bw - 8, y + 6, bw, {kind: 'main', act: () => D.dirty = false});
    this.pull(u, 'face', FAMILIES[D.face], x + 18, T0, 112, FAMILIES.map((n, i) => [n, '', () => { D.face = i; D.dirty = true; }, D.face === i, `n${i}/14r`]), {role: `n${D.face}/14r`}); this.pull(u, 'points', String(POINTS[D.points]), x + 136, T0, 58, POINTS.map((n, i) => [String(n), '', () => { D.points = i; D.dirty = true; }, D.points === i]));
    [['b', 'B', 'docb'], ['i', 'I', 'doci'], ['u', 'U', 'doc'], ['s', 'S', 'doc']].forEach(([k, l, role], i) => { const X = x + 208 + i * 32, st = u.hit('r' + k, X, T0, 28, 28, {click: () => { run[k] = !run[k]; D.dirty = true; }}), lit = run[k], ink = lit ? c.accent : c.ink; this.spot(s, X, T0, 28, 28, st, lit); s.label(role, X, T0, 28, 28, l, ink, .5); if (k === 'u') s.rect(X + 8, T0 + 21, 12, 1.2, ink); if (k === 's') s.rect(X + 7, T0 + 13.5, 14, 1.2, ink); });
    const L = x + 56, W = w - 112; let Y = y + 126; s.push(x, y + 78, w, h - 90); s.text('doch', L, Y, D.title, c.ink); Y += 38;
    for (const P of D.text) { // words of several kinds on one line
      let X = L; const words = P.flatMap(r => r.t.split(/(?<= )/).map(t => ({t, r}))); for (let i = 0; i < words.length; i++) { const {t, r} = words[i], role = r.b ? 'docb' : r.i ? 'doci' : 'doc', q = s.widthOf(role, t.trimEnd()); let glued = q; for (let j = i; !words[j].t.endsWith(' ') && words[j + 1]; j++) glued += s.widthOf(words[j + 1].r.b ? 'docb' : words[j + 1].r.i ? 'doci' : 'doc', words[j + 1].t.trimEnd()); if (X > L && X + glued > L + W && (!i || words[i - 1].t.endsWith(' '))) { X = L; Y += 25; } const e = X + s.widthOf(role, t); if (r.sel) s.rect(X, Y - 16, e - X, 23, c.pick); s.text(role, X, Y, t, c.ink); const stop = X + q; if (r.u) s.rect(X, Y + 2.5, stop - X, 1, c.ink); if (r.s) s.rect(X, Y - 4.5, stop - X, 1, c.ink); X = e; } Y += 38;
    } s.pop();
  }

  // -- Paint
  paint(u, on) {
    const s = u.s, c = this.c, P = ART[this.art], {x, y, w, h} = this.win.paint, R = this.frame(u, 'paint', on, {title: stem(this.title), dirty: this.touched}), bw = this.wide(s, this.t('save')), X = x + 54, Y = y + 40, W = w - 66, H = h - 92; this.caps(u, 'paint');
    this.tool(u, 'pundo', 'undo', R - bw - 72, y + 6, 28, this.past.length && {click: () => this.step(this.past, this.ahead)}, {quiet: true}); this.tool(u, 'predo', 'redo', R - bw - 42, y + 6, 28, this.ahead.length && {click: () => this.step(this.ahead, this.past)}, {quiet: true}); this.btn(u, 'psave', this.t('save'), R - bw - 8, y + 6, bw, {kind: 'main', act: () => this.saveAs('paint')});
    this.hush(s, X, Y, W, H); const px = X + Math.round((W - P.w) / 2), py = Y + Math.round((H - P.h) / 2); s.push(X, Y, W, H); s.shadow(px, py, P.w, P.h, 0, 14, .26, 4, this.palette(false).shade); s.blit(P, px, py); s.pop(); this.easel(u, px, py, P);
    TOOLS.forEach((n, i) => this.tool(u, 't' + i, n, x + 10, Y + i * 40, 36, {click: () => this.used = i}, {lit: this.used === i}));
    PAINTS.forEach((p, i) => { const a = X + 14 + i * 29, b = y + h - 27, st = u.hit('c' + i, a - 14, b - 15, 29, 30, {click: () => this.color = i}); if (this.color === i) s.ring(a - 13, b - 13, 26, 26, 13, c.accent, 1, 2); s.circle(a, b, this.color === i ? 9 : st ? 10.5 : 10, p); if (p === 0xffffff || c.dark && !i) s.ring(a - 10, b - 10, 20, 20, 10, c.line, .3); });
    WIDTHS.forEach((q, i) => { const a = x + w - 132 + i * 32, b = y + h - 27, st = u.hit('w' + i, a - 15, b - 15, 30, 30, {click: () => this.width = i}); this.spot(s, a - 14, b - 14, 28, 28, st, this.width === i); s.circle(a, b, q / 2 + .5, this.width === i ? c.accent : c.ink); });
  }
  step(from, to) { const P = ART[this.art], x = from.pop(); if (x) { to.push(P.px.slice()); P.px.set(x); P.id = ++pictures; this.touched = true; this.g.set({}); } }
  easel(u, x, y, P) {
    const t = WIDTHS[this.width], ink = this.used === 1 ? 0xffffff : PAINTS[this.color], tool = this.used, at = m => [m[0] - x, m[1] - y], keep = () => { this.past.push(P.px.slice()); if (this.past.length > 12) this.past.shift(); this.ahead = []; this.touched = true; };
    const form = (a, b) => { if (tool === 2) P.stroke([[a, b]], t, ink); if (tool === 3) P.stroke([[a, [b[0], a[1]], b, [a[0], b[1]], a]], t, ink); if (tool === 4) P.stroke([Array.from({length: 65}, (_, i) => [(a[0] + b[0] + (b[0] - a[0]) * Math.cos(i * Math.PI / 32)) / 2, (a[1] + b[1] + (b[1] - a[1]) * Math.sin(i * Math.PI / 32)) / 2])], t, ink); };
    const pour = ([a, b]) => { const W = P.W, px = P.px, o = px[Math.floor(b * 2) * W + Math.floor(a * 2)], n = abgr(ink), near = v => Math.abs((v & 255) - (o & 255)) + Math.abs((v >> 8 & 255) - (o >> 8 & 255)) + Math.abs((v >> 16 & 255) - (o >> 16 & 255)) < 60, seen = new Uint8Array(px.length), todo = [Math.floor(b * 2) * W + Math.floor(a * 2)]; while (todo.length) { const i = todo.pop(); if (seen[i] || !near(px[i])) continue; seen[i] = 1; px[i] = n; const q = i % W; if (q) todo.push(i - 1); if (q < W - 1) todo.push(i + 1); if (i >= W) todo.push(i - W); if (i < px.length - W) todo.push(i + W); } };
    u.hit('easel', x, y, P.w, P.h, {down: m => { this.menu = null; this.start = false; this.raise('paint'); if (u.touch) return; keep(); this.from = this.pen = at(m); this.under = P.px.slice(); if (tool < 2) P.stroke([[this.pen]], tool ? t * 2.2 : t, ink); }, drag: (dx, dy, m) => { const p = at(m); if (tool < 2) P.stroke([[this.pen, p]], tool ? t * 2.2 : t, ink); else if (tool < 5) { P.px.set(this.under); form(this.from, p); } this.pen = p; }, up: m => { if (u.touch) { keep(); if (tool < 2) P.stroke([[at(m)]], t, ink); } if (tool === 5) pour(at(m)); P.id = ++pictures; this.g.set({}); }});
  }

  // -- Photos
  photos(u, on) {
    const s = u.s, c = this.c, f = this.photo, P = spun(ART[f.art], this.turns), {x, y, w, h} = this.win.photos, R = this.frame(u, 'photos', on, {title: stem(f.name)}), bw = this.wide(s, this.t('edit')), X = x + 12, Y = y + 40, W = w - 24, H = h - 52; this.caps(u, 'photos'); this.btn(u, 'edit', this.t('edit'), R - bw - 8, y + 6, bw, {act: () => this.inPaint(f)});
    this.hush(s, X, Y, W, H); const fit = Math.min((W - 24) / P.w, (H - 78) / P.h, 1.6), q = fit * 1.25 ** this.size, a = Math.round(P.w * q), b = Math.round(P.h * q); s.push(X, Y, W, H); s.picture(P, X + Math.round((W - a) / 2), Y + Math.round((H - 54 - b) / 2), a, b, 4); s.pop();
    const all = this.folders['Zdjęcia'], n = Math.max(0, all.findIndex(o => o.name === f.name)), to = d => { this.photo = all[(n + d + all.length) % all.length]; this.turns = 0; this.size = 0; }, pw = 262, ph = 38, x0 = Math.round(x + (w - pw) / 2), y0 = Y + H - ph - 10; s.shadow(x0, y0, pw, ph, 19, 16, .28, 5, this.palette(false).shade); u.hit('pill', x0, y0, pw, ph, {}); s.round(x0, y0, pw, ph, 19, c.body); s.ring(x0, y0, pw, ph, 19, c.line, c.la);
    this.tool(u, 'prev', 'back', x0 + 6, y0 + 5, 28, {click: () => to(-1)}); this.tool(u, 'less', 'min', x0 + 46, y0 + 5, 28, {click: () => this.size = Math.max(-3, this.size - 1)}); s.label('strong', x0 + 74, y0, 50, ph, Math.round(q * 100) + '%', c.ink, .5); this.tool(u, 'more', 'plus', x0 + 124, y0 + 5, 28, {click: () => this.size = Math.min(5, this.size + 1)}); this.tool(u, 'fit', 'fit', x0 + 156, y0 + 5, 28, {click: () => this.size = 0}); this.tool(u, 'turn', 'restart', x0 + 188, y0 + 5, 28, {click: () => this.turns = (this.turns + 1) % 4}); this.tool(u, 'nextp', 'next', x0 + 228, y0 + 5, 28, {click: () => to(1)});
  }

  // -- Tasks
  jobs() { const M = {files: [.4, 1.1], editor: [.6, 1.3], terminal: [.2, .6], rich: [1.1, 2.4], paint: [3.2, 4.9], photos: [.9, 6.2], versions: [.3, 1.2], settings: [.2, .7], log: [.2, .5]}; return [{pid: 0, sign: 'gem', name: this.t('kernel'), cpu: 2.6, ram: 18.2}, ...Object.keys(M).filter(id => this.win[id].open).map(id => ({id, pid: 4 + APPS.indexOf(id), sign: id, name: this.t(id), cpu: M[id][0], ram: M[id][1]}))]; }
  tasks(u, on) {
    const s = u.s, c = this.c, {x, y, w, h} = this.win.tasks; this.frame(u, 'tasks', on, {title: this.t('tasks')}); this.caps(u, 'tasks'); this.seg(u, 'tab', [this.t('processes'), this.t('load')], x + Math.round((w - 200) / 2), y + 6, 200, this.tab, i => this.tab = i);
    if (!this.tab) {
      const l = this.jobs(), cols = [w - 212, w - 124, w - 30], Y = y + 48; s.label('small', x + 20, Y, 120, 22, this.t('process'), c.dim); ['PID', 'CPU', this.t('ram')].forEach((q, i) => s.label('small', x + cols[i] - 90, Y, 90, 22, q, c.dim, 1));
      l.forEach((j, i) => { const R = Y + 24 + i * 32, lit = j.id && this.job === j.id, st = j.id ? u.hit('j' + i, x + 10, R, w - 20, 30, {click: () => this.job = j.id}) : 0; this.spot(s, x + 10, R, w - 20, 30, st, lit); this.icon(s, j.sign, x + 20, R + 5, 20); s.label(lit ? 'strong' : 'text', x + 50, R, 180, 30, j.name, c.ink); [String(j.pid), this.num(j.cpu, 1) + '%', this.num(j.ram, 1) + ' MB'].forEach((q, n) => s.label('text', x + cols[n] - 90, R, 90, 30, q, n ? c.ink : c.dim, 1)); });
      const j = l.find(q => q.id === this.job); this.row(u, x + w - 18, y + h - 44, [['kill', this.t('end'), {kind: 'danger', off: !j, act: () => this.ask = {over: 'tasks', sign: 'warn', red: true, title: this.t('endAsk', j.name), text: this.t('endText'), list: [['yes', this.t('end'), {kind: 'red', act: () => { this.ask = null; this.closeWin(j.id, true); }}], ['no', this.t('cancel'), {act: () => this.ask = null}]]}}]]); return;
    }
    const now = Math.floor(Date.now() / 1000), run = f => Array.from({length: 60}, (_, i) => Math.max(0, Math.min(1, f(now - 59 + i)))), cpu = run(n => .07 + noise(n) * .10 + (noise(Math.floor(n / 7)) > .72 ? .34 * noise(n + 3) + .1 : 0)), ram = run(n => .30 + .012 * Math.sin(n / 9)), disk = run(n => noise(Math.floor(n / 5) + 40) > .66 ? .22 + .6 * noise(n + 9) : .015), last = l => l.at(-1), H = (h - 58) / 3;
    [['cpu', cpu, Math.round(last(cpu) * 100) + '%', 'AMD-K6-2'], ['ram', ram, Math.round(last(ram) * 100) + '%', this.t('ofRam', Math.round(last(ram) * 159), 159)], ['disk', disk, Math.round(last(disk) * 1800) + ' KB/s', this.t('free', this.num(3.1, 1))]].forEach(([k, v, big, small], i) => { const Y = y + 46 + i * H; s.label('strong', x + 22, Y + 6, 150, 20, this.t(k), c.dim); s.label('head', x + 22, Y + 28, 150, 28, big, c.ink); s.label('small', x + 22, Y + 58, 172, 18, small, c.dim); this.hush(s, x + 196, Y + 4, w - 214, H - 16); s.push(x + 196, Y + 4, w - 214, H - 16); s.plot(x + 196, Y + 14, w - 214, H - 28, v, c.accent, .14); s.pop(); });
  }

  // -- Versions
  versions(u, on) {
    const s = u.s, c = this.c, N = this.news, now = Date.now(), {x, y, w, h} = this.win.versions; this.frame(u, 'versions', on, {title: this.t('versions')}); this.caps(u, 'versions'); for (const k in N) if (N[k] > 0 && now - N[k] > 1700) N[k] = 'done';
    s.sign('gem', x + 24, y + 52, 46, c.accent); s.label('head', x + 88, y + 48, 300, 30, 'GemOS 2.0.0', c.ink); s.label('text', x + 88, y + 76, 340, 22, this.t(N.system === 'done' ? 'later' : 'waiting', '2.0.1'), c.dim); let Y = y + 116;
    const pack = (k, sign, name, text) => { this.hush(s, x + 16, Y, w - 32, 54); this.icon(s, sign, x + 28, Y + 13, 28); s.label('strong', x + 70, Y + 9, 220, 19, name, c.ink); const st = N[k]; s.label('small', x + 70, Y + 27, 250, 18, st === 'done' ? this.t(k === 'system' ? 'later' : 'installed') : st > 0 ? this.t('going') : text, c.dim); if (st === 'done') s.sign('done', x + w - 52, Y + 17, 20, c.accent); else if (st > 0) this.going(s, x + w - 152, Y + 24, 120, (now - st) / 1700); else { const q = this.t(k === 'system' ? 'update' : 'install'), W = this.wide(s, q); this.btn(u, 'get' + k, q, x + w - 30 - W, Y + 13, W, {kind: 'main', act: () => N[k] = Date.now()}); } Y += 60; };
    s.label('small', x + 24, Y, 200, 20, this.t('onUsb'), c.dim); Y += 24; pack('system', 'versions', 'GemOS', this.t('have', '2.0.1', '2.0.0')); pack('rich', 'rich', 'Rich Text', this.t('version', '2.0.0')); Y += 8; s.label('small', x + 24, Y, 200, 20, this.t('drives'), c.dim);
    const l = [['look', this.t('check'), {act: () => Object.assign(N, {system: '', rich: ''})}]]; if (N.system === 'done') l.unshift(['again', this.t('restart'), {kind: 'main', act: () => this.bye('restart')}]); this.row(u, x + w - 18, y + h - 44, l);
  }

  // -- Settings
  settings(u, on) {
    const s = u.s, c = this.c, g = this.g, {x, y, w, h, full} = this.win.settings, side = 158, X = x + side + 28, W = w - side - 56, S = ['look', 'clock', 'language', 'computer', 'about']; this.frame(u, 'settings', on); s.round(x, y, side, h, full ? 0 : [this.r.win, 0, 0, this.r.win], c.side); this.caps(u, 'settings');
    S.forEach((k, i) => { const Y = y + 12 + i * 31, lit = this.section === i, st = u.hit('s' + i, x + 8, Y, side - 16, 29, {click: () => this.section = i}); this.spot(s, x + 8, Y, side - 16, 29, st, lit); s.sign(k, x + 17, Y + 6, 17, c.accent); s.label(lit ? 'strong' : 'text', x + 43, Y, side - 58, 29, this.t(k), c.ink); }); s.label('head', X, y + 14, W - 90, 32, this.t(S[this.section]), c.ink); let Y = y + 66; const cap = (k, dy = 26) => { s.label('strong', X, Y, W, 18, this.t(k), c.ink); Y += dy; };
    if (this.section === 0) {
      cap('color'); STONES.forEach((q, i) => { const a = X + 17 + i * 46, st = u.hit('q' + i, a - 20, Y - 3, 40, 40, {click: () => g.set({stone: i})}); if (g.stone === i) s.ring(a - 18, Y - 1, 36, 36, 18, c.accent, 1, 2); s.circle(a, Y + 17, st ? 14.5 : 13.5, grad(Y + 3, Y + 31, q.top, q.bot)); }); s.label('text', X + 6 * 46 + 4, Y, 100, 34, STONES[g.stone][g.lang], c.dim); Y += 56;
      cap('bright'); this.seg(u, 'light', [this.t('light'), this.t('dark')], X, Y, 200, g.dark ? 1 : 0, i => g.set({dark: !!i})); Y += 50; cap('wall'); [null, 'cat', 'desk'].forEach((p, i) => { const a = X + i * 124, lit = g.paper === p; u.hit('wp' + i, a, Y, 112, 98, {click: () => g.set({paper: p})}); if (lit) s.ring(a - 4, Y - 4, 120, 82, 11, c.accent, 1, 2); if (p) s.picture(ART[p], a, Y, 112, 74, 7); else s.round(a, Y, 112, 74, 7, grad(Y, Y + 74, c.top, c.bot)); s.label(lit ? 'strong' : 'text', a, Y + 80, 112, 20, p ? {cat: 'Kot w oknie', desk: 'Biurko'}[p] : this.t('plain'), c.ink, .5); });
      Y += 116; const b = this.t('other'); this.btn(u, 'pickwall', b, X, Y, this.wide(s, b), {act: () => this.choose = {over: 'settings', where: 'Zdjęcia', kinds: ['image'], wall: true}});
    } else if (this.section === 1) {
      const d = this.when || clock(), n = this.now(), two = v => String(v).padStart(2, '0'), add = (f, v) => { const q = new Date(d); q['set' + f](q['get' + f]() + v); this.when = q; }; s.label('big', X, Y - 4, W, 40, n.time, c.ink); s.label('text', X, Y + 34, W, 22, n.date, c.dim); Y += 78;
      const wheel = (id, text, a, w1, f) => { this.field(u, id, a, Y, w1, text); this.tool(u, id + '+', 'plus', a + w1 - 46, Y + 4, 22, {click: () => add(f, 1)}, {quiet: true}); this.tool(u, id + '-', 'min', a + w1 - 25, Y + 4, 22, {click: () => add(f, -1)}, {quiet: true}); }; cap('date'); wheel('day', String(d.getDate()), X, 88, 'Date'); wheel('month', MONTHS[g.lang][d.getMonth()], X + 96, 100, 'Month'); wheel('year', String(d.getFullYear()), X + 204, 108, 'FullYear'); Y += 48; cap('time'); wheel('hour', two(d.getHours()), X, 88, 'Hours'); wheel('minute', two(d.getMinutes()), X + 96, 100, 'Minutes'); Y += 52; s.label('small', X, Y, W, 20, this.t('clockText'), c.dim); this.row(u, x + w - 28, y + h - 46, [['setclock', this.t('set'), {kind: 'main', off: !this.when, act: () => { const off = this.when - new Date(); clock = () => new Date(Date.now() + off); this.when = null; }}]]);
    } else if (this.section === 2) { [['pl', 'Polski'], ['en', 'English']].forEach(([l, n], i) => this.tick(u, 'l' + l, n, X, Y + i * 34, g.lang === l, () => g.set({lang: l}), {round: true})); s.label('small', X, Y + 76, W, 20, this.t('langText'), c.dim); }
    else if (this.section === 3) [['cpu', 'AMD-K6-2'], ['ram', '159 MB'], ['screen', 'S3 ViRGE/MX', 'bits'], ['disk', '4 GB', this.t('free', this.num(3.1, 1))], ['drivesAt', 'CD-ROM, ' + (g.lang === 'pl' ? 'stacja dyskietek' : 'floppy')], ['USB', 'OHCI', g.lang === 'pl' ? '2 porty' : '2 ports']].forEach(([k, a, b], i) => { const R = Y + i * 38; if (i) this.rule(s, X, R - 5, W); s.label('text', X, R, 120, 28, this.t(k), c.dim); s.label('strong', X + 120, R, W - 120, 28, a, c.ink); if (b) s.label('text', X, R, W, 28, this.t(b), c.dim, 1); });
    else { s.sign('gem', X, Y + 2, 58, c.accent); s.label('title', X + 78, Y + 6, 200, 24, 'GemOS 2.0.0', c.ink); s.label('text', X + 78, Y + 30, 200, 22, this.t('licence'), c.dim); const e = this.para(s, 'text', X, Y + 96, W, 21, this.t('aboutText'), c.ink); s.text('strong', X, e + 10, this.t('site'), c.accent); }
  }

  // -- Log
  log(u, on) {
    const s = u.s, c = this.c, F = this.logs, {x, y, w, h} = this.win.log, R = this.frame(u, 'log', on, {title: this.t('log')}); this.caps(u, 'log'); this.field(u, 'logfind', R - 168, y + 6, 158, F.find, {h: 28, sign: 'search', hint: this.t('find'), focus: on && F.on, act: () => F.on = true}); this.seg(u, 'bad', [this.t('all'), this.t('errors')], R - 336, y + 6, 156, F.bad ? 1 : 0, i => F.bad = !!i); this.hush(s, x + 12, y + 44, w - 24, h - 56);
    const l = LOG.filter(q => (!F.bad || q[2]) && q[1].toLowerCase().includes(F.find.toLowerCase())); l.slice(-18).forEach(([t, q, bad], i) => { const b = y + 66 + i * 19; s.label('log', x + 18, b - 13, 52, 18, this.num(t, 2), c.dim, 1); if (bad) s.circle(x + 82, b - 4, 3, RED); s.text('log', x + 92, b, s.fit('log', q, w - 122), bad ? c.red : c.ink); }); if (!l.length) s.label('text', x + 12, y + 44, w - 24, h - 56, this.t('none'), c.dim, .5);
  }

  // -- the dock, the time, the start menu
  dock(u) {
    const s = u.s, c = this.c, all = ['gem', ...DOCK, ...APPS.filter(a => !DOCK.includes(a) && this.runs(a))], z = this.m.dock, gap = 10, w = all.length * (z + gap) - gap + 22, h = z + 16, x = Math.round((800 - w) / 2), y = 594 - h, now = this.now(), r = this.r.dock, shade = this.palette(false).shade; s.shadow(x, y, w, h, r, 20, .26, 7, shade); u.hit('dock', x, y, w, h, {}); s.round(x, y, w, h, r, c.dark ? c.side : 0xffffff); s.ring(x, y, w, h, r, c.line, c.la);
    all.forEach((a, i) => { const X = x + 11 + i * (z + gap), st = u.hit('d' + a, X - 5, y, z + 10, h, {click: () => a === 'gem' ? this.openStart() : this.tap(a)}); if (st || a === 'gem' && this.start) s.round(X - 4, y + 4, z + 8, h - 8, 12, c.line, c.hover * (st || 1)); this.icon(s, a, X + 3, y + 10, z - 6); if (this.runs(a)) { const act = this.acts(a); s.round(X + z / 2 - (act ? 6 : 2), y + h - 5.5, act ? 12 : 4, 3.5, 1.75, act ? c.accent : c.dim, act ? 1 : .8); } });
    if (this.g.paper) s.round(702, y + 4, 86, h - 8, 12, 0, .38); s.label('title', 620, y + h / 2 - 21, 160, 22, now.time, 0xffffff, 1); s.label('small', 620, y + h / 2 + 1, 160, 18, now.date, 0xffffff, 1, .9);
  }
  launcher(u) {
    const s = u.s, c = this.c, m = this.m, w = 480, q = this.query.trim(), l = this.found(), cols = q ? 1 : 2, rows = Math.max(1, Math.ceil(l.length / cols)), h = m.field + 14 + rows * m.find + 50, x = (800 - w) / 2, y = Math.max(16, 262 - h / 2 | 0), r = this.r.pop, H = m.find - 2;
    s.shadow(x, y, w, h, r, 46, .36, 18, this.palette(false).shade); u.hit('start', x, y, w, h, {}); s.round(x, y, w, h, r, c.body); s.ring(x, y, w, h, r, c.line, c.la); this.glyph(s, 'search', x + 18, y + m.field / 2 - 10, 20, c.dim, 1.9); const e = s.label('field', x + 50, y, w - 80, m.field, this.query || this.t('find'), this.query ? c.ink : c.dim); s.rect(this.query ? e + 1 : x + 47, y + m.field / 2 - 10, 1.5, 20, c.accent); this.rule(s, x, y + m.field, w); if (!l.length) s.label('text', x, y + m.field + 7, w, m.find, this.t('none'), c.dim, .5);
    l.forEach((f, i) => { const W = (w - 20) / cols, X = x + 10 + (i % cols) * W, Y = y + m.field + 7 + (i / cols | 0) * m.find; u.hit('a' + i, X, Y, W, H, {click: () => this.open(f), over: () => { if (this.pick !== i) { this.pick = i; return true; } }}); if (this.pick === i) s.round(X + 1, Y, W - 2, H, this.r.ctl + 1, c.pick); this.icon(s, f.app || f.kind, X + 11, Y + 7, 24); s.label(this.pick === i ? 'strong' : 'text', X + 47, Y, W - 58, H, f.name, c.ink); });
    this.rule(s, x, y + h - 43, w); s.label('small', x + 20, y + h - 43, 120, 43, 'GemOS 2.0', c.dim); let X = x + w - 10; for (const k of ['off', 'restart']) { const W = Math.ceil(s.widthOf('text', this.t(k))) + 40; X -= W; const st = u.hit('z' + k, X, y + h - 37, W, 30, {click: () => this.bye(k)}); this.spot(s, X, y + h - 37, W, 30, st); this.glyph(s, k === 'off' ? 'power' : k, X + 9, y + h - 30, 16, c.dim, 1.6); s.label('text', X + 30, y + h - 37, W, 30, this.t(k), c.ink); }
  }

  // -- before and after the desktop
  installer(u) {
    const s = u.s, c = this.c, S = this.setup, w = 480, h = 330, x = 160, y = 122, D = [[this.t('diskOne'), 4.3, this.t('empty2')], [this.t('diskTwo'), 2.1, this.t('foreign')]], name = D[S.disk][0]; s.sign('gem', 378, 46, 44, 0xffffff); s.shadow(x, y, w, h, this.r.pop, 40, .34, 16, this.palette(false).shade); s.round(x, y, w, h, this.r.pop, c.body); const X = x + 32, W = w - 64, btns = l => this.row(u, x + w - 28, y + h - 50, l), head = (a, b) => { s.label('head', X, y + 26, W, 30, a, c.ink); if (b) this.para(s, 'text', X, y + 80, W, 20, b, c.dim); };
    if (S.step === 0) { head(this.t('setup'), this.t('setupText')); D.forEach(([n, gb, on], i) => { const Y = y + 112 + i * 64, st = u.hit('disk' + i, X - 8, Y, W + 16, 56, {click: () => S.disk = i}), lit = S.disk === i; s.round(X - 8, Y, W + 16, 56, 10, lit ? c.pick : c.side); if (st && !lit) s.round(X - 8, Y, W + 16, 56, 10, c.line, c.hover); s.sign('drive', X + 8, Y + 14, 28, c.accent); s.label('strong', X + 54, Y + 9, 200, 20, n, c.ink); s.label('small', X + 54, Y + 28, 260, 18, on, c.dim); s.label('text', X, Y, W - 8, 56, this.t('gb', this.num(gb, 1)), c.ink, 1); }); btns([['next', this.t('next'), {kind: 'main', act: () => S.step = 1}]]); }
    else if (S.step === 1) { s.sign('warn', X, y + 32, 40, c.red); s.label('head', X + 60, y + 34, W - 60, 34, this.t('sure', name), c.ink); this.para(s, 'text', X, y + 112, W, 21, this.t('sureText'), c.ink); btns([['wipe', this.t('wipe'), {kind: 'red', act: () => { S.step = 2; S.t0 = Date.now(); }}], ['prev', this.t('back'), {act: () => S.step = 0}]]); }
    else if (S.step === 2) { const p = Math.min(1, (Date.now() - S.t0) / 5200), l = this.t('steps'); head(this.t('working')); const n = Math.min(l.length - 1, Math.floor(p * l.length)); l.forEach((q, i) => { const Y = y + 82 + i * 30; if (i < n) s.sign('done', X, Y + 3, 18, c.accent); else s.ring(X + 1, Y + 4, 16, 16, 8, i === n ? c.accent : c.line, i === n ? 1 : .3, 2); s.label(i === n ? 'strong' : 'text', X + 32, Y, W - 32, 24, q, i > n ? c.dim : c.ink); }); this.going(s, X, y + h - 52, W, p); if (p >= 1) S.step = 3; }
    else { s.sign('done', X, y + 32, 40, c.accent); s.label('head', X + 60, y + 34, W - 60, 34, this.t('finished'), c.ink); this.para(s, 'text', X, y + 112, W, 21, this.t('finishedText'), c.ink); btns([['reboot', this.t('restart'), {kind: 'main', act: () => this.bye('restart')}]]); }
  }
  halted(u) {
    const s = u.s, off = this.halt === 'off'; u.hit('halt', 0, 0, 800, 600, {click: () => off && this.bye('restart')}); s.sign('gem', 356, 186, 88, 0xffffff);
    if (off) { s.label('head', 0, 300, 800, 36, this.t('safe'), 0xffffff, .5); s.label('text', 0, 332, 800, 26, this.t('wake'), 0xffffff, .5, .88); return; }
    const p = Math.min(1, (Date.now() - this.born) / 2600), l = this.t('bootSteps'); s.round(310, 316, 180, 5, 2.5, 0xffffff, .22); s.round(310, 316, Math.max(5, 180 * p), 5, 2.5, 0xffffff); s.label('text', 0, 332, 800, 26, l[Math.min(l.length - 1, Math.floor(p * l.length))], 0xffffff, .5, .9); if (p >= 1) { this.halt = null; this.scene('desktop'); }
  }
  draw(u) {
    this.tint(); const s = u.s, c = this.c; if (this.sheetOf) return this[this.sheetOf](u); if (this.g.paper && !this.halt && !this.setup) s.cover(ART[this.g.paper]); else s.ground(c.top, c.bot);
    if (this.halt) return this.halted(u); if (this.setup) return this.installer(u);
    u.hit('desk', 0, 0, 800, 600, {down: () => { this.start = false; this.menu = null; this.named(); if (this.logs) this.logs.on = false; }}); const top = this.top();
    for (const id of this.order) if (this.seen(id)) { this[id](u, id === top && !this.start); if (this.choose && this.choose.over === id) this.chooser(u); if (this.ask && this.ask.over === id) this.question(u); }
    if (this.start) { u.hit('shade', 0, 0, 800, 600, {click: () => this.start = false}); this.launcher(u); } this.dock(u); this.hang(u);
  }

  // -- keys
  key(k) {
    if (this.halt || this.setup || this.sheetOf) return false; const A = this.ask, P = this.choose, top = this.top();
    if (!this.start && A && A.over === top) { if (k === 'Enter') A.list[0][2].act(); else if (k === 'Escape') A.list.at(-1)[2].act(); else return false; return true; }
    if (!this.start && P && P.over === top) { if (k === 'Enter') this.settle(); else if (k === 'Escape') this.choose = null; else if (P.save && k === 'Backspace') P.name = this.fresh ? '' : P.name.slice(0, -1); else if (P.save && k.length === 1) P.name = ((this.fresh ? '' : P.name) + k).slice(0, 28); else return false; if (k !== 'Enter') this.fresh = false; return true; }
    if (!this.start && !this.menu && top === 'terminal') { const o = this.term; if (k === 'Enter') { const l = o.line; o.line = ''; this.run(l); } else if (k === 'Backspace') o.line = o.line.slice(0, -1); else if (k.length === 1) o.line = (o.line + k).slice(0, 56); else return false; return true; }
    if (!this.start && top === 'log' && this.logs.on) { const F = this.logs; if (k === 'Backspace') F.find = F.find.slice(0, -1); else if (k === 'Escape') { F.find = ''; F.on = false; } else if (k.length === 1) F.find = (F.find + k).slice(0, 18); else return false; return true; }
    if (!this.start && top === 'photos' && (k === 'ArrowLeft' || k === 'ArrowRight')) { const l = this.folders['Zdjęcia'], i = l.findIndex(o => o.name === this.photo.name); this.photo = l[(i + (k === 'ArrowLeft' ? -1 : 1) + l.length) % l.length]; this.turns = this.size = 0; return true; }
    return super.key(k);
  }
}
