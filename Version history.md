# OpenRTTY version history

Rules: a new feature adds 1 to the middle number and resets the last; an update to an existing feature, or a fix, adds 1 to the last number.

| Version | Date | Kind | Change |
|---|---|---|---|
| 1.7.0 | 2026-12-30 | Feature | A dial with six presets for Output, Input and Squelch: turn it to use one, click it to keep one. *Copy all text* above the text. The mouse on F1 to F12 shows the message filled in. Contacts are logged with the frequency of the mark, not that of the dial; the Freq box still shows and sets the dial |
| 1.5.4 | 2026-12-30 | Update | Receives better in flutter, in static and with a strong station about 170 to 200 Hz away. Four ways of reading work side by side, and OpenRTTY prints the one that reads best at the moment, without a setting. The text comes 0.2 seconds later. The tuning cross shows the real waves behind a mark and a space filter, with their ovals. No empty lines in the received text or between messages in the transmit box. `build.bat` works with newer versions of g++ |
| 1.5.3 | 2026-12-30 | Update | LSB or LSB-D for sound on all bands, or USB-D when the Radio menu says so. The sideband no longer follows the band |
| 1.5.2 | 2026-12-30 | Update | The sideband for sound follows the band: LSB or LSB-D on 40 m and longer, USB or USB-D on 30 m and shorter. The Radio menu can set it to always LSB-D or USB-D |
| 1.5.1 | 2026-12-30 | Update | The radio goes to exactly the frequency of the menu or the Freq box, without an offset for the tones, and OpenRTTY shows and logs what the radio shows. Radio to RTTY leaves the frequency as it is |
| 1.5.0 | 2026-12-30 | Feature | Without OpenLogBook on the computer, OpenRTTY downloads the callbook of the USA and Canada and the country list itself, from where OpenLogBook gets them, and renews them once a week. Settings > Lookup turns it off or updates at once. An OpenLogBook put elsewhere by its setup program is found |
| 1.4.3 | 2026-12-30 | Fix | The dials are saved once, a second after they stand still, and not at every turn. When another program holds the settings or the contacts for a moment, OpenRTTY tries again by itself before it shows a message, and the message has the reason that Windows gives |
| 1.4.2 | 2026-12-30 | Fix | The Input dial goes from no sound at 0 % to the full sound at 100 %. Before, it only moved the recording level of Windows, whose lowest level is often not silent |
| 1.4.1 | 2026-12-30 | Update | Squelch is a dial too, at the right of Input |
| 1.4.0 | 2026-12-30 | Feature | Two dials under Sound on the main window: Output, the sending level, and Input, the recording level of the radio in Windows |
| 1.3.0 | 2026-12-30 | Feature | The program's icon is made from the picture of the start. The version is beside the name in the title. Settings > Sound has Test on the air, with a level that can be moved while it sends. A power for RTTY: the radio's own power is read, and put back when OpenRTTY closes |
| 1.2.0 | 2026-12-30 | Feature | The picture `icons/openrtty.png` is shown at the start, in front for 5 seconds or until clicked, as in OpenLogBook |
| 1.1.0 | 2026-12-30 | Feature, fix | Fixed: sound (AFSK) stopped after half a second while the radio stayed on the air. F1 to F12 write their message in the transmit box, and it goes out from there. LSB-D or USB-D for sound; a radio in LSB or USB goes to its data mode for a message and back, as with OpenLogBook's Voice Key; a message when the radio does not take its sound from USB, and a menu item that sets it. A test of the sound output. Callsign lookup with the methods of OpenLogBook. The words External Logging, as in OpenLogBook |
| 1.0.0 | 2026-12-30 | Start | First program: receives and sends RTTY by sound or FSK, radio control, messages, contests, contacts into OpenLogBook |

Files in `src/shared` come from OpenLogBook 2.1.10. Changed there: other names for the program, its test variables and its window classes; the RTS and DTR lines of a serial port can be set (`Port::line`); equal columns with gaps between them (`Grid`); `Stream` in `sound.h` never keeps sound back; `Output` in `sound.h` measures an output. `src/lookup.cpp` and `src/callbook.cpp` have the lookups and the imports of OpenLogBook 2.1.11 (`qrz.cpp`, `datasources.cpp`), and `src/shared/unzip.cpp` its zip reader.
