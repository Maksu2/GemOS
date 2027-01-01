'use strict';
{
  // the page uses the system's own signs, and a live desktop
  const css = c => '#' + c.toString(16).padStart(6, '0'), svg = (name, fill) => { const n = 'http://www.w3.org/2000/svg', e = document.createElementNS(n, 'svg'); e.setAttribute('viewBox', '0 0 64 64'); e.setAttribute('aria-hidden', 'true'); for (const d of SIGN[name]) { const p = document.createElementNS(n, 'path'); p.setAttribute('d', d); p.setAttribute('fill', fill); p.setAttribute('fill-rule', 'evenodd'); e.append(p); } return e; };
  for (const i of document.querySelectorAll('[data-sign]')) i.append(svg(i.dataset.sign, 'currentColor')); for (const i of document.querySelectorAll('[data-icon]')) i.append(svg(i.dataset.icon, css(HUE[i.dataset.icon][1])));
  const g = {lang: 'pl', dark: false, stone: 0, k: 2, paper: null, set(o) { Object.assign(g, o); screen.redraw(true); }}, screen = new Screen(document.querySelector('#live'), new Gem(g)); screen.dense(2); screen.redraw(true); let moved = false; setInterval(() => { const busy = screen.desk.busy(); if (busy || moved || screen.desk.lives()) screen.redraw(true); moved = busy; }, 50);
}
