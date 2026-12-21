# Rich Text w GemOS 0.9

**Apps → Rich Text** otwiera nowy dokument. Files otwiera pliki `.rtf`
przez Rich Text po instalacji aplikacji. Pliki `.txt` nadal otwierają się
w zwykłym Text Editorze. Na górnym pasku wybierasz rodzinę i rozmiar oraz
włączasz pogrubienie, kursywę, podkreślenie i przekreślenie. Zmiana działa
na zaznaczony tekst lub na wpisywane następnie znaki. Zaznaczasz myszą
albo klawiszami z Shift. `Ctrl+A` zaznacza całość, `Ctrl+B/I/U/T` przełącza
odpowiednie style, `Ctrl+O` otwiera, `Ctrl+S` zapisuje, a `Ctrl+Shift+S`
otwiera Zapisz jako. `Page Up` i `Page Down` przewijają przez dokument.
Zapisz jako pyta o potwierdzenie zastąpienia istniejącego pliku.
Format dysku GemFS pozostaje bez zmian.

## Instalacja z USB

Od 1.1.1 paczka Rich Text jest w wydaniu: osobno
(`GemOS-*-rich-text.gpk`) i w `GemOS-*-usb-update.zip` razem z systemem.
Wystarczy wypakować ZIP na pendrive i wybrać obie paczki w Version Managerze
(**Start → Versions**). Kroki poniżej opisują pierwszą instalację na 0.8.1.

1. Umieść `GEMOS.GPK` i `RICHTEXT.GPK` w katalogu głównym pendrive’a FAT32.
2. W GemOS 0.8.1 wybierz **Apps → Version Manager**, zaznacz **GemOS 0.9.0**
   i wybierz **Update**. Po zapisaniu uruchom ponownie GemOS z dysku.
3. W Version Manager zaznacz **Rich Text 0.9.0** i wybierz **Install**.
   Aplikacja pojawi się w **Apps → Rich Text**. Pendrive jest potrzebny
   do instalacji, a program, licencja i fonty trafiają na GemFS.

Paczka systemowa zawiera tylko jądro. Druga paczka zawiera `RICHTEXT.ELF`
i osiem plików `.GFN` z licencją. Version Manager instaluje je w
`/Apps/rich-text/`. Istniejące dokumenty użytkownika pozostają w `/Home`.

## Podzbiór RTF i limity

- Dokument ma do 16 384 punktów kodowych i do 1 MiB zapisu RTF. Ścieżka
  ma do 127 bajtów, a pojedyncza nazwa GemFS do 55 bajtów. Zawijanie jest
  obliczane dla okna i zachowuje znaki nowego akapitu. Płótno liczy jeden
  piksel na punkt rozmiaru fontu.
- Zapis jest siedmiobitowym RTF. Znaki Unicode, w tym polskie litery,
  są zapisywane jako `\uN?` z wartością 16-bitową ze znakiem. Znaki spoza
  BMP używają dwóch takich sekwencji. Treść zachowuje punkty kodowe.
  Osiem fontów zawiera glify ASCII i polskich liter. Pozostałe znaki
  wyświetlają zastępczy znak `?`.
- Zapis i odczyt obejmują nagłówek `\rtf1\ansi\ansicpg1252\deff0\uc1`,
  tabelę znanych rodzin, polecenia `\fN`, `\fsN`, `\b`, `\i`, `\ul`,
  `\strike`, `\plain`, `\pard`, `\par`, `\tab` i ucieczki nawiasów
  oraz ukośnika. Rozmiary od 5 do 100 pt zapisują się w połówkach punktu.
  Czytnik przyjmuje do 12 zagnieżdżonych grup tekstowych. Nieznane
  polecenia, pola, obiekty osadzone, obce fonty, uszkodzony Unicode,
  brak zamknięcia grupy i przekroczenie limitów powodują odmowę otwarcia.
  Poprzedni dokument pozostaje wtedy w oknie. Inne edytory RTF mogą
  użyć swoich fontów zastępczych dla nowych rodzin Gem.

## Zasoby i budowanie

Osiem skalowalnych fontów Gem pochodzi z Noto i Liberation na SIL OFL 1.1.
Ich nazwy, źródła, zakres glifów i transformację opisują
`assets/richtext/OFL-FONTS.TXT` i `tools/build_richtext_fonts.py`.
Pliki `.GFN` zawierają metryki i uproszczone krawędzie konturów. Rust
waliduje granice i rasteruje je w procesie edytora. Kursywa i pogrubienie
powstają z konturów podczas rasteryzacji. Cache masek ma limit 128 KiB.
Płótno 698×472 potrzebuje około 1,26 MiB na bufor w procesie i tyle samo
na kopię w jądrze. Osiem plików konturów zajmuje 289 376 bajtów.
Fonty są osobnymi plikami na GemFS. Inter z jądra rysuje pasek narzędzi
i pozostaje fontem systemu.

`make all check-cpu` buduje obie paczki oraz sprawdza ELF Rich Text.
Zwykły build używa gotowych `.GFN`. Regeneracja wymaga Python fontTools
oraz pakietów źródłowych Debian `fonts-noto-core` (20201225-2) i
`fonts-liberation` (1:2.1.5-3). Użyj `python3 tools/build_richtext_fonts.py`.

```bash
rustc --edition=2024 --test userland/richtext/rtf.rs -o build/rtf-test
build/rtf-test
python3 tools/test_richtext.py --upgrade-from /ścieżka/0.8.1/gemos.img \
  --image build/gemos.img --bpp 32 --out build/richtext-32
python3 tools/test_richtext.py --upgrade-from /ścieżka/0.8.1/gemos.img \
  --image build/gemos.img --bpp 16 --out build/richtext-16
```
