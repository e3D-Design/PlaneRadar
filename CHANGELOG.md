# Changelog

## ESP32-S3 v3.0.7 · CockpitBoot

Gegenüber v3.0.6 startet vor dem WLAN-Aufbau eine rund vier Sekunden lange Sequenz mit rotem Scanimpuls, Schriftzug, Skala und Zeigerlauf von 0 bis 360 Grad. Ist die Uhrzeit noch unbekannt, erscheint anschließend TIME SYNC. Die Einstellung für die Startanimation bleibt erhalten.

Der Render-Test deckt 240 und 360 Pixel im Tag- und Nachtmodus ab. Das ausgelieferte Displayprofil ist auf 240 Pixel eingestellt.

Das Webmenü nennt jetzt die Quellen für Flug- und Wetterdaten. Die Versionsangabe im Sketch-Kommentar wurde korrigiert.

Die WROOM-Firmware bleibt unverändert.

## Maker Edition V1.0 / Hybrid V1.13

- Arduino adaptation for ESP32-WROOM-32 and GC9A01.
- Five Wi-Fi profiles, four display modes, map import and adjustable radar appearance.
- V1.13 introduces the main menu and separate location, radar and connectivity pages.
- German manual revision 02.
- GitHub staging package; firmware source unchanged.
