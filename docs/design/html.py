"""writes page/index.html and page/strona.html"""
import re
CALM = open('../calm/html.py').read(); CSS = CALM[CALM.index("CSS = '''") + 9:CALM.index("'''\nSEARCH")]
nb = lambda t: re.sub(r'(?<=[\s(„>])([aiouwzAIOUWZ]) (?=\S)', lambda m: m.group(1) + '&nbsp;', t) # a one-letter word never ends a line
def radio(name, value, body, on=False): return f'<label><input type="radio" name="{name}" value="{value}"{" checked" if on else ""}><span>{body}</span></label>'
def knob(title, cls, items): k = 'k-' + {'Kolor': 'stone', 'Jasność': 'light', 'Język': 'lang', 'Ekran': 'dense'}[title]; return f'<div class="knob {cls}" role="radiogroup" aria-labelledby="{k}"><span id="{k}">{title}</span><div>{"".join(items)}</div></div>'
SC = [('Pulpit', [('desktop', 'Pulpit'), ('start', 'Start'), ('files', 'Pliki i menu')]), ('Programy', [('editor', 'Edytor'), ('rich', 'Rich Text'), ('paint', 'Paint'), ('photos', 'Zdjęcia'), ('terminal', 'Terminal'), ('tasks', 'Zadania'), ('load', 'Wydajność'), ('versions', 'Wersje'), ('settings', 'Ustawienia'), ('computer', 'Ten komputer'), ('log', 'Dziennik')]),
  ('Pytania', [('save', 'Zapisz jako'), ('open', 'Otwórz'), ('question', 'Niezapisane'), ('remove', 'Usuwanie')]), ('Przed i po', [('setup', 'Instalator'), ('boot', 'Start komputera'), ('off', 'Wyłączanie')]), ('Części', [('controls', 'Kontrolki'), ('signs', 'Znaki')])]
