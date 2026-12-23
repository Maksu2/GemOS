# GemOS 1.1.1

Same poprawki. GemOS nie powinien już stawać przy starcie z wpiętym pendrive’em, a tekst jest czytelniejszy.

- **Start z pendrive’em w porcie.** Loader nie czeka już bez końca na kontroler klawiatury i pisze na ekranie każdy krok, zanim go zacznie. Poprawka przeszła testy w QEMU. Na Toshibie dopiero ją sprawdzamy.
- **Loader w aktualizacji.** Nowy loader przychodzi razem z jądrem i staje obok starego. Shift przytrzymany przy starcie uruchamia poprzedni.
- **Litery** nie mają szpar na złączach kresek, na przykład w A, D, K i 4. W Terminalu i edytorze przy 800×600 wracają poprzeczki w „t”, „f” i „z”: zamiast „Texl Edilor” jest „Text Editor”.
- **Dysk** działa dalej po sektorze, którego nie da się odczytać.
- **Pendrive w QEMU** otwiera się szybciej. Za hubami USB czekało się na niego kilkanaście sekund, teraz ułamek sekundy.
- **Rich Text** jest teraz w plikach do pobrania. W 1.1.0 go zabrakło.

| Chcesz… | Pobierz | Następnie |
| --- | --- | --- |
| Zaktualizować GemOS na Toshibie | `GemOS-v1.1.1-usb-update.zip` | Zrób kopię dysku. Wypakuj oba pliki `.gpk` na pendrive FAT32. Włóż go dopiero na pulpicie, otwórz **Version Manager** i wybierz **Update** przy GemOS, a jeśli chcesz, też przy Rich Text. **Wyjmij pendrive** i zrestartuj, a po starcie zrestartuj jeszcze raz: nowy loader działa od drugiego restartu. |
| Zainstalować od zera | `GemOS-v1.1.1.iso` | Uruchom z CD lub podłącz ISO w emulatorze. **Instalator kasuje wybrany dysk.** |
| Wypróbować w Windows x64 | `GemOS-Windows-x64-v1.1.1.zip` | Rozpakuj i uruchom `RunGemOS.bat`. Launcher zachowuje dysk i pliki między uruchomieniami. |

Są też launchery dla Linuxa i Maca z Apple Silicon, obrazy dyskietek i sumy kontrolne w `SHA256SUMS.txt`.

Więcej: [instalacja](https://github.com/Maksu2/GemOS/blob/v1.1.1/docs/INSTALL.md), [aktualizacja i loader](https://github.com/Maksu2/GemOS/blob/v1.1.1/docs/PACKAGES.md).
