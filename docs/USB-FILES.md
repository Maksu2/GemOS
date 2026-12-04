# Pliki z USB

W Files wybierz **USB**, otwórz folder, zaznacz plik lub folder i naciśnij
Ctrl+C. Wybierz **GemFS**, przejdź do katalogu docelowego i naciśnij Ctrl+V.
Ctrl+U przełącza źródło, a R w widoku USB ponownie odczytuje katalog główny.
Pendrive pozostaje tylko do odczytu.

GemOS przegląda FAT12/16/32 z sektorem 512 B na całym pendrivie lub w
pierwszej partycji FAT w MBR. Długie nazwy VFAT są sprawdzane względem
metadanych krótkiej nazwy. Polskie litery tracą znaki diakrytyczne, a
pozostałe znaki spoza ASCII są zastępowane podkreśleniem. W nazwach
przekraczających 55 bajtów stosowany jest identyfikator po skróconym
rdzeniu, z zachowaniem zwykłego rozszerzenia. Ukryte pliki i macOS-owe
`._` są pomijane.

Kopiowanie odczytuje pliki porcjami i przy błędzie wycofuje nową kopię.
Napotkanie sprzecznych nazw, ścieżek poza limitem GemFS, uszkodzonego
łańcucha klastrów albo niedozwolonego pliku ELF kończy import folderu
błędem. Limit zagnieżdżenia to 32 poziomy. Do istniejących wywołań
systemowych dodano 36 i 37. Odczyt katalogu zwraca identyfikator nośnika,
a operacje na wierszach odrzucają identyfikatory z innego woluminu.

```sh
python3 tools/test_usb_files.py --bpp 32 --out build/usb-files-32
python3 tools/test_usb_files.py --bpp 16 --out build/usb-files-16
```
