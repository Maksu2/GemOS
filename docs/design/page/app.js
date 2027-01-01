'use strict';
{
  const $ = q => document.querySelector(q), all = q => [...document.querySelectorAll(q)], css = c => '#' + c.toString(16).padStart(6, '0');
  const g = {lang: 'pl', dark: false, stone: 0, k: 2, paper: null, set(o) { Object.assign(g, o); turn(); }}, canvas = $('#desk'), screen = new Screen(canvas, new Gem(g)), box = $('.stage');
  function turn() {
    for (const i of all('.knobs input')) i.checked = String(g[i.name]) === i.value; const q = STONES[g.stone]; document.documentElement.style.setProperty('--accent', css(q.tint)); document.documentElement.style.setProperty('--glow', css(q.light)); screen.dense(g.k); fit(); screen.redraw(true);
  }
  for (const i of all('.knobs input')) i.onchange = () => { const v = i.value; g.set({[i.name]: v === 'true' ? true : v === 'false' ? false : /^\d$/.test(v) ? +v : v}); };
  const go = name => { screen.desk.scene(name); for (const b of all('.scenes button')) b.setAttribute('aria-pressed', b.value === name); screen.redraw(true); };
  for (const b of all('.scenes button')) b.onclick = e => { go(b.value); if (e.detail) { canvas.dataset.by = 'pointer'; canvas.focus({preventScroll: true}); } }; // a click lets you type at once, a key leaves you in the list

  // what moves by itself: progress bars, and the graphs once a second
  let second = 0, moved = false, halt = null; setInterval(() => { const d = screen.desk, n = Math.floor(Date.now() / 1000), busy = d.busy(); if (busy || moved || n !== second && (d.lives() || n % 60 === 0)) screen.redraw(true); if (halt === 'restart' && !d.halt) go('desktop'); second = n; moved = busy; halt = d.halt; }, 50);

  // the whole screen: the browser's own, or a layer over the page where it refuses
  function fit() {
    const big = document.fullscreenElement === box || box.classList.contains('over'), d = devicePixelRatio || 1, tall = big && innerHeight > innerWidth; if (tall) canvas.dataset.turned = 1; else delete canvas.dataset.turned; // an upright phone shows it lying down
    let k = !big ? 0 : tall ? Math.min(innerHeight / 800, innerWidth / 600) : Math.min(innerWidth / 800, innerHeight / 600); if (Math.floor(k * d / g.k) > 0) k = Math.floor(k * d / g.k) * g.k / d; // whole pixels where there is room
    canvas.style.width = k ? 800 * k + 'px' : ''; canvas.style.height = k ? 600 * k + 'px' : ''; const n = canvas.offsetWidth * d / canvas.width; canvas.style.imageRendering = n > .99 && Math.abs(n - Math.round(n)) < .01 ? 'pixelated' : 'auto';
  }
  const leave = () => { if (document.fullscreenElement) return document.exitFullscreen(); if (!box.classList.contains('over')) return; box.classList.remove('over'); document.body.style.overflow = ''; fit(); $('#full').focus(); };
  $('#full').onclick = () => { const over = () => { box.classList.add('over'); document.body.style.overflow = 'hidden'; fit(); $('#leave').focus(); }; if (box.requestFullscreen) box.requestFullscreen().catch(over); else over(); };
  $('#leave').onclick = leave; addEventListener('keydown', e => { if (e.key === 'Escape' && !e.defaultPrevented) leave(); }); addEventListener('fullscreenchange', fit); addEventListener('resize', fit); turn();
}
