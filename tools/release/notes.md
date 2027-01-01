# GemOS 2.0.0

Cały system wygląda od nowa i mówi po polsku.

- **Pulpit.** Dok z kolorowymi znakami, Start, w którym wystarczy pisać, miękkie okna z cieniem i zegar wprost na tle.
- **Ustawienia.** Sześć kolorów, jasny i ciemny, tapeta, data i czas, język polski albo angielski. Zmiana działa od razu we wszystkich programach i zostaje po restarcie.
- **Programy.** Pliki, Edytor, Terminal, Paint, Zdjęcia, Rich Text, Zadania, Wersje, Dziennik i instalator są narysowane od nowa. Pliki filtrują listę, gdy piszesz. Edytor ma zwykłe, wygodne litery.
- **Wspólne rzeczy.** Te same okna „Otwórz” i „Zapisz jako” w każdym programie i jeden schowek dla wszystkich.
- **Zostaje:** twoje pliki, format dysku i programy z 1.1. Rich Text z 1.1 dalej działa, ale nowy wygląd dostaje dopiero po aktualizacji jego paczki.
- **Znika:** wpisywanie kodu koloru w Paincie (jest dwanaście kolorów i pobieranie z obrazu prawym przyciskiem), lista urządzeń PCI i stan procesu w Zadaniach.

Wydanie przeszło testy w QEMU i działa na Toshibie Satellite 2060CDS (K6-2).

| Chcesz… | Pobierz | Następnie |
| --- | --- | --- |
| Zaktualizować GemOS na Toshibie | `GemOS-v2.0.0-usb-update.zip` | Zrób kopię dysku. Wypakuj oba pliki `.gpk` na pendrive FAT32. Włóż go dopiero na pulpicie, otwórz **Versions** i wybierz **Update** przy GemOS, potem przy Rich Text. **Wyjmij pendrive** i uruchom ponownie. |
| Zainstalować od zera | `GemOS-v2.0.0.iso` | Uruchom z CD lub podłącz ISO w emulatorze. **Instalator kasuje wybrany dysk.** |
| Wypróbować w Windows x64 | `GemOS-Windows-x64-v2.0.0.zip` | Rozpakuj i uruchom `RunGemOS.bat`. Launcher zachowuje dysk i pliki między uruchomieniami. |

Są też launchery dla Linuxa i Maca z Apple Silicon, obrazy dyskietek i sumy kontrolne w `SHA256SUMS.txt`.

Więcej: [instalacja](https://github.com/Maksu2/GemOS/blob/v2.0.0/docs/INSTALL.md), [aktualizacja i loader](https://github.com/Maksu2/GemOS/blob/v2.0.0/docs/PACKAGES.md), [interfejs](https://github.com/Maksu2/GemOS/blob/v2.0.0/docs/INTERFACE.md).
