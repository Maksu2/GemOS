# GemOS 1.2 — sieć w QEMU

Pierwszy etap obejmuje jeden emulowany RTL8139, IPv4 przez DHCP i pobieranie pliku po HTTP z Terminala przez numeryczny adres IPv4.

1. Dodać sterownik PCI RTL8139 z ograniczonymi buforami DMA i odpytywaniem. Bez inicjalizacji podczas startu systemu.
2. Podłączyć lwIP w trybie NO_SYS. Jedno pobranie naraz, z limitami rozmiaru odpowiedzi i czasu DHCP oraz HTTP.
3. Sprawdzić polecenie Terminala w QEMU z lokalnym serwerem, brak karty, brak DHCP, brak odpowiedzi HTTP i zwykły rozruch.

DNS, HTTPS, sprzęt rzeczywisty i zmiany rozruchu pozostają poza tym etapem.
