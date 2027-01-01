'use strict';
// What is on the desktop, in Polish and English, and what windows, files and
// text do. How it all looks is in calm.js.

const T = {
  pl: {
    files: 'Pliki', editor: 'Edytor', terminal: 'Terminal', rich: 'Rich Text', paint: 'Paint', photos: 'Zdjęcia', tasks: 'Zadania', versions: 'Wersje', settings: 'Ustawienia', log: 'Dziennik',
    home: 'Dom', system: 'System', usb: 'Pendrive', cd: 'Płyta CD', newFolder: 'Nowy folder', find: 'Szukaj', save: 'Zapisz', open: 'Otwórz', rename: 'Zmień nazwę', copy: 'Kopiuj', paste: 'Wklej', del: 'Usuń', copied: 'kopia',
    empty: 'Pusto tu', none: 'Nic takiego nie ma', restart: 'Uruchom ponownie', off: 'Wyłącz', close: 'Zamknij', safe: 'Możesz wyłączyć komputer', wake: 'Kliknij, żeby włączyć go znowu', boot: 'Uruchamiam GemOS',
  },
  en: {
    files: 'Files', editor: 'Editor', terminal: 'Terminal', rich: 'Rich Text', paint: 'Paint', photos: 'Photos', tasks: 'Tasks', versions: 'Versions', settings: 'Settings', log: 'Log',
    home: 'Home', system: 'System', usb: 'USB stick', cd: 'CD', newFolder: 'New folder', find: 'Search', save: 'Save', open: 'Open', rename: 'Rename', copy: 'Copy', paste: 'Paste', del: 'Delete', copied: 'copy',
    empty: 'Nothing here yet', none: 'Nothing like that here', restart: 'Restart', off: 'Shut down', close: 'Close', safe: 'You can turn the computer off', wake: 'Click to turn it on again', boot: 'Starting GemOS',
  },
};
const DAYS = {pl: ['nd.', 'pn.', 'wt.', 'śr.', 'czw.', 'pt.', 'sob.'], en: ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat']};
const MONTHS = {pl: ['sty', 'lut', 'mar', 'kwi', 'maj', 'cze', 'lip', 'sie', 'wrz', 'paź', 'lis', 'gru'], en: ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec']};
let clock = () => new Date();

const APPS = ['files', 'editor', 'terminal', 'rich', 'paint', 'photos', 'tasks', 'versions', 'settings', 'log'];
const DOCK = ['files', 'editor', 'terminal', 'rich', 'paint', 'photos', 'tasks', 'settings'];
const FOLDERS = {
  home: [
    {name: 'Listy', kind: 'folder'}, {name: 'Zdjęcia', kind: 'folder'},
    {name: 'Biurko.bmp', kind: 'image', size: '562 KB', art: 'desk'}, {name: 'Kot w oknie.png', kind: 'image', size: '41 KB', art: 'cat'},
    {name: 'Notatki.txt', kind: 'text', size: '244 B'}, {name: 'Przepis na pierogi.rtf', kind: 'rich', size: '2 KB'}, {name: 'Zakupy.txt', kind: 'text', size: '96 B'},
  ],
  'Listy': [{name: 'Do Łukasza.rtf', kind: 'rich', size: '3 KB'}, {name: 'Do Żanety.rtf', kind: 'rich', size: '2 KB'}],
  'Zdjęcia': [{name: 'Biurko.bmp', kind: 'image', size: '562 KB', art: 'desk'}, {name: 'Kot w oknie.png', kind: 'image', size: '41 KB', art: 'cat'}],
  system: [{name: 'Apps', kind: 'folder'}, {name: 'Home', kind: 'folder'}, {name: 'Start.txt', kind: 'text', size: '1 KB'}],
  Apps: [{name: 'Rich Text', kind: 'app', app: 'rich', size: '212 KB'}, {name: 'Paint', kind: 'app', app: 'paint', size: '96 KB'}],
  usb: [{name: 'DCIM', kind: 'folder'}, {name: 'GEMOS.GPK', kind: 'pack', size: '3 MB'}],
  cd: [{name: 'GEMOS.GPK', kind: 'pack', size: '3 MB'}, {name: 'README.TXT', kind: 'text', size: '1 KB'}],
};
const DOCS = {
  'Notatki.txt': ['Na weekend', '- naładować Toshibę', '- zgrać zdjęcia z pendrive\'a', '- odpisać Łukaszowi i Żanecie', '- pierogi: kupić twaróg', '', 'Jądro mieści się na dyskietce. Zdjęcia już nie.'],
  'Zakupy.txt': ['Zakupy', '- twaróg, pół kilo', '- mąka', '- cebula', '- ziemniaki', '- pusta płyta CD, na zapas'],
  'Start.txt': ['GemOS 2.0', 'A20: była już włączona', 'Pamięć: 160 MB', 'Ekran: 800 × 600, 32 bity', 'GemFS: 3,1 GB wolne', 'Pulpit po 4 sekundach'],
  'README.TXT': ['GemOS 2.0', 'Włóż płytę, włącz komputer i wybierz dysk. Resztę zrobi instalator.'],
};

let pictures = 0;
const oval = (x, y, a, b) => Array.from({length: 48}, (_, i) => [x + .5 + a * Math.cos(i * Math.PI / 24), y + .5 + b * Math.sin(i * Math.PI / 24)]);
// a cat in a window at night, drawn in Paint
const CAT = (() => {
  const s = new Surface(420, 250, 2), frame = 0xfaf3e3, k = 0x17171c, disc = (x, y, a, b, c) => s.shape([oval(x, y, a, b)], c), poly = (p, c) => s.shape([p], c); s.id = ++pictures;
  s.rect(0, 0, 420, 250, 0xf2b84b); for (let y = 8; y < 200; y += 24) for (let x = (y / 24 | 0) % 2 * 16 + 6; x < 420; x += 32) s.circle(x + 1.5, y + 3.5, 2.5, 0xe5a02e);
  s.rect(78, 14, 264, 186, 0x6d4630); s.rect(84, 20, 252, 180, frame); s.rect(92, 28, 236, 164, grad(28, 192, 0x15264f, 0x2b4180)); disc(270, 74, 30, 30, 0xfff3c4); disc(260, 66, 6, 6, 0xf1dd94); disc(280, 84, 8, 7, 0xf1dd94); disc(268, 92, 3, 3, 0xf1dd94);
  for (const [x, y] of [[108, 44], [131, 70], [158, 40], [186, 62], [215, 38], [222, 92], [150, 98], [112, 106], [312, 42], [316, 112], [196, 112]]) s.circle(x + 1, y + 1, 1.3, 0xffffff);
  for (const [x, y, w, c] of [[96, 150, 44, 0x34406f], [146, 164, 38, 0x2a3563], [256, 158, 46, 0x34406f]]) { poly([[x - 5, y], [x + w / 2, y - 22], [x + w + 5, y]], mix(c, 0, .25)); s.rect(x, y, w, 192 - y, c); } s.rect(306, 146, 22, 46, 0x2a3563);
  for (const [x, y] of [[104, 158], [120, 158], [104, 174], [154, 172], [266, 166], [284, 166], [284, 180], [312, 156], [312, 172]]) s.rect(x, y, 8, 9, 0xffd65c);
  s.rect(206, 28, 8, 164, frame); s.rect(92, 128, 236, 6, frame); s.rect(62, 196, 296, 14, 0x8a5a3c); s.rect(62, 196, 296, 4, 0xa87450); s.rect(70, 210, 280, 4, 0x6d4630);
  for (const m of [0, 1]) { const X = x => m ? 420 - x : x; for (let i = 0; i < 4; i++) poly([[X(40 + i * 14), 10], [X(54 + i * 14), 10], [X(46 + i * 8), 150], [X(56 + i * 5), 222], [X(44 + i * 5), 222], [X(38 + i * 8), 150]], i % 2 ? 0xa3202c : 0xc4303c); }
  s.round(28, 6, 364, 8, 4, 0x6d4630); disc(26, 10, 6, 6, 0x6d4630); disc(394, 10, 6, 6, 0x6d4630);
  disc(176, 172, 25, 27, k); disc(170, 188, 32, 12, k); disc(178, 132, 19, 16, k); poly([[161, 128], [160, 106], [175, 119]], k); poly([[182, 119], [196, 106], [196, 128]], k); poly([[164, 119], [163, 111], [170, 118]], 0xe58bb4); poly([[187, 118], [193, 111], [193, 119]], 0xe58bb4);
  s.stroke([Array.from({length: 27}, (_, a) => [202 + 15 * Math.sin(a / 7), 194 + a])], 9, k); disc(170, 132, 4, 5, 0xb6e36a); disc(186, 132, 4, 5, 0xb6e36a); s.rect(170, 128, 1.5, 9, k); s.rect(186, 128, 1.5, 9, k); s.round(177, 139, 4, 2.5, 1, 0xe58bb4); s.stroke([[[158, 138], [148, 136]], [[158, 141], [148, 142]], [[199, 138], [209, 136]], [[199, 141], [209, 142]]], 1, 0x8d929c);
  poly([[286, 170], [322, 170], [316, 197], [292, 197]], 0xd2603a); s.rect(283, 166, 42, 7, 0xe5774f); for (const x of [284, 296, 312, 326]) { s.stroke([[[304, 168], [x, 132]]], 2, 0x2f7a3e); poly([[x, 120], [x + 8, 132], [x, 144], [x - 8, 132]], 0x3d9a50); s.stroke([[[x, 124], [x, 140]]], 1, 0x7cc48a); }
  return s;
})();
const DESK = (() => { // a desk by the window
  const s = new Surface(432, 288, 2); s.id = ++pictures; s.rect(0, 0, 432, 288, grad(0, 220, 0xbfe3f2, 0xf6e7c9)); s.rect(0, 208, 432, 80, 0xb87f4f); s.rect(0, 208, 432, 7, 0xd6a06c);
  s.round(132, 80, 168, 116, 10, 0x3b4152); s.round(142, 90, 148, 92, 4, grad(90, 182, 0x2f9c95, 0x16505c)); s.shape([[[120, 196], [312, 196], [328, 216], [104, 216]]], 0x575f73); s.shape([[[216, 104], [248, 120], [216, 168], [184, 120]]], 0xffd98a); s.shape([[[216, 104], [216, 168], [184, 120]]], 0xffb45c);
  s.round(344, 156, 44, 56, 7, 0xf3f3f0); s.stroke([[[388, 172], [402, 176], [402, 192], [388, 198]]], 5, 0xf3f3f0); s.stroke([[[60, 208], [60, 120], [92, 84]]], 6, 0x3b4152); s.shape([[[76, 68], [116, 96], [92, 124], [56, 96]]], 0xe2574c); return s;
})();
const ART = {cat: CAT, desk: DESK};

// Windows that open, move and come to the front, the files, the text.
class Desk {
  constructor(g) {
    this.g = g; this.win = {}; this.order = []; this.start = false; this.menu = null; this.halt = null; this.query = ''; this.pick = 0;
    this.folders = Object.fromEntries(Object.entries(FOLDERS).map(([k, l]) => [k, l.map(f => ({...f}))])); this.parents = {home: 'system', Apps: 'system'};
    this.where = 'home'; this.trail = []; this.sel = 'Notatki.txt'; this.filter = null; this.naming = null; this.copied = null; this.photo = FOLDERS.home[3];
    this.texts = {}; this.doc = 'Notatki.txt'; this.lines = DOCS[this.doc].slice(); this.caret = [6, this.lines[6].length]; this.dirty = true; this.back = []; this.on = [];
  }
  t(k) { return T[this.g.lang][k] ?? k; }
  now() { const d = clock(), l = this.g.lang; return {time: d.getHours() + ':' + String(d.getMinutes()).padStart(2, '0'), date: `${DAYS[l][d.getDay()]} ${d.getDate()} ${MONTHS[l][d.getMonth()]}`}; }

  // -- windows
  seen(id) { return this.win[id].open && !this.win[id].mini; }
  top() { return this.order.filter(i => this.seen(i)).pop(); }
  raise(id) { this.order = [...this.order.filter(i => i !== id), id]; }
  openWin(id) { this.start = false; this.menu = null; this.win[id].open = true; this.win[id].mini = false; this.raise(id); }
  closeWin(id) { this.win[id].open = false; }
  zoom(id) { const w = this.win[id]; this.raise(id); if (w.full) { [w.x, w.y, w.w, w.h] = w.full; w.full = null; } else { w.full = [w.x, w.y, w.w, w.h]; [w.x, w.y, w.w, w.h] = this.area; } }
  buttons(id) { return [['close', () => this.closeWin(id)], ['max', () => this.zoom(id)], ['min', () => this.win[id].mini = true]]; }
  grip(id) { const w = this.win[id]; return {down: () => { this.menu = null; this.start = false; this.named(); this.raise(id); w.at = [w.x, w.y]; }, dbl: () => this.zoom(id), drag: (dx, dy) => { if (w.full) return; w.x = Math.max(80 - w.w, Math.min(740, w.at[0] + dx)); w.y = Math.max(0, Math.min(560, w.at[1] + dy)); }}; }
  runs(app) { return !!this.win[app]?.open; }
  acts(app) { return this.runs(app) && this.top() === app; }
  tap(app) { this.start = false; if (this.acts(app)) this.win[app].mini = true; else this.openWin(app); }

  // -- start: programs, and files once something is typed
  openStart() { this.start = !this.start; this.menu = null; this.query = ''; this.pick = 0; }
  found() {
    const q = this.query.trim().toLowerCase(), apps = APPS.filter(a => this.t(a).toLowerCase().includes(q)).map(a => ({name: this.t(a), app: a, kind: 'app'})); if (!q) return apps;
    return [...apps, ...Object.values(this.folders).flat().filter((f, i, l) => f.kind !== 'app' && f.name.toLowerCase().includes(q) && l.findIndex(o => o.name === f.name) === i)].slice(0, 7);
  }
  bye(how) { this.start = false; this.menu = null; this.halt = how; if (how === 'restart') setTimeout(() => { if (this.halt === 'restart') { this.halt = null; this.g.set({}); } }, 1800); }

  // -- files
  list() { const l = this.folders[this.where] ||= [], q = (this.filter || '').toLowerCase(); return q ? l.filter(f => f.name.toLowerCase().includes(q)) : l; }
  go(to, keep = true) { if (to === 'Home') to = 'home'; if (!to || to === this.where) return; if (keep) this.trail.push(this.where); this.where = to; this.filter = null; this.naming = null; this.sel = null; }
  root() { let k = this.where; while (!['home', 'system', 'usb', 'cd'].includes(k)) k = this.parents[k] || 'home'; return k; }
  head() { return this.filter === null ? this.t(this.where) : this.filter || this.t('find'); }
  label(f) { return f.name + (this.naming === f ? '|' : ''); }
  open(f) {
    if (f.kind === 'folder') { if (f.name !== 'Home') this.parents[f.name] ??= this.where; this.openWin('files'); this.go(f.name); } else if (f.kind === 'text') { this.load(f.name); this.openWin('editor'); }
    else if (f.kind === 'image') { this.photo = f; this.openWin('photos'); } else this.openWin(f.app || {pack: 'versions', rich: 'rich'}[f.kind]);
  }
  own() { return this.root() === 'home' || this.where === 'usb'; } // what may be changed
  add(f) { const l = this.folders[this.where], at = f.name.lastIndexOf('.') > 0 ? f.name.lastIndexOf('.') : f.name.length, a = f.name.slice(0, at), b = f.name.slice(at); for (let n = 2; l.some(o => o.name === f.name); n++) f.name = `${a} ${n}${b}`; l.push(f); this.filter = null; this.sel = f.name; return f; }
  newFolder() { if (this.own()) this.rename(this.add({name: this.t('newFolder'), kind: 'folder'})); }
  rename(f) { this.naming = f; this.fresh = true; this.before = f.name; }
  named() { const f = this.naming, b = this.before; this.naming = null; if (!f) return; f.name = f.name.trim() || b; this.sel = f.name; if (f.kind === 'folder' && this.folders[b] && f.name !== b) { this.folders[f.name] = this.folders[b]; delete this.folders[b]; } }
  drop(f) { if (this.own()) { this.folders[this.where] = this.folders[this.where].filter(o => o !== f); this.sel = null; } }
  paste() { if (!this.copied || !this.own()) return; const f = {...this.copied}, at = f.name.lastIndexOf('.'); if (this.folders[this.where].some(o => o.name === f.name)) f.name = at > 0 ? `${f.name.slice(0, at)} ${this.t('copied')}${f.name.slice(at)}` : `${f.name} ${this.t('copied')}`; this.add(f); }
  file(f) { // everything a file answers to
    return {click: () => { if (this.naming !== f) this.named(); this.raise('files'); this.sel = f.name; }, dbl: () => this.open(f), menu: m => {
      this.named(); this.raise('files'); this.sel = f.name; const own = this.own(); this.menu = {x: m[0], y: m[1], items: [['open', '', () => this.open(f)], ...(own ? [['rename', 'F2', () => this.rename(f)]] : []), ['copy', 'Ctrl+C', () => this.copied = f], ...(own ? [null, ['del', 'Del', () => this.drop(f)]] : [])]}; }};
  }
  floor() { return {down: () => { this.menu = null; this.start = false; this.named(); this.raise('files'); this.sel = null; }, menu: m => { this.raise('files'); if (this.own()) this.menu = {x: m[0], y: m[1], items: [['newFolder', '', () => this.newFolder()], ...(this.copied ? [['paste', 'Ctrl+V', () => this.paste()]] : [])]}; }}; }

  // -- the text: paragraphs, broken into rows as wide as the window
  load(name) { if (name === this.doc) return; this.texts[this.doc] = this.lines; this.doc = name; this.lines = this.texts[name] || (DOCS[name] || ['']).slice(); this.caret = [this.lines.length - 1, this.lines.at(-1).length]; this.dirty = false; this.back = []; this.on = []; }
  rows(s, width) {
    const out = []; let y = 0;
    this.lines.forEach((l, p) => { const role = p ? 'body' : 'head', pace = p ? this.m.pace : this.m.head; let from = 0; do { let to = l.length; if (s.widthOf(role, l.slice(from)) > width) { let sp = 0; to = from + 1; while (to < l.length && s.widthOf(role, l.slice(from, to + 1)) <= width) if (l[to++] === ' ') sp = to; if (sp > from) to = sp; } out.push({p, from, to, role, y, pace}); y += pace; from = to; } while (from < l.length); });
    return this.laid = out;
  }
  rowOf([p, c]) { return this.laid.findLast(r => r.p === p && r.from <= c); }
  column(s, r, x) { const l = this.lines[r.p]; let c = r.from; while (c < r.to && s.widthOf(r.role, l.slice(r.from, c + 1)) - s.widthOf(r.role, l[c]) / 2 < x) c++; return c === r.to && r.to < l.length && l[c - 1] === ' ' ? c - 1 : c; }
  keep(word) { if (!word || !this.word) { this.back.push([this.lines.slice(), this.caret]); if (this.back.length > 60) this.back.shift(); this.on = []; } this.word = word; this.dirty = true; }
  undo(a = this.back, b = this.on) { const x = a.pop(); if (x) { b.push([this.lines.slice(), this.caret]); [this.lines, this.caret] = x; this.word = false; this.dirty = true; } }

  // -- keys
  key(k) {
    const top = this.top();
    if (this.halt) { if (this.halt === 'off') this.bye('restart'); return true; }
    if (k === 'Escape') { if (this.menu) this.menu = null; else if (this.start) this.start = false; else if (this.naming) { this.naming.name = this.before; this.named(); } else if (this.filter !== null) this.filter = null; else return false; return true; }
    if (this.start) {
      const l = this.found(), wide = this.query.trim() ? 1 : 2, step = {ArrowDown: wide, ArrowUp: -wide, ArrowRight: 1, ArrowLeft: -1}[k];
      if (step) { if (l[this.pick + step]) this.pick += step; } else if (k === 'Enter') { if (l[this.pick]) this.open(l[this.pick]); } else if (k === 'Backspace') { this.query = this.query.slice(0, -1); this.pick = 0; } else if (k.length === 1) { this.query = (this.query + k).slice(0, 24); this.pick = 0; } else return false; return true;
    }
    return top === 'files' ? this.fileKey(k) : top === 'editor' ? this.textKey(k) : false;
  }
  fileKey(k) {
    const f = this.naming, l = this.list(), i = l.findIndex(o => o.name === this.sel);
    if (f) { if (k === 'Enter') { this.named(); return true; } if (k === 'Backspace') f.name = this.fresh ? '' : f.name.slice(0, -1); else if (k.length === 1) f.name = ((this.fresh ? '' : f.name) + k).slice(0, 22); else return false; this.fresh = false; this.sel = f.name; return true; }
    if (k === 'ArrowDown' || k === 'ArrowUp') { const n = i < 0 ? 0 : i + (k === 'ArrowDown' ? 1 : -1); if (l[n]) this.sel = l[n].name; } else if (k === 'Enter') { if (l[i]) this.open(l[i]); } else if (k === 'F2') { if (l[i] && this.own()) this.rename(l[i]); } else if (k === 'Delete') { if (l[i]) this.drop(l[i]); }
    else if (k === 'Backspace') { if (this.filter) this.filter = this.filter.slice(0, -1); else if (this.filter === null) this.go(this.parents[this.where]); } else if (k.length === 1 && (k !== ' ' || this.filter)) this.filter = ((this.filter || '') + k).slice(0, 14); else return false; return true;
  }
  textKey(k) {
    let [r, c] = this.caret; const L = this.lines, l = L[r];
    if (k.length === 1) { if (l.length > 400) return true; this.keep(k !== ' '); L[r] = l.slice(0, c) + k + l.slice(c); c++; } else if (k === 'Enter') { this.keep(); L.splice(r, 1, l.slice(0, c), l.slice(c)); r++; c = 0; }
    else if (k === 'Backspace') { this.keep(); if (c) { L[r] = l.slice(0, c - 1) + l.slice(c); c--; } else if (r) { c = L[r - 1].length; L[r - 1] += l; L.splice(r, 1); r--; } } else if (k === 'Delete') { this.keep(); if (c < l.length) L[r] = l.slice(0, c) + l.slice(c + 1); else if (L[r + 1] !== undefined) { L[r] += L[r + 1]; L.splice(r + 1, 1); } }
    else {
      this.word = false; const w = this.laid && this.rowOf(this.caret), i = this.laid ? this.laid.indexOf(w) : 0;
      if (k === 'ArrowLeft') { if (c) c--; else if (r) c = L[--r].length; } else if (k === 'ArrowRight') { if (c < l.length) c++; else if (r < L.length - 1) { r++; c = 0; } }
      else if (k === 'ArrowUp' || k === 'ArrowDown') { const n = this.laid[i + (k === 'ArrowUp' ? -1 : 1)]; if (n) { r = n.p; c = this.column(this.s, n, this.s.widthOf(w.role, l.slice(w.from, c))); } } else if (k === 'Home') c = w.from; else if (k === 'End') c = w.to; else return false;
    }
    this.caret = [r, c]; return true;
  }
}
