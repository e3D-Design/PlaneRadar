# PlaneRadar · ESP32-S3 · v3.0.7 CockpitBoot

Beim Start baut sich das Zifferblatt auf und der Zeiger fährt einmal rundum. Dieser Selbsttest ist eine Animation. Unter **Uhr → Startanimation** lässt sie sich abschalten.

## Inbetriebnahme

1. ZIP entpacken und die gleichnamige INO-Datei im Sketch-Ordner öffnen.
2. In der Arduino IDE das Boardpaket esp32 von Espressif sowie ArduinoJson, LovyanGFX und WiFiManager installieren.
3. ESP32S3 Dev Module (N16R8) wählen. 16 MB Flash, OPI PSRAM, Huge APP und USB CDC On Boot aktivieren. Das vollständige Profil steht in Board.profil.
4. Das Profil verwendet ein rundes GC9A01 mit 240 × 240 Pixeln. Vor dem Flashen die Verdrahtung mit src/config.h vergleichen.

| Signal | GPIO |
|---|---|
| RST / DC / CS | 8 / 9 / 10 |
| MOSI / SCLK | 11 / 12 |
| Drehgeber A / B / Taster | 4 / 5 / 6 |

5. Sketch hochladen. Bei der Ersteinrichtung mit PlaneRadar-Setup verbinden und http://192.168.4.1 öffnen. WLAN und Radarmittelpunkt eintragen. Im Heimnetz ist die Konfiguration unter http://plane-radar.local erreichbar.

## Hinweise zum Betrieb

Der voreingestellte Mittelpunkt liegt in Amsterdam. Die Flugzeugabfrage sendet den Radarmittelpunkt an adsb.fi. Der Client prüft dabei das Serverzertifikat nicht. Wetter und Flugzeugfotos nutzen Open-Meteo und Planespotters. Das lokale HTTP-Portal nur im vertrauenswürdigen Netz betreiben.

Für progressive JPEG-Fotos vor dem Kompilieren optional stb_image.h in src/third_party/ ablegen. Siehe dortige README.txt. Der Startbildschirm verwendet einen vorläufigen e-3D-Schriftzug.

Basis ist ESP32-Plane-Radar von MatixYo. Die MIT-Lizenz liegt in LICENSE. [Änderungen](CHANGELOG.md)

Flugdaten von [adsb.fi](https://adsb.fi/), nur für private, nichtkommerzielle Nutzung. [Quellen, Lizenzen und Hinweise zum Fotoabruf](THIRD_PARTY_NOTICES.md).
