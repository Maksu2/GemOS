# GemOS 1.0.0-rc1

To kandydat testowy. Wyniki QEMU nie zastępują prób na fizycznym sprzęcie,
zwłaszcza na Toshibie Satellite 2060CDS.

## Konfiguracja

GemOS jest kompilowany dla i586. Profile QEMU z modelem CPU `pentium` są
przybliżeniem K6-2. Pulpit wymaga liniowego bufora VBE. Profil 800×600
z 2 MiB VRAM używa 32 bpp, a z 1 MiB VRAM używa 16 bpp. Pliki trafiają
na ATA/GemFS. USB obsługuje pamięć masową FAT w trybie full-speed przez
OHCI lub UHCI, także przez obsługiwane huby.
[Limity USB i BIOS-u](HARDWARE-091.md)

Zimny start ISO wymaga El Torito bez emulacji i rozszerzonych odczytów CD
ze strony BIOS-u oraz napędu ATAPI dla instalatora. Do świeżej instalacji
użyj osobnego pustego dysku. Zachowaj osobno dysk z Windows 98.
[Instalacja](INSTALL.md)

## Aktualizacja i odzyskiwanie

1. Wyłącz GemOS i zrób pełny obraz używanego dysku na innym nośniku.
   Zachowaj również kopię plików z `/Home`. Obraz dysku obejmuje MBR,
   Stage 1/2, jądro i cały GemFS, w tym zainstalowane aplikacje. Przed
   aktualizacją sprawdź rozmiar, SHA-256 i czytelność kopii. W QEMU
   wystarczy kopia obrazu po zamknięciu maszyny.
2. Sprawdź SHA-256 GPK i skopiuj go do katalogu głównego pendrive’a FAT32.
   Wystartuj z HDD z odłączonym USB. Dopiero na pulpicie podłącz pendrive.
   W **Apps → Version Manager** wybierz **Check drives**, a następnie
   **GemOS 1.0.0-rc1 → Update**.
3. Poczekaj na potwierdzenie zakończenia zapisu. Wyjmij pendrive,
   uruchom ponownie z HDD i sprawdź wersję, własny dokument i Rich Text.
4. Aby wrócić, zamknij system i zachowaj osobno dokumenty utworzone po
   aktualizacji. Przywróć zweryfikowaną pełną kopię na ten sam dysk
   GemOS lub uruchom w QEMU kopię sprzed aktualizacji. Version Manager
   oznacza starszą paczkę jako **Older**. Obszar jądra zawiera jedną kopię,
   dlatego przerwany zapis może wymagać odtworzenia obrazu offline.

GPK zawiera tylko jądro. Aktualizację wykonuje bieżący system, który musi
już umieć czytać użyty pendrive. Do 1.1.0 pakiet zachowuje MBR i etapy
bootloadera. Od 1.1.1 nowe jądro przynosi też swój loader i przełącza dysk
na niego, z zachowaną tablicą partycji
([jak](PACKAGES.md#the-loader)). Zainstalowany Rich Text i jego fonty
pozostają na GemFS.

## Zachowanie w trakcie pracy

Pulpit zleca odczyt programów, zapis logu startu i reset tapety ograniczonej
kolejce dyskowej. Sterowniki ATA i ATAPI oddają CPU w trakcie długiego
czekania na sprzęt i utrzymują wyłączność na kanale IDE. Operacje
GemFS nadal są serializowane. Okno czekające na dane z dysku może
wyświetlać wcześniejszy stan, a pozostałe okna mogą przyjmować zdarzenia.

Kopiowanie i import w Files działają w tle. **Esc** żąda cofnięcia operacji.
W trakcie cofania Files nie zaczyna następnej operacji na tym samym
widoku. Zamknięcie Files również zgłasza cofnięcie jego aktywnego zadania.
Jeżeli zapis się zakończył przed obsłużeniem anulowania, Files zgłasza
udane wklejenie. W przypadku uszkodzonego nośnika lub utraty zasilania
nadal obowiązują ograniczenia GemFS. [Format i odzyskiwanie](GEMFS.md)

Render dzieli obszar na pasy po maksymalnie 32 fizyczne wiersze.
Pomiędzy porcjami pętla może obsłużyć wejście i porzucić pozostałe pasy
zastąpione nowym pełnym odrysowaniem. Render trzyma nadal jeden bufor
w RAM. Najdłuższy pas jest obserwacją, a nie gwarantowanym czasem. Zależy
m.in. od rasteryzacji glifów i zapisu do VRAM.

## Próba na Toshibie

- Zanotuj wersję BIOS-u, wersję GemOS, sposób startu i model pendrive’a.
  Zrób próbę startu HDD bez USB. Na pulpicie sprawdź import małego pliku
  oraz ponowne otwarcie kopii z GemFS.
- Znany objaw w wersjach do 1.1.0 to zatrzymanie startu w Stage 2, gdy
  pendrive jest podłączony od włączenia. Obejście to podłączenie go na
  pulpicie, a [poprawka jest w 1.1.1](HARDWARE-091.md#start-z-podłączonym-pendriveem). W osobnej,
  odczytowej próbie porównaj start bez USB ze startem z tym samym
  pendrivem, bez uruchamiania Setup ani Update. Nagraj ekran od włączenia
  lub sfotografuj ostatni widoczny komunikat. Zanotuj, czy ekran gaśnie,
  zmienia tryb lub już pokazuje log jądra. Ostatnią linią może być np.
  `GemOS Stage 2`, `A20 enabled`, `Memory map OK` albo `Kernel loaded`.
  Sam napis Stage 2 nie wskazuje przyczyny zatrzymania.
- Po wykonaniu kopii sprawdź aktualizację z odłączonym USB podczas startu,
  ponowne otwarcie starego RTF i tekstu, kopiowanie oraz anulowanie w Files.
  Zamknij i uruchom ponownie. Zanotuj tryb VBE i ewentualne problemy.
  Świeże ISO sprawdzaj tylko na osobnym pustym dysku i komputerze z
  dostępnym napędem CD.
