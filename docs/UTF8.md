# Polskie litery w GemOS 0.8

Prawy Alt (AltGr) z A, C, E, L, N, O, S, X i Z wpisuje odpowiednio ą,
ć, ę, ł, ń, ó, ś, ź i ż. Shift zmienia wielkość liter jak przy zwykłym
pisaniu. Zapis, kopiowanie, cofanie i pozostałe skróty nadal używają Ctrl.

## Pliki i nazwy

- Edytor trzyma tekst w UTF-8. Limit dokumentu wynosi 128 KiB danych.
  Kursor, usuwanie, zawijanie i zaznaczanie liczą punkty kodowe. Szukanie
  ignoruje wielkość liter ASCII i polskiego alfabetu. Przy otwieraniu każdy
  wadliwy bajt UTF-8 zastępuje `?`. CRLF staje się LF, tabulator spacją.
  Program sygnalizuje zmiany i zapisuje je dopiero na żądanie. Bajt NUL
  powoduje odmowę otwarcia dokumentu jako tekstu.
- Nazwa GemFS zajmuje do 55 bajtów UTF-8, a cała ścieżka do 127 bajtów.
  Porównanie nazw jest bajtowe. Istniejące nazwy można odczytać i zmienić.
  Nowe nazwy i cele zmiany nazwy muszą mieć poprawne UTF-8. Uszkodzone
  bajty w starych wpisach są zastępowane przy wyświetlaniu.
- Files odczytuje nazwę VFAT do 255 jednostek UTF-16. Sprawdza kolejność
  wpisów, sumę kontrolną, znaki uzupełnienia i pary surogatów. Wadliwy LFN
  ustępuje poprawnemu aliasowi 8.3. Jeśli nazwa przekracza limit GemFS,
  Files skraca ją między znakami i dopisuje identyfikator `~xxxxxxxx`.
  Krótkie rozszerzenie pliku jest zachowywane. Zbyt długa ścieżka wewnątrz
  kopiowanego drzewa przerywa kopiowanie całego drzewa.
- Ścieżki z polskimi znakami działają w Photos i Paint. Obsługę obrazów
  ograniczają formaty i rozmiary przyjęte w etapie 0.6.

## Konsola i ABI

Siatka konsoli wyświetla polskie litery z fontu systemowego. Każdy punkt
kodowy zajmuje jedną komórkę. Zakres tego etapu obejmuje gotowe polskie
litery, bez normalizacji Unicode, łączenia znaków w klastry i zmiennej
szerokości komórek. Glify spoza fontu korzystają ze znaku zastępczego.
Konsola startowa BIOS-u pozostaje ASCII.

Do istniejących wywołań otwierających okna dodano flagi
`GEMOS_CONSOLE_FLAG_UNICODE` i `GEMOS_WINDOW_UNICODE`. Aplikacje zgłaszające
flagę dostają punkt kodowy w zdarzeniu i mogą używać 16-bitowego pola
`flags` komórki jako wartości Unicode. Układ komunikatów, numery wywołań,
komórki ASCII i format GemFS są zgodne ze starszą wersją. Strumień
`console_write` odczytuje UTF-8 także z sekwencji rozdzielonych między
wywołaniami.