scenes = ''.join(f'<div class="group" role="group" aria-label="{t}"><span>{t}</span><div>' + ''.join(f'<button type="button" value="{v}" aria-pressed="{"true" if v == "desktop" else "false"}">{n}</button>' for v, n in l) + '</div></div>' for t, l in SC)
ST = [('Szmaragd', '#0f7c61', '#064a3a'), ('Szafir', '#2c5fd4', '#14357f'), ('Rubin', '#b82753', '#6d0f2f'), ('Ametyst', '#7146bd', '#3f2176'), ('Bursztyn', '#bd7010', '#7a3f05'), ('Onyks', '#414859', '#1c202a')]
P = [knob('Kolor', 'dots', [f'<label title="{n}"><input type="radio" name="stone" value="{i}" aria-label="{n}"{" checked" if not i else ""}><span style="background:linear-gradient({a},{b})"></span></label>' for i, (n, a, b) in enumerate(ST)]), knob('Jasność', 'seg', [radio('dark', 'false', 'Jasny', True), radio('dark', 'true', 'Ciemny')]), knob('Język', 'seg', [radio('lang', 'pl', 'Polski', True), radio('lang', 'en', 'English')]), knob('Ekran', 'seg', [radio('k', 2, 'Full HD', True), radio('k', 1, 'Toshiba')])]
BODY = nb(f'''<main>
  <div class="work">
    <div class="left">
      <header>
        <h1>GemOS 2.0, komplet ekranów</h1>
        <p>Wszystko w twoim ustawieniu: znaki, Hanken, mniejszy tekst, szmaragd. <span class="mouse">To dalej jeden działający pulpit: maluj, zapisuj, zamykaj z niezapisanymi zmianami, przejdź instalator do końca.</span><span class="touch">To dalej jeden działający pulpit, stukaj śmiało.</span></p>
      </header>
      <div class="stage"><canvas id="desk" width="1600" height="1200" tabindex="0" role="application" aria-label="Pulpit GemOS 2.0"></canvas><button id="leave" type="button">Zamknij</button></div>
    </div>
    <div class="side">
      <nav class="scenes" aria-label="Ekrany">{scenes}</nav>
      <form class="knobs" onsubmit="return false">
        {(chr(10) + "        ").join(P)}
        <button id="full" type="button">Pełny ekran</button>
      </form>
    </div>
  </div>
  <section class="site"><h2>Strona</h2><p>Ten sam język co system, z żywym pulpitem na samej górze. W prawdziwej wersji będzie to prawdziwy GemOS, a nie makieta. Przewiń ją w środku.</p><iframe src="strona.html" title="Makieta strony GemOS" loading="lazy"></iframe></section>
  <div class="notes">
    <section><h2>Co jest prawdą</h2>
      <p>Ekrany pokazują to, co GemOS już umie, i cztery rzeczy z planu: wspólne okno otwierania i zapisu, jedne Ustawienia zamiast osobnych programów, zmianę koloru z ciemnym trybem oraz polski i angielski do wyboru.</p>
      <p>Pliki, liczby i dziennik są przykładowe. Szybkość na K6-2 sprawdzę na laptopie, zanim przepiszę pierwszy program.</p></section>
    <section><h2>Co dalej</h2>
      <p>Jeśli przyjmujesz ten komplet, trafia do repo jako wzorzec i zaczynam kod: najpierw próba szybkości na Toshibie, potem kontrolki, potem program po programie.</p>
      <p>Jeśli coś przeszkadza, napisz, na którym ekranie i co. Poprawię, zanim powstanie choć linijka C.</p></section>
  </div>
</main>''')
MORE = '''
.side{display:grid;gap:18px}
.scenes{display:grid;gap:10px}
.group{display:grid;grid-template-columns:78px minmax(0,1fr);gap:0}
.group>span{font-weight:600;font-size:15px;line-height:34px}
.group>div{display:flex;flex-wrap:wrap;gap:6px}
.scenes button{min-height:34px;padding:0 12px;border:0;border-radius:10px;background:var(--soft);font-size:14px;cursor:pointer}
.scenes button:hover{background:var(--line)}
.scenes button[aria-pressed=true]{background:var(--accent);color:#fff;font-weight:600}
.site{margin-top:clamp(28px,3.4vw,48px)}
.site h2{font-size:22px;margin-bottom:8px}
.site p{color:var(--dim);max-width:70ch;margin-bottom:16px}
.site iframe{display:block;width:100%;height:min(780px,86vh);border:1px solid var(--line);border-radius:14px;background:#fff}
@media(max-width:1159px){.side{max-width:640px;margin:20px auto 0}.site{max-width:800px;margin-inline:auto}}
@media(max-width:1159px),(pointer:coarse){.scenes button{min-height:44px;padding:0 14px}.group>span{line-height:44px}}
@media(max-width:430px){.group{grid-template-columns:minmax(0,1fr)}.group>span{line-height:28px}}'''
FONT = '<link rel="preconnect" href="https://fonts.googleapis.com"><link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>\n<link rel="stylesheet" href="https://fonts.googleapis.com/css2?family=Hanken+Grotesk:wght@400;500;600;700&display=swap">'
def page(name, title, search, css, body, scripts): open(f'page/{name}', 'w').write(f'<!DOCTYPE html>\n<html lang="pl">\n<head>\n<meta charset="utf-8">\n<meta name="viewport" content="width=device-width, initial-scale=1">\n<title>{title}</title>\n<meta name="claude:search" content="{search}">\n{FONT}\n<style>\n{css}\n</style>\n</head>\n<body>\n{body}\n' + ''.join(f'<script src="{f}.js"></script>\n' for f in scripts) + '</body>\n</html>\n')
SCRIPTS = ['font', 'engine', 'icons', 'content', 'look', 'words', 'apps', 'sheets']
page('index.html', 'GemOS 2.0, komplet ekranów', 'The complete set of screens for GemOS 2.0, a hobby desktop operating system: one working desktop with files, editor, rich text, paint, photos, terminal, task manager, versions, settings, log, dialogs, installer and start-up, plus a sheet of controls, a set of icons and a website mock-up. UI design, desktop OS concept, design system.', CSS.replace('Inter,system-ui', "'Hanken Grotesk',system-ui") + MORE, BODY, SCRIPTS + ['app'])

