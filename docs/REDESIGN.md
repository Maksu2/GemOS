# GemOS 1.1 — interfejs

Start znajduje się w lewym rogu dolnego paska. Można go otworzyć klikiem lub Ctrl+Esc, a zamknąć Esc lub klikiem poza panelem. Wyszukiwanie obejmuje aplikacje, zainstalowane paczki i pliki otwarte z Files w bieżącej sesji. Aktywny przycisk okna na pasku minimalizuje je, a inny przycisk przywraca okno i daje mu fokus. Gdy przyciski stają się wąskie, tytuły znikają i zostają ikony. Gdy samych ikon jest zbyt dużo, listę można przewinąć strzałkami na pasku lub Alt+← i Alt+→.

Menu „⋯” w Text Editorze, Terminalu i Log Viewerze zawiera polecenia tych okien. W Files panel Places daje dostęp do Home i korzenia systemu. USB udostępnia katalogi FAT do odczytu i kopiowania, a skrót do CD otwiera Version Manager do obsługi paczek z płyty. Polecenia „Open with Paint” i „Set as wallpaper” działają na obsługiwanych obrazach w GemFS. Plik z USB najpierw skopiuj do GemFS.

**Rich Text** jest osobną paczką. Aktualizacja jądra zostawia już zainstalowany edytor z fontami. Aby dostać belkę 1.1 i nową ikonę w oknie edytora, zaktualizuj również `RICHTEXT.GPK` przez Version Manager. Paczka zawiera osiem fontów z licencją.

## Rysowanie i ABI

- Interfejs używa logicznych pikseli i wspólnej palety `kernel/ui/theme.h`. Przy 1920×1080 skala wynosi 2. Warstwy mają płaskie wypełnienia. Maski narożników i autorskich ikon system wylicza przy starcie, a przy częściowej klatce odtwarza tło odsłonięte przez rogi.
- Zasobnik odświeża się po zmianie minuty, daty, poprawności RTC lub stanu USB. Zmiana hover w Start, na pasku, w ramce i w zarejestrowanych kontrolkach Files/Versions zgłasza lokalne prostokąty. Wymuszony Ctrl+Alt+F12 odrysowuje pełny ekran do porównania w smoke.
- `SYS_directory_read_sized` i `SYS_usb_directory_sized` dodają osobny odczyt rozmiarów i flag. Stare strony katalogów i numery wywołań są zgodne. `SYS_window_actions` przypina opcjonalne polecenia do okna i zwraca ich identyfikatory przez istniejące `GEMOS_WINDOW_MENU_ACTION`. Dodane polecenia listy rysowania rozszerzają ABI okna bez zmiany struktury poprzednich poleceń. Format GemFS oraz układ sektorów rozruchowych są zgodne z 1.0 RC.
- HTML ustala kolory. Po obcięciu do r5g6b5 hover i belka nieaktywnego okna różnią się w RGB o `(8, 8, 0)`, a ramka i pulpit o `(8, 4, 16)`. Smoke w trybie 16 bpp raportuje te dwa przypadki. Fokus odróżniają też ikona, tekst, kontrast ramki oraz kreska na pasku.

## Weryfikacja

```sh
make all check-cpu
python3 tools/test_redesign.py --bpp 32 --crowded --out build/redesign-shell
python3 tools/test_redesign.py --bpp 16 --files --out build/redesign-files
python3 tools/test_redesign_apps.py --bpp 32 --out build/redesign-apps
tools/smoke.sh --matrix
```

Weryfikacja aktualizacji używa kopii działającej instalacji 1.0.0-rc1 na GemFS oraz osobnego pendrive’a FAT32 na OHCI. Porównuje MBR, Stage 1/2, zainstalowane jądro, pliki użytkownika i zasoby Rich Text. Na Toshibie Satellite 2060CDS nadal trzeba sprawdzić czytelność DSTN, zachowanie klawiatury/myszy i podłączenie USB po starcie HDD. Zatrzymanie Stage 2 z pendrive’em wpiętym przed startem pozostaje osobną usterką. Próbę aktualizacji na sprzęcie wykonuj na kopii dysku GemOS.
