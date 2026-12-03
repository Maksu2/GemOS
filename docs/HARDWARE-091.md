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

Jedno wyszukiwanie ma budżet 15 s i do 16 prób adresowania na kontroler.
Transfer kontrolny ma do 1 s, pojedynczy transfer Bulk do 3,5 s, a reset
portu huba odpytywany jest do 300 ms. Po wykryciu rozłączenia odczyt
przerywa się. Nieudany import jest wycofywany przez GemFS. Po ponownym
podłączeniu wybierz źródło USB ponownie.

## Płyta instalacyjna

`make install-cd` buduje niezależne ISO9660 z El Torito bez emulacji.
BIOS ładuje pierwszy blok płyty, po czym program dla CD używa rozszerzeń
INT 13h AH=42h z blokami 2048 B. Instalator zapisuje na HDD osobny obszar
`INSTALL.IMG` z dotychczasowymi Stage 1 i Stage 2. Format GemFS, sektory
HDD oraz sposób aktualizacji istniejącego dysku przez GPK pozostają
dotychczasowe. ISO obsługuje jądro do limitu obszaru startowego HDD
(4 177 408 bajtów), a legacy dyskietka i GPK mają osobne dotychczasowe
limity. Ścieżka `make install-cd` nie zależy od tworzenia dyskietek.

BIOS musi startować no-emulation i udostępniać rozszerzone odczyty CD.
Firmware obsługujące wyłącznie emulację dyskietki potrzebuje starszej
płyty lub wersji dyskietkowej. Instalator odczytuje CD z napędu ATAPI i
instaluje system na wybranym dysku ATA. Usterka Stage 2 przy podłączonym
pendrivie na fizycznej Toshibie to osobny przypadek. W QEMU sprawdzono
SeaBIOS. BIOS fizycznej Toshiby z tym ISO pozostaje niezweryfikowany.

## Weryfikacja

`tools/test_usb_files.py` przyjmuje `--usb-controller ohci|uhci`,
`--usb-hubs 0|1|2` i `--disconnect`. Test wchodzi przez Files, importuje
pliki i katalogi z FAT32, sprawdza ich treść i obsługę odłączenia.
`tools/test_hardware_upgrade.py` oczekuje obrazu 0.9.0 z zainstalowanym
Rich Text i testowym RTF z `tools/test_richtext.py`. Aktualizuje go przez
Version Manager, otwiera dokument z Files i porównuje dane oraz bootloader.

Pełny test CD używa `tools/smoke.py --install --boot cdrom --image
build/gemos.iso`. Próbę ponad limitem dyskietki uruchomiono na osobnym
buildzie z 768 KiB dodatkowych danych w sekcji tylko do odczytu. Jądro
1 618 020 B uruchomiło się z CD, zostało zainstalowane na pustym dysku
i wystartowało z HDD. Dane próbne są wyłącznie w buildzie testowym.