SITE = nb('''<header class="top"><a class="brand" href="#start"><i data-sign="gem"></i>GemOS</a><nav><a href="#programy">Programy</a><a href="#srodek">W środku</a><a href="#instalacja">Instalacja</a><a href="#start">GitHub</a></nav><span class="lang"><b>PL</b> EN</span></header>
<main>
  <section class="hero" id="start">
    <h1>System operacyjny pisany od zera</h1>
    <p>GemOS działa na laptopie z 1998 roku, w oknie na twoim komputerze i w tej przeglądarce.</p>
    <div class="go"><a class="main" href="#live">Wypróbuj tutaj</a><a href="#instalacja">Pobierz 2.0</a></div>
    <canvas id="live" width="1600" height="1200" tabindex="0" role="application" aria-label="GemOS na żywo"></canvas>
  </section>
  <section class="apps" id="programy">
    <h2>Programy na co dzień</h2>
    <ul>
      <li><i data-icon="files"></i><h3>Pliki</h3><p>Dysk, pendrive i płyta w jednym oknie.</p></li>
      <li><i data-icon="editor"></i><h3>Edytor</h3><p>Do notatek i list zakupów. Pyta, zanim coś przepadnie.</p></li>
      <li><i data-icon="rich"></i><h3>Rich Text</h3><p>Osiem krojów, polskie litery i zwykłe pliki RTF.</p></li>
      <li><i data-icon="paint"></i><h3>Paint</h3><p>Pędzel, kształty i wiadro. Zapisuje PNG i BMP.</p></li>
      <li><i data-icon="photos"></i><h3>Zdjęcia</h3><p>PNG i JPEG prosto z pendrive'a, z powiększaniem i obrotem.</p></li>
      <li><i data-icon="tasks"></i><h3>Zadania</h3><p>Pokazuje, co zajmuje procesor, pamięć i dysk.</p></li>
    </ul>
  </section>
  <section class="inside" id="srodek">
    <div><h2>Własny od pierwszego sektora</h2><p>Bez Linuksa, bez GRUB-a i bez biblioteki C. Loader, jądro, system plików, sterowniki i programy powstały dla GemOS.</p></div>
    <dl>
      <div><dt>Loader</dt><dd>Aktualizuje się razem z systemem, a poprzedni zostaje w zapasie.</dd></div>
      <div><dt>Jądro</dt><dd>32 bity, procesor od Pentium wzwyż, pulpit już przy 11 MB pamięci.</dd></div>
      <div><dt>GemFS</dt><dd>Własny system plików. Przerwany zapis zostawia starą treść nietkniętą.</dd></div>
      <div><dt>Sterowniki</dt><dd>Dyski ATA, płyty, dyskietki, USB, klawiatura, mysz i ekran.</dd></div>
    </dl>
  </section>
  <section class="get" id="instalacja">
    <h2>Zainstaluj w trzech krokach</h2>
    <ol><li><h3>Nagraj płytę</h3><p>Obraz ISO ma 3 MB.</p></li><li><h3>Włącz z niej komputer</h3><p>Instalator otworzy się sam.</p></li><li><h3>Wybierz dysk</h3><p>Resztę zrobi GemOS.</p></li></ol>
    <div class="go"><a class="main" href="#instalacja">Pobierz płytę</a><a href="#instalacja">Dla Maca, Windowsa i Linuksa</a><a href="#instalacja">Aktualizacja na pendrive</a></div>
    <p class="small">Dla Maca, Windowsa i Linuksa GemOS przychodzi z programem, który uruchamia go w oknie. Dysk komputera zostaje nietknięty.</p>
  </section>
</main>
<footer><span><i data-sign="gem"></i>GemOS 2.0, licencja MIT</span><span>gemos.maksu.online</span></footer>''')
SITECSS = ''':root{--deep:#064a3a;--green:#0b7a5e;--top:#0f7c61;--ink:#16211d;--dim:#55625d;--soft:#eff4f2;--mint:#bfe9da}
*{box-sizing:border-box;min-width:0}html{scroll-behavior:smooth;scroll-padding-top:72px}
body{margin:0;background:#fff;color:var(--ink);font:400 17px/1.55 'Hanken Grotesk',system-ui,sans-serif;overflow-x:clip}
h1,h2,h3,p,dl,dd,ul,ol{margin:0;padding:0}ul,ol{list-style:none}a{color:inherit}h1,h2{letter-spacing:-.025em;line-height:1.06;text-wrap:balance}
:focus-visible{outline:3px solid #7fd8ba;outline-offset:3px}i svg{display:block;width:100%;height:100%}
.top{position:sticky;top:0;z-index:3;display:flex;align-items:center;gap:28px;padding:12px max(18px,calc((100% - 1180px)/2));background:var(--top);color:#fff}
.top a{text-decoration:none}.brand{display:flex;align-items:center;gap:9px;font-weight:700;font-size:20px}.brand i{width:24px;height:24px}
.top nav{display:flex;gap:4px;margin-left:auto}.top nav a{padding:9px 13px;border-radius:9px;font-weight:500}.top nav a:hover{background:rgb(255 255 255/.13)}.lang{color:var(--mint)}.lang b{color:#fff}
.hero{background:linear-gradient(var(--top),var(--deep));color:#fff;text-align:center;padding:clamp(36px,6vw,76px) 18px 0;overflow:hidden}
.hero h1{font-size:clamp(38px,6.4vw,76px);font-weight:700;max-width:14ch;margin:0 auto}
.hero p{margin:18px auto 0;max-width:46ch;font-size:clamp(17px,1.7vw,21px);color:#e2f4ed}
.go{display:flex;flex-wrap:wrap;gap:12px;margin-top:26px}.hero .go{justify-content:center}
.go a{display:inline-flex;align-items:center;min-height:48px;padding:0 22px;border-radius:12px;font-weight:600;text-decoration:none;background:var(--soft);color:var(--ink)}.go a:hover{filter:brightness(.95)}
.go .main{background:var(--green);color:#fff}.hero .go a{background:rgb(255 255 255/.14);color:#fff}.hero .go .main{background:#fff;color:var(--deep)}
#live{display:block;width:min(100%,860px);height:auto;margin:clamp(28px,4vw,52px) auto 0;border-radius:16px 16px 0 0;box-shadow:0 0 0 7px rgb(255 255 255/.12),0 30px 80px rgb(0 20 15/.5);cursor:none;touch-action:pan-y pinch-zoom}#live[data-by]{outline:none}
.apps,.get{max-width:1180px;margin:0 auto;padding:clamp(48px,7vw,96px) 18px}h2{font-size:clamp(28px,3.8vw,46px)}
.apps ul{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:clamp(26px,3.6vw,48px);margin-top:clamp(28px,4vw,52px)}
.apps i{display:block;width:44px;height:44px;margin-bottom:12px}h3{font-size:20px;line-height:1.3}.apps p,.get li p{color:var(--dim);margin-top:4px}
.inside{background:var(--deep);color:#fff;padding:clamp(48px,7vw,96px) max(18px,calc((100% - 1144px)/2));display:grid;grid-template-columns:minmax(0,5fr) minmax(0,6fr);gap:clamp(28px,5vw,80px)}
.inside p{margin-top:18px;color:var(--mint);font-size:19px}dl{display:grid;gap:22px}dt{font-weight:700;font-size:20px}dd{color:#d6efe6;margin-top:2px}
.get ol{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:22px;margin-top:clamp(24px,3.4vw,44px);counter-reset:n}.get li{background:var(--soft);border-radius:16px;padding:22px;counter-increment:n}.get li::before{content:counter(n);display:block;font-weight:700;font-size:34px;line-height:1;color:var(--green);margin-bottom:14px}
.small{color:var(--dim);font-size:15px;margin-top:18px;max-width:64ch}
footer{display:flex;flex-wrap:wrap;gap:10px 24px;justify-content:space-between;padding:22px max(18px,calc((100% - 1144px)/2));background:var(--soft);font-weight:500}footer span{display:flex;align-items:center;gap:8px}footer i{width:18px;height:18px;color:var(--green)}
@media(max-width:860px){.apps ul{grid-template-columns:repeat(2,minmax(0,1fr))}.inside{grid-template-columns:minmax(0,1fr)}.get ol{grid-template-columns:minmax(0,1fr)}}
@media(max-width:620px){.top{flex-wrap:wrap;gap:2px 16px;padding-bottom:6px}.top nav{order:3;width:100%;margin:0 -13px;justify-content:space-between}.top nav a{padding:9px 10px;font-size:15px}.lang{margin-left:auto}.apps ul{grid-template-columns:minmax(0,1fr)}#live{border-radius:8px 8px 0 0}html{scroll-padding-top:104px}}
@media(prefers-reduced-motion:reduce){html{scroll-behavior:auto}}'''
page('strona.html', 'GemOS', 'A mock-up of the website of GemOS, a hobby operating system written from scratch: a live desktop, its programs, what is inside and how to install it.', SITECSS, SITE, SCRIPTS + ['strona'])
