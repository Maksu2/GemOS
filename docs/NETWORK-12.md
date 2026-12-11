# GemOS 1.2 — sieć w QEMU

Pierwszy etap obejmuje jeden emulowany RTL8139, IPv4 przez DHCP i pobieranie pliku po HTTP z Terminala przez numeryczny adres IPv4.

1. Dodać sterownik PCI RTL8139 z ograniczonymi buforami DMA i odpytywaniem. Bez inicjalizacji podczas startu systemu.
2. Podłączyć lwIP w trybie NO_SYS. Jedno pobranie naraz, z limitami rozmiaru odpowiedzi i czasu DHCP oraz HTTP.
3. Sprawdzić polecenie Terminala w QEMU z lokalnym serwerem, brak karty, brak DHCP, brak odpowiedzi HTTP i zwykły rozruch.

DNS, HTTPS, sprzęt rzeczywisty i zmiany rozruchu pozostają poza tym etapem.

## Użycie

```sh
make all check-cpu
python3 tools/test_network.py --out build/network-test
```

W Terminalu wpisz `net get http://10.0.2.2:8080/sample`. Domyślny
wynik to `/Home/download.bin`. Podaj ścieżkę bez spacji jako drugi
argument, aby wybrać inną nazwę. GemFS atomowo odrzuca zapis, gdy
plik docelowy już istnieje.

Test uruchamia losowy port serwera na 127.0.0.1. Adapter w QEMU
musi mieć dostęp do tego portu przez adres hosta 10.0.2.2. Konfiguracja
sieci jest pobierana na żądanie przez DHCP. DHCP i HTTP mają po 8 s
na zakończenie. Rozruch i inne zadania nie czekają na sieć.

Klient przyjmuje odpowiedź 200 z pojedynczym Content-Length i zamknięciem
połączenia. Limit to 2 KiB nagłówków oraz 64 KiB danych. Nie ma przekierowań,
kompresji ani chunked. To etap do kontrolowanych testów HTTP w QEMU.
Używa lwIP 2.2.1 na licencji BSD. Zobacz [licencję](../vendor/lwip/COPYING).
