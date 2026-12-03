# Zdjęcia w GemOS 0.6

Skopiuj plik lub cały folder z pendrive'a przez [Files](USB-FILES.md).
Dwuklik na PNG lub JPEG w GemFS otwiera **Photos**. **Previous** i **Next**
przechodzą po zdjęciach w kolejności katalogu. **Fit** dopasowuje widok,
**Zoom −/+** zmienia powiększenie, **Rotate** obraca o 90°, a strzałki
przesuwają powiększony obraz. W menu Apps → **Photos** można też wpisać
ścieżkę GemFS. Skróty to PgUp/PgDn, 0, +/− i R.

W **Paint** użyj **Open**, aby otworzyć PNG lub JPEG. **Save As** zapisuje
PNG, jeśli nazwa kończy się na `.png`, albo BMP z `.bmp`. Pierwszy zapis
importowanego obrazu prosi o ścieżkę, a przed zastąpieniem oryginału o
potwierdzenie. Zapis JPEG wybiera format PNG. Przezroczystość jest
komponowana na bieli. Pliki PNG zapisujemy jako RGB8 z blokami Deflate
typu stored, co ogranicza pracę procesora kosztem rozmiaru pliku.

## Dekodery

- PNG obsługuje standardowe tryby szarości, RGB, indeksowane i kanał
  alfa, typowe głębie 1–16 bitów zależnie od trybu, Adam7 i `tRNS`.
  Sprawdza CRC chunków, Adler-32 zlib, tablice Huffmana, długość danych,
  indeksy palety i granice okna Deflate. Rozpakowywanie zużywa dwa wiersze
  plus okno 32 KiB poza buforem wyniku.
- JPEG obsługuje baseline 8-bit, szarość i trzy komponenty, skany
  pojedyncze i przeplatane oraz znaczniki restartu. Duże obrazy używają
  zredukowanego IDCT, a składowe chromy są próbkowane najbliższym sąsiadem.
  Progresywny JPEG i CMYK są odrzucane. Metadane EXIF i profile ICC nie
  wpływają na orientację i kolory.
- Limit pliku wynosi 20 MiB, limit wejścia 8192×8192 i 32 Mi pikseli.
  Obraz jest redukowany najwyżej ośmiokrotnie do maks. 1024×768 pikseli.
  W PNG filtr nadal przechodzi przez cały strumień, lecz w buforze obrazu
  zapisuje tylko próbki wybranej skali.

## Sprawdzenie

```sh
make all check-cpu
python3 tools/test_photos.py --bpp 32 --out build/photos-32
python3 tools/test_photos.py --bpp 16 --out build/photos-16
```

Test używa FAT32 na USB/OHCI, rzeczywistych okien Files, Photos i Paint.
Porównuje RGBA po spłaszczeniu, kolory baseline JPEG, zapis PNG oraz
piksele po ponownym uruchomieniu. Ma też uszkodzony PNG, plik z typem
progresywnym JPEG i 12-megapikselowy wzorzec JPEG. Wyniki z QEMU nie
określają czasu otwierania zdjęć na fizycznej Toshibie.
