# GemOS 0.9.1 — Sprzęt szerzej

## USB

Files i Version Manager korzystają z tego samego czytnika USB. Obsługuje
PCI OHCI i UHCI oraz pamięć masową full-speed (12 Mbit/s) z protokołem
Bulk-Only, komendami SCSI i sektorami 512 B. FAT12/16/32 działa w trybie
odczytu. GemOS sprawdza pierwszy kontroler każdego rodzaju na magistralach
PCI 0–7 i wybiera pierwszą czytelną pamięć. Ponowne otwarcie źródła w Files
lub **Check drives** w Version Manager ponawia wykrywanie.

Obsługiwane są huby zgłaszające się jako urządzenia full-speed, do dwóch
hubów w jednym połączeniu i do ośmiu portów na hub. Huby USB 2.0 mogą
działać, jeśli podłączą się w trybie zgodnym USB 1.1. Sterownik pomija
urządzenia low-speed, porty high-speed i porty zgłaszające przeciążenie.
Obsługa klawiatur, myszy, UAS, EHCI, xHCI i zapisu na USB pozostaje poza
zakresem. Dysk korzysta z LUN 0 i poleceń READ CAPACITY(10)/READ(10).

Jądro odbiera kontroler USB BIOS-owi, zanim zacznie rozmawiać z klawiaturą
i myszą PS/2: BIOS, który emuluje je przez USB, stoi do tej chwili między
jądrem a portami 60h i 64h.

Jedno wyszukiwanie ma budżet 15 s i do 16 prób adresowania na kontroler.
Transfer kontrolny ma do 1 s, pojedynczy transfer Bulk do 3,5 s, a reset
portu huba odpytywany jest do 300 ms. Po wykryciu rozłączenia odczyt
przerywa się. Nieudany import jest wycofywany przez GemFS. Po ponownym
podłączeniu wybierz źródło USB ponownie.

## Płyta instalacyjna

`make install-cd` buduje niezależne ISO9660 z El Torito bez emulacji.
BIOS ładuje pierwszy blok płyty, po czym program dla CD używa rozszerzeń
INT 13h AH=42h z blokami 2048 B. Instalator zapisuje na HDD osobny obszar
`INSTALL.IMG` ze Stage 1 i Stage 2 dla dysku. ISO obsługuje jądro do limitu
obszaru startowego HDD (4 161 024 bajty), a legacy dyskietka i GPK mają
osobne limity. Ścieżka `make install-cd` nie zależy od tworzenia dyskietek.

BIOS musi startować no-emulation i udostępniać rozszerzone odczyty CD.
Firmware obsługujące wyłącznie emulację dyskietki potrzebuje starszej
płyty lub wersji dyskietkowej. Instalator odczytuje CD z napędu ATAPI i
instaluje system na wybranym dysku ATA. W QEMU sprawdzono SeaBIOS. BIOS
fizycznej Toshiby z tym ISO pozostaje niezweryfikowany.

## Start z podłączonym pendrive'em

Toshiba Satellite 2060CDS z GemOS do 1.1.0 zatrzymuje się w Stage 2, gdy
pendrive jest w porcie od włączenia. Główny podejrzany: Stage 2 włączał linię
A20 przez kontroler klawiatury i czekał na niego bez końca, a BIOS, który
zajmuje się USB, może na to nie odpowiedzieć. W QEMU bez tego kontrolera
(`-machine pc,i8042=off`) loader z 1.1.0 też staje w Stage 2, zaraz po
pierwszej linii.

Od 1.1.1 Stage 2 najpierw sprawdza, czy A20 już działa, potem prosi BIOS, a
kontroler klawiatury i port 92h zostawia na koniec, z limitem czasu. Nowy
loader przychodzi z aktualizacją i działa od **drugiego** restartu
([PACKAGES.md](PACKAGES.md#the-loader)). Do pierwszego restartu pendrive ma być
wyjęty. Na prawdziwej Toshibie GemOS 2.0 wstaje z pendrive'em w porcie
(1 stycznia 2027). Gdyby inny komputer stawał, ostatnia linia na ekranie nazywa
krok, który się nie skończył.

## Weryfikacja

`tools/test_usb_files.py` przyjmuje `--usb-controller ohci|uhci`,
`--usb-hubs 0|1|2` i `--disconnect`. Test wchodzi przez Files, importuje
pliki i katalogi z FAT32, sprawdza ich treść i obsługę odłączenia.
`tools/test_hardware_upgrade.py --upgrade-from OBRAZ` bierze dysk systemowy
starszego GemOS i leżącą obok paczkę `RICHTEXT.GPK` tamtej wersji, dokłada
Rich Text, dokument RTF i plik tekstowy, aktualizuje przez Version Manager,
a potem dwa razy startuje (stary i nowy loader), otwiera dokument z Files i
porównuje dane. `tools/test_loader.py` sprawdza sam loader.

Pełny test CD używa `tools/smoke.py --install --boot cdrom --image
build/gemos.iso`. Próbę ponad limitem dyskietki uruchomiono na osobnym
buildzie z 768 KiB dodatkowych danych w sekcji tylko do odczytu. Jądro
1 618 020 B uruchomiło się z CD, zostało zainstalowane na pustym dysku
i wystartowało z HDD. Dane próbne są wyłącznie w buildzie testowym.
