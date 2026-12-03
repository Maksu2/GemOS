# Płótno i Paint w GemOS 0.5

Otwórz **Apps → Paint** lub kliknij dwukrotnie plik BMP w **Files**.
Pasek narzędzi udostępnia pędzel, gumkę, linię, prostokąt, elipsę i wiadro.
Kształt widać w trakcie przeciągania. Paleta udostępnia też pole **Custom**
na sześć cyfr RGB i cztery grubości kreski. **Undo** cofa ostatnią zmianę
obrazu. Strzałki przesuwają widok większego obrazu.

**New**, **Open**, **Save** i **Save As** obsługują pliki BMP. Skróty to
Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S i Ctrl+Z. Nazwa bez ukośnika jest
względna wobec `/Home`. Domyślny dokument ma 596×322 piksele. Maksymalny
obraz ma 1024×768 pikseli. Dekoder przyjmuje nieskompresowany 24-bitowy BMP
z nagłówkiem Windows o rozmiarze co najmniej 40 bajtów, także z wierszami
od góry. Zapis używa nagłówka BITMAPINFOHEADER i wierszy od dołu.

## SDK i ABI

- C korzysta z `<gemos/canvas.h>` oraz `userland/canvas/draw.c`. Typ
  `gemos_surface_t` opisuje bufor aplikacji i jego skok w pikselach.
  `<gemos/bmp.h>` z `userland/canvas/bmp.c` udostępnia kodowanie i
  dekodowanie. Pamięć zwróconą przez kodek oddaje się przez `free()`.
- Rust korzysta z `gemos::canvas::{Canvas, Surface, Point, Rect, Event}`.
  `Surface` wypożycza bufor i sprawdza jego rozmiar, a standardowe linkowanie
  GemOS dołącza te same procedury rysowania co w C.
- Dodano `SYS_canvas_open` (33), `SYS_canvas_present` (34) i
  `SYS_canvas_text` (35). Numery wcześniejszych wywołań i układ
  16-bajtowego rekordu zdarzeń są takie same. Wciśnięcie klawisza ma
  typ 1, puszczenie w oknie pikselowym typ 10. Dla klawiszy E0 kod
  sprzętowy ma dodatkowy bit 0x100. Ruch, pozycja zwolnienia lewego
  przycisku i zmiana rozmiaru używają rekordów okien graficznych.
  C może czekać z timeoutem przez `gemos_canvas_wait` i odczytać
  `gemos_ticks_ms`. Rust zwraca `Event::Tick(ms)` po upływie timeoutu.
  Przy ciągłym wejściu odmierzaj animację względem własnego terminu.
- Piksele mają postać 0x00RRGGBB. Aplikacja przekazuje tylko prostokąt
  i skok źródła. Jądro sprawdza właściciela uchwytu, geometrię i mapowanie
  stron przed zmianą bufora zachowanego do kompozycji. Bufor zachowany
  pozwala przemalować odsłonięte okno. Kompozytor przekazuje zabrudzenie
  temu samemu blitowi VBE, który obsługuje 32, 24 i 16 bitów. Tekst używa
  systemowego fontu z tymczasowo zachowanym stanem FPU procesu.
- Wymiary bufora okna są stałe po otwarciu. Zmiana rozmiaru standardowego
  okna przycina widok albo odsłania tło poza buforem. Paint używa okna
  o stałym rozmiarze dobranym do ekranu 800×600. Dla większego dokumentu
  przesuwa widok w obrębie dokumentu. Listy poleceń 2D i konsole zachowują
  dotychczasowe tryby. Linia i elipsa w SDK przyjmują współrzędne
  od −4096 do 4096 i grubość od 1 do 32 pikseli.

## Testy

```sh
make all check-cpu build/canvasprobe.elf
tools/check-i586 build/canvasprobe.elf
python3 tools/test_paint.py --bpp 32 --out build/paint-32
python3 tools/test_paint.py --bpp 16 --out build/paint-16
```

Test obsługuje normalny interfejs w QEMU. Porównuje piksele na ekranie i
w pliku, importuje BMP z hosta, otwiera zapis przez Files po restarcie i
sprawdza nienaruszony GemFS. Program Rust sprawdza geometrię, prawa do
bufora, częściową prezentację, font, klawisze, ruch myszy i timer. Pomiar
pokazuje czas pętli wywołań prezentacji w QEMU i nie mierzy fizycznej karty
ani opóźnienia całej drogi od myszy do ekranu.
