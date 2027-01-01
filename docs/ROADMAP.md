# GemOS — roadmapa

Stan na 1 stycznia 2027: [2.0](#20--wygląd-od-zera) jest na `main`, działa na Toshibie i idzie do wydania. Zawiera też poprawki z 1.1.1, które nie miało osobnego wydania. Zastępuje kolejność prac z [audytu](AUDIT-2026-09.md) (§8.2): jego etapy 0–5 są zrobione. Każdy etap dostaje przed startem osobny, szczegółowy plan i rusza dopiero po akceptacji autora.

## Dokąd idziemy

**GemOS 1.0** to system do codziennych drobnych rzeczy na Toshibie Satellite 2060CDS i na typowym PC z lat 1995–2002 (Pentium albo K6, od 16 MB RAM, karta VBE, dysk IDE). Da się na nim:

- pisać teksty z polskimi literami, także z formatowaniem;
- rysować;
- oglądać zdjęcia przyniesione na pendrivie;
- zarządzać plikami i programami;
- aktualizować system i aplikacje z pendrive'a;
- normalnie wyłączyć komputer.

To wszystko jest w 1.1. Dokąd dalej, mówi [lista dużych kroków](#duże-kroki-do-wyboru). Reszta pomysłów czeka w poczekalni.

## Jak pracujemy

Każdy etap przechodzi ten sam cykl:

1. **Plan etapu.** Cel w jednym zdaniu, zakres, czego nie robimy i lista do sprawdzenia na Toshibie. Kod powstaje dopiero po akceptacji autora.
2. **Kod i testy w QEMU.** Jedna gałąź i jeden PR na etap. Testy w harnessie i CI, z testem aktualizacji z poprzedniej wersji.
3. **Wydanie.** Merge, potem tag `vX.Y.0`, który pushuje autor. CI publikuje wydanie z paczką `GemOS-*.gpk`.
4. **Toshiba.** Paczkę kopiujemy na pendrive (FAT), potem Version Manager, Update, restart i lista kontrolna etapu.
5. **Poprawki.** To, co wyjdzie na sprzęcie, trafia do `X.Y.1`: tylko poprawki, bez nowych funkcji.
6. **Przegląd roadmapy.** Odhaczamy etap, sprawdzamy kolejność i patrzymy na poczekalnię.

Zasady:

- **Jeden etap naraz.** Pomysł, który wpadnie w trakcie, trafia do poczekalni, nie do bieżącego etapu. Wyjątek: sprzęt wymusi zmianę (jak martwy napęd CD w 0.3). Wtedy zmieniamy roadmapę jawnie, tu.
- **Fundament razem z pierwszą aplikacją, która go potrzebuje.** Nie budujemy nic na zapas: płótno powstaje razem z Paintem, dekodery razem z przeglądarką zdjęć.
- **Uniwersalnie.** System sam wykrywa sprzęt i rozmiary. Toshiba jest przypadkiem testowym, a nie specyfikacją.
- **Aktualizacja zawsze działa.** Dysk poprzedniej wersji aktualizuje się przez USB i zachowuje pliki użytkownika. CI sprawdza to przy każdym etapie.
- **Własny kod.** Żadnych bibliotek z zewnątrz; dozwolone są tylko `core` i `alloc` z toolchainu Rust. Formaty (PNG, JPEG, BMP) piszemy sami.

## Gdzie jesteśmy

| Wersja | Co przyniosła |
|---|---|
| 0.1 (27.11) | fundament z audytu: boot, pamięć z E820, współbieżność, GemFS v3, pulpit, Terminal, edytor, Files w Ruście; wydania na QEMU |
| 0.2 (28.11) | zmiana rozmiaru okien, maksymalizacja, Files z kopiowaniem i usuwaniem, edytor z zaznaczaniem, schowkiem i cofaniem |
| 0.3 (29.11) | dysk systemowy, paczki GPK i Version Manager, instalacja z płyty, pendrive USB (OHCI), kod i586, ekrany 16/24 bpp. **Pierwszy start na Toshibie (30.11).** |
| 0.4 (30.11, PR #17) | cały RAM do 2 GB, `malloc` i Rust `alloc` w programach, pliki do 2 GB, dyski do 128 GiB, GemFS rośnie w wolne miejsce |
| 0.5 (3.12) | płótno, czyli okno z własnymi pikselami, i Paint |
| 0.6 (3.12) | pendrive w Files, własne dekodery PNG i JPEG, przeglądarka zdjęć |
| 0.7 (3.12) | wyłączanie przez ACPI i APM, Menedżer zadań, informacje o sprzęcie, zegar, tapeta, log startu na dysku |
| 0.8 (3.12) | polskie litery: klawiatura, UTF-8 w plikach i nazwach |
| 0.9 (3.12) | Rich Text jako osobna paczka z ośmioma fontami; w 0.9.1 UHCI, huby i płyta bez emulacji dyskietki |
| 1.0-rc1 (3.12) | kopiowanie w tle z anulowaniem, rysowanie pasami |
| 1.1 (11.12, PR #18 i #20) | dolny pasek zadań, Start, płaskie okna i nowe ikony |

Na Toshibie w grudniu działała wersja 1.0 albo nowsza. Punkty „Na Toshibie” z etapów 0.7–1.1 nie mają jeszcze zapisanych wyników.

## 2.0 — wygląd od zera

**Cel:** cały system w nowym, spokojnym wyglądzie, po polsku i angielsku. Wzorzec to [makiety przyjęte przez autora](design/README.md).

**Stan (1 stycznia 2027):** gotowe, po testach w QEMU. Autor zainstalował 2.0 na Toshibie: działa i wygląda dobrze. Zrobione: pulpit, wszystkie programy, Ustawienia, instalator, polski i angielski, jeden schowek i arkusze Otwórz/Zapisz. Jak to działa, opisuje [INTERFACE.md](INTERFACE.md).

**Inaczej niż w planie:** kontrolki rysuje i podświetla jądro, ale programy same układają swoje okna; osobnego silnika układu nie ma.

**Uwagi z Toshiby:** start trwa długo, a w jego trakcie na ekranie są surowe logi. Ekran startu z klejnotem i bieżącym krokiem był w planie 2.0 i nie powstał; jest pierwszy w [poczekalni](#poczekalnia).

Nowa strona (jedna, z GemOS-em działającym w przeglądarce) czeka: autor woli najpierw zrobić system bardziej użytecznym.

## 1.1.1 — poprawki

**Cel:** Toshiba startuje z pendrive'em w porcie, litery nie mają dziur, a CI pilnuje wszystkiego, co już działa.

**Zakres:**

- **Loader** nie czeka w nieskończoność na kontroler klawiatury, naprawdę sprawdza A20 i pisze nazwę każdego kroku, zanim go zacznie.
- **Loader jedzie z aktualizacją.** Do tej pory paczka podmieniała tylko jądro. Nowy loader trafia obok starego i przełącza się jednym zapisem ([PACKAGES.md](PACKAGES.md#the-loader)). Shift przy starcie uruchamia poprzedni.
- **Dysk** działa dalej po sektorze, którego nie da się odczytać. Wcześniej jeden taki sektor blokował go do restartu.
- **Pierwsze kliknięcia** po starcie nie giną. Zegar zapychał kolejkę zdarzeń, gdy start trwał dłużej niż 2,5 sekundy.
- **Zegar w QEMU** nie zwalnia, gdy jądro na coś czeka. Szukanie pendrive'a za dwoma hubami trwało przez to kilkanaście sekund i czasem się nie udawało, teraz trwa ćwierć sekundy. Znalazł to nowy test w CI.
- **Litery** z nachodzących na siebie kresek (A, D, K, t, 4 i inne) nie mają już szpar na złączach, a w Terminalu i edytorze przy 800×600 wracają poprzeczki w „t”, „f” i „z”.
- **Testy** dziewięciu funkcji, uruchamiane dotąd ręcznie, chodzą w CI, a z nimi aktualizacja z 1.0.0-rc1 i z 1.1.0.

**Na Toshibie, jeszcze na starej wersji:** zdjęcia trzech ekranów.

1. Start z pendrive'em w porcie: ekran, na którym staje.
2. Hardware Info: sygnatura procesora (CPUID) i lista PCI.
3. Log Viewer, linie `[GFX] Frames`: ile trwa rysowanie.

**Na Toshibie, po aktualizacji:**

1. Start bez pendrive'a, pendrive podłączony na pulpicie, Version Manager → Update, pendrive wyjęty, restart.
2. Log Viewer: `[BOOT] New loader in sector 8160`. Jeszcze jeden restart, po nim `[BOOT] Loader revision 2 from sector 8160`.
3. Start z pendrive'em w porcie. Gdyby stanął: zdjęcie ekranu, a potem start z Shiftem.
4. Pliki są na miejscu, w literach D i A nie ma szpar, a „t” w Terminalu nie wygląda jak „l”.

## Duże kroki do wyboru

Autor wybiera po 1.1.1. Kolejność poniżej to propozycja.

1. **Pliki w obie strony.** Zapis na pendrive prosto z Files i szybszy zapis na dysk. Dziś z Toshiby nie da się wynieść tekstu, rysunku ani logu. Skopiowanie 1 MB z pendrive'a to 262 polecenia FLUSH CACHE (pomiar w QEMU, 21.12), a wystarczą trzy albo cztery na plik.
2. **Sieć.** Strony tekstowe po zwykłym HTTP; niektóre portale robi się specjalnie dla starych komputerów. Potrzebny adapter USB–Ethernet albo karta CardBus i sterownik. Prototyp (RTL8139 w QEMU, DHCP, pobranie pliku) leży na gałęzi `codex/1.2-network`. Używa biblioteki lwIP, więc przed etapem autor decyduje: wyjątek od zasady „własny kod” czy własny stos.
3. **Programowanie w GemOS.** Własny prosty język z rysowaniem, klawiszami i plikami, uruchamiany z edytora.
4. **Dźwięk i gra.** Najpierw głośniczek PC, potem karta zgodna z Sound Blasterem; do tego mała własna gra.

## Etapy zrobione

Zakres i decyzje z planów, dla pamięci.

### 0.5 — Płótno

**Cel:** program rysuje piksele we własnym oknie. Pierwsza aplikacja to Paint.

**Zakres:**

- **Okno z buforem pikseli** w pamięci programu. Jądro przenosi na ekran tylko zmieniony prostokąt (32/24/16 bpp, częściowe klatki jak dziś). Dziś okno graficzne przyjmuje najwyżej 192 polecenia rysowania i nie ma pikseli.
- **Zdarzenia do rysowania i gier:** klawisze w oknie graficznym (wciśnięcie i puszczenie), ruch myszy i zegar do animacji.
- **Rysowanie w SDK C i Rust:** linie, prostokąty, elipsy, wypełnianie, kopiowanie obrazków i tekst fontem systemowym w buforze.
- **BMP:** odczyt i zapis 24-bitowy, otwiera się na Macu.
- **Paint:**
  - narzędzia: pędzel, gumka, linia, prostokąt, elipsa, wiadro;
  - kolory: paleta i wybór koloru, do tego grubość;
  - cofanie;
  - pliki: nowy, otwórz, zapisz BMP;
  - Files otwiera `.bmp` w Paincie.

**Nie teraz:** JPEG i PNG (0.6), warstwy, zaznaczanie i przycinanie.

**Gotowe, gdy** harness narysuje myszą kształty w Paincie i zapisze BMP, a host porówna piksele. Paint ma też otworzyć BMP zrobiony na hoście.

**Na Toshibie:** rysowanie nadąża za ręką na K6-2 przy 800×600, a zapisany obrazek otwiera się po restarcie.

### 0.6 — Zdjęcia

**Cel:** zdjęcia z pendrive'a trafiają do GemOS i dają się wygodnie oglądać.

**Zakres:**

- **Pendrive w Files.** Cały FAT, z podkatalogami i długimi nazwami, i kopiowanie na GemFS. Pendrive dalej tylko do odczytu.
- **Własne dekodery:**
  - PNG, z własnym inflate;
  - JPEG baseline. Progresywny JPEG: decyzja w planie etapu.
  - Duże zdjęcia dekodujemy od razu w zmniejszeniu (1/2–1/8), bo 12 Mpix na K6-2 w pełnym rozmiarze to minuty.
- **Przeglądarka zdjęć:** dopasowanie do okna, powiększenie, poprzednie i następne w folderze, obrót o 90°.
- **Paint** otwiera PNG i JPEG i zapisuje PNG.
- **Nazwy z polskimi literami** z pendrive'a do etapu 0.8 dostają litery bez ogonków.

**Nie teraz:** zapis na pendrive, UHCI i huby (0.9.1) oraz HEIC z iPhone'a.

**Na Toshibie:** folder zdjęć z Maca kopiuje się z pendrive'a, a zdjęcie z aparatu otwiera się w rozsądnym czasie.

### 0.7 — Laptop na co dzień

**Cel:** GemOS zachowuje się na laptopie jak dorosły system.

**Zakres:**

- **Porządne wyłączanie:** ACPI (stan S5 z tablic BIOS-u), z APM jako zapasem dla starszych BIOS-ów i ekranem ręcznego wyłączenia.
- **Menedżer zadań:** procesy, pamięć każdego z nich, zakończenie procesu, zajętość RAM-u i dysku.
- **Informacje o systemie:** procesor, RAM, karta i tryb grafiki, dyski i urządzenia PCI. To pomoże też z „uniwersalnie”, bo widać, czego GemOS nie zna.
- **Ustawienia:** ręczna data i godzina oraz tapeta z obrazka. Po utracie ustawień CMOS zegar można ustawić ponownie.
- **Log na dysku:** jeden plik ostatniego startu do 16 KiB, do diagnozy prawdziwego sprzętu bez kabla szeregowego.

**Na Toshibie do sprawdzenia:** czy jej BIOS obsługuje wyłączenie przez ACPI S5 lub APM.

### 0.8 — Polskie litery

**Cel:** ą ę ś ć ż ź ł ó ń działają wszędzie.

**Zakres:**

- klawiatura w układzie polskim programisty (AltGr);
- UTF-8 w plikach tekstowych i nazwach na GemFS;
- siatka konsoli ze znakami spoza ASCII (dziś rysuje tylko 0x21–0x7E);
- edytor, Terminal i Files;
- długie nazwy FAT przy kopiowaniu z pendrive'a.

Czcionka konsoli startowej z BIOS-u zostaje bez ogonków. Zasady nazw, limity
i zgodność opisuje [UTF-8 w GemOS](UTF8.md).

### 0.9 — Edytor z formatowaniem

**Cel:** wraca projekt wstrzymany 28.11. Decyzje, które już zapadły:

- nowa aplikacja w Ruście obok obecnego edytora;
- pasek u góry;
- 8 fontów, rozmiary 5–100;
- pogrubienie, kursywa, przekreślenie i reszta stylów;
- zapis do podzbioru RTF.

Fonty leżą jako pliki na GemFS, a nie w jądrze, więc dawny limit dyskietki go nie dotyczy. Potrzebuje płótna z 0.5 i polskich liter z 0.8. [Instalacja i podzbiór RTF](RICH-TEXT.md).

### 0.9.1 — Sprzęt szerzej

**Cel:** USB i dyski działają na typowym PC z epoki, nie tylko na kontrolerach jak w Toshibie.

**Zakres:**

- UHCI: Intel i VIA, czyli większość ówczesnych PC; QEMU go ma.
- Huby USB.
- Płyta instalacyjna bez emulacji dyskietki (niżej, „Ograniczenia”).
- Reszta według tego, co pokażą Informacje o systemie z 0.7 na maszynach, które znajdziemy.

[Limity USB, rozruch płyty i testy](HARDWARE-091.md).

### 1.0 — stabilizacja i wydanie

- **Kandydat 1.0.0-rc1:** operacje GemFS w tle, anulowanie kopiowania i podział renderowania na pasy. [Konfiguracje, aktualizacja, kopia i checklisty](STABILITY-RC.md).
- **Wydajność na K6-2.**
- **Porządek w dokumentacji.**
- **Pierwsze wydanie bez dopisku „test”.**

### 1.1 — redesign interfejsu

**Status:** wydane 11 grudnia jako 1.1.0. Wygląd 1.1 zastąpiło 2.0.

**Cel:** ujednolicić interfejs GemOS wokół dolnego paska zadań i czytelnych, płaskich okien na DSTN 800×600, z tym samym układem w pozostałych trybach.

**Wzorzec wyglądu:** załączona makieta HTML „GemOS 1.1 Redesign”. Przy rozbieżności z opisem albo planem pierwszeństwo ma wygląd ekranów GemOS wynikający z HTML i CSS w widoku 1:1, w tym wymiary, kolory, typografia, odstępy i stany kontrolek. Ikony aplikacji tworzą autorski, odrębny zestaw spójny z tym układem. Otoczenie prezentacji, symulacja DSTN oraz przykładowe dane nie są częścią interfejsu systemu. Funkcje korzystają z rzeczywistych danych GemOS.

#### Kolejność wdrożenia

1. **Pasek zadań i Start.** Usunąć górny pasek i zastąpić dock paskiem o wysokości 44 px. Obszar roboczy zaczyna się w `y=0`. Start ma 44×36 px, przypięta aplikacja bez okna ma 40×36 px. Przyciski okien mają wysokość 36 px, przerwę 3 px, szerokość 38–150 px i tytuł od 76 px. Klik aktywnego okna minimalizuje je, klik innego przełącza fokus lub przywraca. Gdy zabraknie miejsca, dostęp do każdego okna zachowa przewijana myszą i klawiaturą lista przycisków o minimalnej szerokości 38 px. Zegar i data z RTC oraz wskaźnik USB nie odpytują nośnika podczas rysowania. Zmiany odświeżają sam zasobnik. Start (420×444 px) ma wyszukiwanie, siatkę 4×3 z dostępem do zainstalowanych paczek, faktycznie otwarte ostatnie pliki, Restart i Shut down. Esc i klik poza panelem zamykają go. `Install GemOS` pojawia się w trybie instalacji. Wyszukiwanie obejmuje aplikacje i listę Recent. Recent przechowuje krótką listę z bieżącej sesji.
2. **Okna i wspólne kontrolki.** Ramka 1 px, promień 10, tytuł 34 px, opcjonalna belka poleceń 44 px. Aktywność różnicują jednocześnie belka, ramka, tekst i ikona. Zaokrąglenia użyją masek policzonych przy starcie dla obu skal. Podstawa przy rogach będzie odtwarzana także w klatkach częściowych, a antyaliasing dotyczy wyłącznie krawędzi maski. Interfejs nie stosuje animacji, gradientów, rozmycia, przezroczystości powierzchni ani cieni. Wszystkie wymiary przechodzą przez `ui_scale`. Rozmiary tekstu bierzemy z HTML, w tym 12 px dla daty i pomocniczych etykiet w Files, a rasteryzacja fontu pozostaje w skali szarości. Jądro i SDK Rust współdzielą specyfikację i obliczanie geometrii ghost, pill, list, separatorów i menu. Kontrolki na płótnie korzystają z tych samych wymiarów, stanów i kolorów.
3. **Files jako pierwsza migracja.** Wdrożyć Back/Up, ścieżkę, New folder, panel Places/Drives, tabelę Name/Type/Size i pasek stanu. USB i CD mają być dostępne w panelu wtedy, gdy istnieje rzeczywista ścieżka obsługi danego nośnika. Rozmiar pochodzi z danych systemu plików. Menu zachowuje uprawnienia, obsługuje Open, Open with Paint i Set as wallpaper dla pasujących plików oraz Rename, Copy i Delete tam, gdzie są dozwolone. Zachować obsługę schowka i anulowania kopiowania z 1.0 RC.
4. **Migracja pozostałych aplikacji.** Rich Text dostaje New/Open/Save, listę fontów i rozmiaru oraz B/I/U/S. Paint dostaje New/Open/Save/Undo, kapsułę narzędzi, listę grubości i próbki kolorów z przyciskiem własnego koloru. Photos, Text Editor, Terminal, Version Manager i Log Viewer używają wspólnej belki i kontrolek. Menu aplikacji trafiają do ich okien. Task Manager dostaje zakładki Processes/Performance w kapsule oraz większy wykres wybranego zasobu po prawej. Źródła danych pozostają te same. Transfer ATA nadal jest pokazywany w KiB/s, zajętość GemFS osobno.

#### Decyzje techniczne do akceptacji

- **Paleta RGB565.** Obowiązują kolory z HTML, w tym `hover #DCD8CF`, `chrome-off #D5D1C8` i `edge #2F2D29`. Sprawdzać stykające się powierzchnie po kwantyzacji sterownika. Dla par `hover / chrome-off` i `edge / desk` różnica spada poniżej 8 w co najmniej jednym kanale. Wynik należy udokumentować wraz ze zrzutem 16 bpp. Ewentualna korekta makiety wymaga osobnego uzgodnienia.
- **Okna tekstowe i ABI.** Najpierw przenieść istniejące menu obsługiwane przez jądro do okna. Terminal i Text Editor używają opcjonalnie syscalla `SYS_window_actions` do rejestrowania poleceń w menu „⋯”. Akcje używają istniejącego zdarzenia menu, a aplikacje spoza tego etapu zachowują dotychczasowe ABI. Siatka tekstowa zachowuje geometrię klienta właściwą dla wysokości nowej ramki. W Files dane rozmiarów będą miały osobny zgodny odczyt, jeśli stary rekord katalogu nie wystarczy. Format GemFS, GPK i bootloader pozostają dotychczasowe.
- **Koszt odświeżania.** Zmiana aktywnego obszaru hover odświeża co najwyżej poprzedni i nowy prostokąt. Szerokość tytułu jest buforowana i zmienia się przy otwarciu, zamknięciu, zmianie tytułu lub układu paska. Zachować pasy renderowania i istniejące oczekiwanie na dysk w tle z RC. Propozycja: tryb automatycznego przeciągania obrysem przenieść do poczekalni do czasu pomiaru na fizycznej Toshibie. W pierwszym przebiegu zachować obecne przeciąganie i zmianę rozmiaru.

#### Weryfikacja

- Przepisać smoke pod dolny pasek. Sprawdzić mysz i klawiaturę, zamykanie Start, pomijanie niedostępnych aplikacji, ukrywanie tytułów przy wielu oknach, minimalizację, przywracanie i geometrię obszaru roboczego. Potwierdzić, że hover i zegar nie powodują pełnych klatek, a częściowy render odsłoniętych rogów zgadza się pikselowo z pełnym. W macierzy `--bpp 16` raportować pary sąsiednich kolorów, które nie osiągają różnicy 8 poziomów na kanał, z podaniem rzeczywistych wartości.
- Uruchomić pełną macierz QEMU, w tym 800×600/16 i 32 bpp, skalę 2, `make check-cpu`, przekrojowe scenariusze aplikacji i aktualizację z 1.0 RC przez FAT32/OHCI. Porównać RAM przed i po w tych samych profilach i zachować zrzuty rzeczywistych ekranów. Aktualizacja ma zachować MBR, Stage 1/2, pliki i zainstalowany Rich Text z fontami. Opisać zmiany w AGENTS.md i dokumentacji po implementacji.
- Na fizycznej Toshibie sprawdzić czytelność belki, ikon i zaznaczeń na DSTN, kliknięcia i klawisze, zmianę fokusu, przewijanie, menu w Files oraz rozpoznanie pendrive’a podłączonego po starcie z HDD. Do próby aktualizacji użyć kopii dysku. Znany problem startu Stage 2 z podłączonym USB pozostaje osobnym zadaniem.

## Ograniczenia, o których pamiętamy

- **Toshiba Satellite 2060CDS:**
  - AMD K6-2 366 MHz bez CMOV, ok. 160 MB RAM;
  - S3 ViRGE/MX 2 MB, czyli 800×600×32 na wolnym ekranie DSTN;
  - USB przez NEC OHCI, BIOS z ACPI.
  - Napęd CD martwy, a BIOS nie startuje z USB. Aktualizacje idą tylko przez paczkę GPK na pendrivie. Gdy po aktualizacji zawiedzie nowy loader, pomaga start z Shiftem. Gdy zawiedzie jądro, ratunkiem jest przełożenie dysku do Asusa i instalacja z płyty.
- **Dyskietek nie używamy.** Instalacja jest z płyty, aktualizacje przez USB. Od 0.9.1 płyta startuje bez emulacji El Torito. Rozmiar jądra ogranicza obszar startowy dysku (4 161 024 bajty). Zgodność wsteczna BIOS-u i dotychczasowe limity paczek są opisane w [dokumentacji sprzętu](HARDWARE-091.md).
- **Zmiana ABI psuje stare paczki aplikacji**, jak przy 0.4. Plan etapu mówi to wprost.
- **Ograniczenia formatów:** RAM ponad 2 GB nieużywany, dysk do 128 GiB (LBA28).

## Poczekalnia

Pomysły bez miejsca w planie. Wracają przy przeglądzie roadmapy albo na prośbę autora.

- **Ładny start:** klejnot i bieżący krok zamiast logów, a logi pod klawiszem i przy błędzie. Najpierw zmierzyć na Toshibie, na co idzie czas, i skrócić, co się da.
- Klawiatura i mysz USB oraz EHCI (USB 2.0).
- DMA na IDE (szybszy dysk), LBA48 (dyski ponad 128 GiB).
- Szybszy zapis do pamięci ekranu (write-combining), jeśli pomiar z Toshiby pokaże, że to on hamuje.
- Warstwy, zaznaczanie i przycinanie w Paincie.
- Powłoka w userlandzie, GUI w userlandzie.
- Opcjonalne przeciąganie okien obrysem po pomiarach na fizycznym sprzęcie.
- Wycofanie dyskietek z wydań (zostaje obraz w płycie).
- Nie planujemy: SMP, 64 bity, RAM ponad 2 GB, sloty A/B jądra (autor odrzucił 28.11).
