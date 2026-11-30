# PlaneRadar – Maker Edition V1.0

![PlaneRadar](Images/Titelbild.jpg)

**e-3D | 3D Design & Printing** · Firmware Hybrid V1.13

DIY aircraft tracker using internet flight data (adsb.fi), ESP32-WROOM-32 and a 1.28-inch GC9A01 display (240 × 240). No dedicated ADS-B receiver required.

## Features / Funktionen

- Standard, Radar, Satellite and Hybrid views
- Animated radar sweep; 5 / 10 / 15 / 25 km settings
- Five prioritized Wi-Fi profiles
- Local web interface, location search and map import

## Installation

1. Install Arduino IDE and the ESP32 board package.
2. Install LovyanGFX 1.2.7, WiFiManager 2.0.17 and ArduinoJson 7.4.2 (reference versions).
3. Open the matching `.ino` in [Firmware](Firmware/). Select ESP32 Dev Module, 4 MB flash, Huge APP, upload speed 115200.
4. Wire the display as described in the [German manual](Documentation/PlaneRadar_Handbuch_DE_Rev02.pdf).
5. Compile and flash. Connect to PlaneRadar-Setup using the password shown on the display, then open http://192.168.4.1. Once connected, open http://plane-radar.local.

## Deutsch

Flugzeugtracker im Cockpitstil mit vier Ansichten, automatischer WLAN-Auswahl und lokalem Webinterface. Die ausführliche Aufbau- und Bedienungsanleitung steht im Ordner Documentation. Die Druckdateien werden separat auf MakerWorld bereitgestellt; ein öffentlicher Link ist noch nicht eingetragen.

## Credits and safety

Based on [MatixYo ESP32-Plane-Radar](https://github.com/MatixYo/ESP32-Plane-Radar), MIT. See [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md). Hobby display only; not for navigation or safety-critical use. Use only on trusted local networks; do not expose ports to the internet. TLS certificate verification is currently disabled in the aircraft client.

Private staging repository. Public release pending third-party rights review and final verification.
