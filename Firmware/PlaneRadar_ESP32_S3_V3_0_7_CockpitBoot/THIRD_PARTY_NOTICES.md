# PlaneRadar S3 v3.0.7 · Quellen und Nutzungsbedingungen

Diese Hinweise gelten für den S3-Sketch. Lizenzen für Quelltext, Schriften und abgerufene Inhalte gelten jeweils getrennt.

## Enthaltene Bestandteile

- [ESP32-Plane-Radar](https://github.com/MatixYo/ESP32-Plane-Radar), © 2026 MatixYo, [MIT](LICENSE). PlaneRadar ergänzt unter anderem das Cockpit, die Konfiguration und die S3-Darstellung.
- Noto Sans Bold, eingebettete VLW-Glyphen aus dem Ausgangsprojekt in src/hardware/ui_font_data.h, [SIL OFL 1.1](LICENSES/NotoSans.txt). Die ursprüngliche Versionsnummer der Schrift ist im VLW nicht vermerkt.
- DejaVu Sans Condensed und Bold für Menüs, Uhr und Startgrafik, gerastert und für die Anzeige codiert. [Bitstream-Vera-Lizenz und Hinweise](LICENSES/DejaVu.txt).
- Flughafen- und Bahndaten aus [OurAirports](https://ourairports.com/data/), Public Domain, über das Ausgangsprojekt. Koordinaten und Bahnlängen sind für die Anzeige aufbereitet. Keine Navigationsdaten.
- Die Bezeichnung e-3D und das Gehäusedesign sind von der MIT-Lizenz des Ausgangsprojekts nicht erfasst.

## Online-Dienste

- Flugdaten von [adsb.fi](https://adsb.fi/). [Bedingungen](https://github.com/adsbfi/opendata) für den öffentlichen Zugang beachten. Nur privat und nichtkommerziell, höchstens eine Anfrage pro Sekunde. Alle Geräte am Anschluss berücksichtigen. Keine Weitervermarktung der Daten.
- Wetterdaten von [Open-Meteo](https://open-meteo.com/), für das Display gekürzt und grafisch dargestellt, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). [Bedingungen des kostenlosen Zugangs](https://open-meteo.com/en/terms) beachten.
- Optionale Fotos von [Planespotters.net](https://www.planespotters.net/). Rechte verbleiben bei den jeweiligen Fotografen. Keine Fotos enthalten. Die Funktion ist bei einer Neueinrichtung ausgeschaltet. Vor Nutzung die Erlaubnis für den konkreten Einsatz klären. Die eingetragene Kontaktangabe wird beim Abruf im User-Agent mitgesendet.
- Kartenimport im Browser. Keine Karten enthalten. Für weitergegebene Darstellungen den tatsächlichen Anbieter, die Lizenz und Bearbeitungen nennen. Bei eigenen Importen die jeweiligen Rechte prüfen.
  - Sentinel-2 cloudless 2016 by [EOX IT Services GmbH](https://s2maps.eu/), contains modified Copernicus Sentinel data 2016 & 2017, CC BY 4.0. Ausschnitt, Skalierung und RGB565-Umwandlung. Andere Jahrgänge können anderen Bedingungen unterliegen.
  - DOP20 © [Bayerische Vermessungsverwaltung](https://geodaten.bayern.de/opengeodata/OpenDataDetail.html?pn=dop20rgb), CC BY 4.0. Ausschnitt, Skalierung und RGB565-Umwandlung.

## Separat installierte Komponenten

[Arduino-ESP32](https://github.com/espressif/arduino-esp32), [LovyanGFX](https://github.com/lovyan03/LovyanGFX), [WiFiManager](https://github.com/tzapu/WiFiManager), [ArduinoJson](https://github.com/bblanchon/ArduinoJson) und optional [stb_image](https://github.com/nothings/stb) werden nicht mitgeliefert. Für kompilierte Firmware die Lizenzen der tatsächlich eingebundenen Versionen berücksichtigen.
