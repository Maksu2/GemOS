# GemOS 1.0.0

GemOS 1.0.0 to wydanie stabilizacyjne dla komputerów x86 klasy i586, w tym Toshiby Satellite 2060CDS. Pulpit pozostaje dostępny podczas kopiowania plików i oczekiwania na dysk. Dłuższe odrysowanie ekranu jest dzielone na części, aby system mógł szybciej obsłużyć mysz i klawiaturę.

## Co pobrać

| Plik | Zastosowanie |
| --- | --- |
| `GemOS-1.0.0-aktualizacja.gpk` | Aktualizacja działającej instalacji GemOS przez Version Manager. |
| `GemOS-1.0.0-instalacja.iso` | Płyta startowa do świeżej instalacji na osobnym pustym dysku. |
| `GemOS-1.0.0-komplet.zip` | Aktualizacja, ISO, osobna paczka Rich Text, instrukcja i sumy kontrolne. Rozpakuj przed użyciem. |
| `RICHTEXT.GPK` | Opcjonalny edytor RTF z ośmioma fontami. |
| `SHA256SUMS` | Sumy SHA-256 plików wydania. |

Przed użyciem porównaj sumę pobranego pliku z `SHA256SUMS`. W systemie z narzędziem `sha256sum` możesz wykonać `sha256sum -c SHA256SUMS` w katalogu ze wszystkimi plikami z listy.

## Aktualizacja z pendrive’a

1. Zamknij GemOS i zrób pełny obraz dysku na innym nośniku. Zachowaj również kopię plików z `/Home`. Zweryfikuj kopię przed aktualizacją.
2. Skopiuj plik `GemOS-1.0.0-aktualizacja.gpk` do katalogu głównego pendrive’a FAT32.
3. Uruchom GemOS z HDD z odłączonym pendrivem. Podłącz go dopiero po pojawieniu się pulpitu.
4. Otwórz **Apps → Version Manager**, wybierz **Check drives**, a następnie **GemOS 1.0.0 → Update**. Zaczekaj na potwierdzenie zakończenia zapisu.
5. Odłącz pendrive, uruchom ponownie z HDD i sprawdź wersję **1.0.0** w Version Managerze. Otwórz przynajmniej jeden dotychczasowy plik.

Paczka systemowa wymienia jądro, zachowując MBR, Stage 1/2, partycję GemFS i jej pliki. Aktualizację wykonuje uruchomiona wersja GemOS, która musi umieć odczytać pendrive. Jeśli aktualizacja zostanie przerwana i system się nie uruchomi, użyj zweryfikowanego obrazu dysku do przywrócenia instalacji.

## Rich Text

Jeżeli Rich Text jest już zainstalowany, aktualizacja systemu zachowuje edytor i fonty. W przeciwnym razie skopiuj `RICHTEXT.GPK` do katalogu głównego pendrive’a. W **Apps → Version Manager → Check drives** wybierz **Rich Text → Install**, a potem **Apps → Rich Text**. Zwykły **Text Editor** służy do plików tekstowych.

## Świeża instalacja

Nagraj ISO jako obraz płyty i uruchom ją na komputerze z napędem ATAPI oraz BIOS-em obsługującym rozruch El Torito bez emulacji. W GemOS Setup wybierz osobny pusty dysk przeznaczony na GemOS. Instalator zapisze bootloader i sformatuje partycję GemFS na wybranym dysku. Po zakończeniu uruchom system z HDD.

## Znane ograniczenie Toshiby

Satellite 2060CDS może zatrzymać się w Stage 2, gdy pendrive jest podłączony przed włączeniem. Praktyczne obejście to start z HDD bez pendrive’a i podłączenie go po pojawieniu się pulpitu. Aktualizacja GPK zachowuje zainstalowany Stage 2.
