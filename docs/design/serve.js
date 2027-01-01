const {chromium, devices} = require('playwright'), path = require('path'), http = require('http'), fs = require('fs'), root = path.join(__dirname, 'page');
module.exports = {devices, open: async (view = {viewport: {width: 1440, height: 900}}) => {
  const srv = http.createServer((q, r) => { const f = path.join(root, q.url === '/' ? 'index.html' : q.url.split('?')[0]); if (!fs.existsSync(f)) { r.writeHead(404); return r.end(); } r.writeHead(200, {'content-type': f.endsWith('.html') ? 'text/html; charset=utf-8' : 'text/javascript; charset=utf-8'}); r.end(fs.readFileSync(f)); }).listen(0);
  const b = await chromium.launch(), c = await b.newContext(view), p = await c.newPage(), errs = [];
  p.on('pageerror', e => errs.push(e.message)); p.on('console', m => m.type() === 'error' && !/fonts\.g|ERR_|404/.test(m.text()) && errs.push(m.text()));
  await p.goto(`http://127.0.0.1:${srv.address().port}/`, {waitUntil: 'domcontentloaded'}); await p.waitForFunction(() => (() => { const c = document.querySelector('#desk'); return c.screen && c.screen.clean && !c.screen.queued; })()); await p.waitForTimeout(250);
  return {p, errs, end: async () => { await b.close(); srv.close(); }};
}};
