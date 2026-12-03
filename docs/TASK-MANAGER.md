# Task Manager w GemOS 0.8.1

Okno otwiera się z **GemOS → Task Manager**. Zakładka **Processes** pokazuje
PID, stan, CPU oraz pamięć użytkownika procesu. Przycisk **End process**
wymaga potwierdzenia dla konkretnego PID. Jądro i chronione procesy
pozostają wyłączone z tej operacji. Proces, który już się zakończył,
nie może zostać zastąpiony innym celem w otwartym potwierdzeniu.

Zakładka **Performance** wyświetla bieżące pomiary i do 60 próbek historii,
pobieranych mniej więcej co sekundę. Pomiary pochodzą z liczników jądra.

- **CPU** pokazuje udział próbek PIT, w których wykonywało się zadanie
  inne niż idle. Z tą samą podstawą czasu obliczana jest kolumna CPU dla
  PID. Wiersz jądra obejmuje zadania jądra i pulpit. Praca w wywołaniach
  systemowych jest przypisana do procesu, który je wykonuje. Pomiar
  próbkowany z krokiem 1 ms ma ograniczoną rozdzielczość, szczególnie przy
  krótkiej pracy między przerwaniami. `--` oznacza brak pełnego przedziału
  pomiarowego, np. tuż po uruchomieniu procesu.
- **RAM** to użyteczna pamięć wykryta przez GemOS poniżej 2 GiB. Wolna
  część to wolne ramki i wolna sterta jądra. Reszta obejmuje także pamięć
  zajętą lub zarezerwowaną na potrzeby systemu. Wiersz procesu obejmuje
  strony programu, stos użytkownika i jego stertę. VRAM ma własną pulę.
- **System disk (ATA)** to dysk z zamontowaną partycją GemFS. Odczyt i
  zapis w KiB/s wynikają z różnic liczników zakończonych operacji ATA,
  łącznie z przesyłanymi metadanymi. Wspólna skala wykresu dopasowuje się
  do największego transferu w historii. Pojemność GemFS jest wyświetlana
  osobno. Pomiar obejmuje transfer przez sterownik, więc pamięć podręczna
  dysku może wpływać na wynik. Czas fizycznej zajętości urządzenia oraz
  ruch na USB i CD są poza zakresem tej metryki. Gdy GemFS jest
  niedostępny, wartości dysku mają opis **Unavailable**.

Pojemność GemFS jest odczytywana z danych pozostających w pamięci.
Monitor nie wysyła zapytań do sprzętu. Historia zajmuje 720 bajtów.
Zamknięcie okna kończy próbkowanie wykresów. Zakrycie go w całości przez
inne okno wstrzymuje odświeżanie, zachowując próbki.

## Kontrola w QEMU

Zbuduj `make all check-cpu build/taskload.elf`, a następnie uruchom
`python3 tools/test_task_manager.py --bpp 32 --out build/tasks-32`.
Powtórz z `--bpp 16 --out build/tasks-16`. Test uruchamia sondę przez
Files i odczytuje wysokości rzeczywistych linii na ekranie. Sonda wykonuje
ciągłą pracę CPU, potem cykle 200 ms pracy i 200 ms oczekiwania, alokuje i
oddaje 8 MiB oraz odczytuje i zapisuje plik 512 KiB na kopii GemFS.
Sprawdzenie kończy się kontrolą pliku na dysku i ochrony procesów.
