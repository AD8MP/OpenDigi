# OpenRTTY

A free program for Windows to receive and send radioteletype (RTTY) on the ham bands. It looks and works like [OpenLogBook](https://github.com/AD8MP/OpenLogBook), controls your radio, and puts your contacts in OpenLogBook's log.

![OpenRTTY](docs/openrtty.png)

## Start
1. Download `OpenRTTY-Setup-….zip` from [Releases](https://github.com/AD8MP/OpenRTTY/releases/latest), unpack it and run the setup program. It installs for you only, without an administrator password. It is not signed, so Windows may show "Windows protected your PC": choose **More info > Run anyway**.
2. **Settings > Station**: your callsign, name, state and grid.
3. **Settings > Sound**: the sound input and output of your radio, often *USB Audio CODEC*.
4. **Settings > Radio**: your radio and its COM port, then **Test connection**.
5. **Settings > Keying**: sound (AFSK) or FSK, and how the radio goes on the air.
6. Press **Radio to RTTY**, tune to the RTTY part of a band, and click between the two lines of a signal.

**Help > User's Guide** explains the rest. Try sending with a dummy load first.

## With OpenLogBook
| For | Turn on in OpenLogBook | In OpenRTTY |
|---|---|---|
| Everyday contacts, into the main log | Tools > External Logging | on from the start (UDP 127.0.0.1:2237) |
| Who a station is: name, state, zone, grid, distance | nothing; it need not run | on from the start, with the accounts and the order of its Tools > Lookup methods |
| ARRL RTTY Roundup, NAQP RTTY and Weekly RTTY Test, into the log of their contest window; dupes; earlier contacts with a station | Network > Server | Settings > OpenLogBook: the four digits it shows |

External Logging was called WSJT-X / JTDX link before OpenLogBook 2.1.12. While it is on, OpenLogBook leaves the radio's COM port to OpenRTTY. Contacts made while OpenLogBook is closed wait, and are handed over later. No change to OpenLogBook is needed.

## What it does
- Receives with filters for each tone, automatic threshold correction for selective fading, a limiter for static crashes, reading by the stronger tone in flutter and by one tone alone beside a strong station (it chooses by itself), automatic frequency control, squelch, waterfall and tuning cross
- 45.45, 50, 75 and 100 baud; shifts of 170, 200, 425, 450 and 850 Hz; reverse; US and European figures; letters after a space (USOS)
- Sends sound (AFSK) with little splatter outside the signal, or FSK over the DTR or RTS line of a COM port
- Direct CAT for the Icom, Kenwood, Yaesu, Elecraft and other radios OpenLogBook knows, and flrig and rigctld
- LSB-D on all bands for sound, or USB-D; a radio in LSB or USB goes to its data mode for each message and back
- Looks up each new callsign: QRZ.com, HamQTH.com, and OpenLogBook's offline callbook, log and country list. Without OpenLogBook it downloads the callbook (FCC USA, ISED Canada) and the country list (country-files.com) itself
- Six presets for the output, input and squelch dials
- What the radio hears on the computer's speakers, with its own volume, and silenced by the squelch if you like
- Contacts are logged with the frequency of the mark
- Three sets of twelve messages, on F1 to F12, shown filled in under the mouse; typing ahead; a click on a word fills the form
- Contests: ARRL RTTY Roundup, NAQP RTTY, Weekly RTTY Test, CQ WW RTTY, CQ WPX RTTY, and two free forms for others
- Exports ADIF and Cabrillo
- A time limit for one transmission. Esc stops at once

## Your files
Settings and contacts are in the folder `data` beside `openrtty.exe`: `settings.json` and `contacts.jsonl`. Without OpenLogBook the downloaded `callbook.db` is there too. Copy that folder to make a backup. It is never put in the source repository.

## Build
Windows: install MinGW-w64 (`winget install BrechtSanders.WinLibs.POSIX.UCRT`) and run `build.bat`. Linux: `apt install mingw-w64 zip`, then `./build.sh`. `installer/build.bat` or `installer/build.sh` then makes the setup program and its zip.

Test of the modem, on any computer with g++:

    g++ -O2 -std=c++17 -Isrc tests/modem_test.cpp src/modem.cpp -o modem_test && ./modem_test

`src/shared` holds files from OpenLogBook (toolkit, radio control, sound). Changes made to them for OpenRTTY are marked in the code or in `Version history.md`.

## How RTTY works, and where that comes from
- Five-bit code of ITA2, in its American form (US-TTY); start bit, five bits, 1.5 stop bits; 45.45 baud; 170 Hz shift; mark is the higher radio frequency. In LSB sound mark is 2125 Hz and space 2295 Hz. [ITA2 at Crypto Museum](https://www.cryptomuseum.com/ref/ita2/)
- Operating, contests, AFSK and FSK, filters, levels: Ed Muns, W0YK, *RTTY Contesting*, [Contest University](https://www.contestuniversity.com/) 2014
- Radios with a USB port, CAT, and keying with DTR and RTS: Bob Wilson, N6TV, [*Everything You Need to Know About USB and Serial Interfaces*](https://www.kkn.net/~n6tv/)
- Automatic threshold correction: the work of Kok Chen, W7AY
- Cutting static before the narrow filters, comparing the two tones, copying one tone alone (mark-only, space-only) and choosing the better of several receivers (diversity): long known methods of radio receivers and RTTY converters. The code for them in `src/modem.cpp` was written for OpenRTTY; none of it is taken from MMTTY or another RTTY program
- Exchanges and dates of the ARRL RTTY Roundup, NAQP and Weekly RTTY Test: the contest modules of OpenLogBook

## License
Copyright (C) 2026 AD8MP. GNU General Public License v3.0, see `LICENSE`. Parts made by others are in `THIRD-PARTY-NOTICES.txt`.
