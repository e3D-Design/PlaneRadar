# PlaneRadar · e-3D Maker Edition

![PlaneRadar](Images/Titelbild.jpg)

PlaneRadar zeigt den Flugverkehr rund um einen frei wählbaren Standort auf einem runden Display. Die Flugdaten kommen über WLAN von [adsb.fi](https://adsb.fi/). Ein eigener ADS-B-Empfänger ist nicht erforderlich.

| Board | Firmware | Einstieg |
| --- | --- | --- |
| ESP32-S3 N16R8 · **2,1 Zoll GC9B72 · 360 × 360** | **v3.2.1 CockpitBoot** · optionaler BME280 | [Sketch-ZIP mit Quellcode, Treibern und Anleitung herunterladen](https://github.com/e3D-Design/PlaneRadar/raw/refs/heads/main/Downloads/PlaneRadar_S3_V3_2_1_GC9B72.zip) |
| ESP32-S3 N16R8 · GC9A01 240 × 240 · 16 MB Flash · 8 MB OPI PSRAM | **v3.0.7 CockpitBoot** | [Sketch-ZIP herunterladen](https://github.com/e3D-Design/PlaneRadar/raw/refs/heads/main/Downloads/PlaneRadar-S3-v3.0.7-CockpitBoot.zip) · [Anleitung und Pins](Firmware/PlaneRadar_ESP32_S3_V3_0_7_CockpitBoot/README.md) |
| ESP32-WROOM-32 · 4 MB Flash | Hybrid V1.13 · Maker Edition V1.0 | [Quellcode](Firmware/PlaneRadar_ESP32_WROOM32_Arduino_Hybrid_V1_13/) · [Release](https://github.com/e3D-Design/PlaneRadar/releases/tag/v1.0.0) |

[3D-Druckdateien auf MakerWorld](https://makerworld.com/models/3760687) · [Änderungen](CHANGELOG.md) · [Quellen und Lizenzen](THIRD_PARTY_NOTICES.md)

## ESP32-S3 · V3.2.1 · GC9B72 (360 × 360)

Das ZIP vollständig entpacken. Board.profil und src im Sketch-Ordner belassen. START_HIER.txt erklärt die Einrichtung. Der optionale BME280 nutzt SDA an GPIO 15 und SCL an GPIO 16. LovyanGFX 1.3.0, ArduinoJson 7.4.2 und WiFiManager 2.0.17 installieren. Bosch-Treiber und JPEG-Decoder sind enthalten.

## ESP32-S3 · V3.0.7 · GC9A01 (240 × 240)

Beim Einschalten baut sich das Zifferblatt auf und der Zeiger fährt einmal rundum. Unter **Uhr → Startanimation** lässt sich die Sequenz abschalten. Der Sketch ist für das GC9A01 mit 240 × 240 Pixeln konfiguriert.

ZIP entpacken und die gleichnamige INO-Datei im Sketch-Ordner öffnen. Vor dem Flashen die [S3-Pinbelegung](Firmware/PlaneRadar_ESP32_S3_V3_0_7_CockpitBoot/README.md) prüfen. Die WROOM-Einstellungen weiter unten gelten nur für das ältere Board.

Der Render-Test bestand 400 Bilder im Tag- und Nachtmodus. Für dieses Paket steht ein vollständiger Build mit anschließendem Hardwaretest aus. Fotos sind bei der Ersteinrichtung ausgeschaltet. Der optionale Decoder für progressive JPEGs ist separat zu installieren.

## ESP32-WROOM-32 · Hybrid V1.13

### Features / Funktionen

- Standard, Radar, Satellite and Hybrid views
- Animated radar sweep; 5 / 10 / 15 / 25 km settings
- Five prioritized Wi-Fi profiles
- Local web interface, location search and map import

### Installation · WROOM only

1. Install Arduino IDE and the ESP32 board package.
2. Install LovyanGFX 1.2.7, WiFiManager 2.0.17 and ArduinoJson 7.4.2 (reference versions).
3. Open the matching `.ino` in [Firmware](Firmware/). Select ESP32 Dev Module, 4 MB flash, Huge APP, upload speed 115200.
4. Wire the display as described in the [German manual](Documentation/PlaneRadar_Handbuch_DE_Rev02.pdf).
5. Compile and flash. Connect to PlaneRadar-Setup using the password shown on the display, then open http://192.168.4.1. Once connected, open http://plane-radar.local.

### WROOM-Handbuch

Flugzeugtracker im Cockpitstil mit vier Ansichten, automatischer WLAN-Auswahl und lokalem Webinterface. Die ausführliche Aufbau- und Bedienungsanleitung steht im Ordner Documentation. Die Druckdateien sind oben verlinkt.

## Credits and safety

Based on [MatixYo ESP32-Plane-Radar](https://github.com/MatixYo/ESP32-Plane-Radar), MIT. See [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md). Hobby display only; not for navigation or safety-critical use. Use only on trusted local networks; do not expose ports to the internet. TLS certificate verification is currently disabled in the aircraft client.

Flight data from [adsb.fi](https://adsb.fi/) for personal, non-commercial use only.
