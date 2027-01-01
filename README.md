# OpenDigi
This program was called OpenRTTY until 2027-01-01. Contacts, settings, recordings and backups from then keep working.


A free program for Windows to receive and send RTTY (radioteletype) and PSK31 on the ham bands. It looks and works like [OpenLogBook](https://github.com/AD8MP/OpenLogBook), controls your radio, and puts your contacts in OpenLogBook's log.

![OpenDigi](docs/opendigi.png)

## Start
1. Download the setup zip from [Releases](https://github.com/AD8MP/OpenDigi/releases/latest), unpack it and run the setup program. It installs for you only, without an administrator password. It is not signed, so Windows may show "Windows protected your PC": choose **More info > Run anyway**.
2. **Settings > Station**: your callsign, name, state and grid.
3. **Settings > Sound**: the sound input and output of your radio, often *USB Audio CODEC*.
4. **Settings > Radio**: your radio and its COM port, then **Test connection**.
5. **Settings > Keying**: sound (AFSK) or FSK, and how the radio goes on the air.
6. Press **Radio to RTTY**, tune to the RTTY part of a band, and click between the two lines of a signal.

**Help > User's Guide** explains the rest, with pictures and a search: levels and ALC, PSK31 from the beginning, and where to find RTTY and PSK31 on each band. Try sending with a dummy load first.

## With OpenLogBook
| For | Turn on in OpenLogBook | In OpenDigi |
|---|---|---|
| Everyday contacts, into the main log | Tools > External Logging | on from the start (UDP 127.0.0.1:2237) |
| Who a station is: name, state, zone, grid, distance | nothing; it need not run | on from the start, with the accounts and the order of its Tools > Lookup methods |
| ARRL RTTY Roundup, NAQP RTTY and Weekly RTTY Test, into the log of their contest window; dupes; earlier contacts with a station | Network > Server | Settings > OpenLogBook: the four digits it shows |

External Logging was called WSJT-X / JTDX link before OpenLogBook 2.1.12. While it is on, OpenLogBook leaves the radio's COM port to OpenDigi. Contacts made while OpenLogBook is closed wait, and are handed over later. No change to OpenLogBook is needed.

## What it does
- Receives with filters for each tone, automatic threshold correction for selective fading, a limiter for static crashes, reading by the stronger tone in flutter and by one tone alone beside a strong station (it chooses by itself), automatic frequency control, squelch by hand or automatic, waterfall and tuning cross
- Shows how good the received signal is: signal to noise and the balance of the two tones in RTTY, IMD and phase deviation in PSK31
- Fills in the report you send (RST, or RSQ in PSK31) as measured; a report typed by hand stays
- PSK31 (BPSK31): receives and sends, with capital and small letters. A button changes between RTTY and PSK31, and with Auto on OpenDigi changes by itself when it recognises the other one
- 45.45, 50, 75 and 100 baud; shifts of 170, 200, 425, 450 and 850 Hz; reverse; US and European figures; letters after a space (USOS)
- Sends sound (AFSK) with little splatter outside the signal, or FSK over the DTR or RTS line of a COM port
- Direct CAT for the Icom, Kenwood, Yaesu, Elecraft and other radios OpenLogBook knows, and flrig and rigctld
- LSB-D on all bands for RTTY by sound, USB-D for PSK31, or the other way. The radio follows a change between RTTY and PSK31, and the station under the cursor stays there; a button chooses LSB, LSB-D, USB or USB-D by hand. A radio in LSB or USB goes to its data mode for each message and back
- Looks up each new callsign: QRZ.com, HamQTH.com, and OpenLogBook's offline callbook, log and country list. Without OpenLogBook it downloads the callbook (FCC USA, ISED Canada) and the country list (country-files.com) itself
- Six presets for the output, input and squelch dials
- What the radio hears on the computer's speakers, with its own volume, and silenced by the squelch if you like
- The date and the time (UTC or local), as long or short as you like, and the offset frequency before each message, received or sent; a click on the frequency takes the cursor back; for a recording, when it was on the air
- Records the sound of the radio as WAV files, plays them back on the speakers, and reads them again
- Backups of the log and the settings, by itself at the start and the end, with restore
- Contacts are logged with the frequency of the signal: the mark, or the middle of a PSK31 signal
- Four sets of twelve messages, on F1 to F12, shown filled in under the mouse; typing ahead; a click on a word fills the form
- Contests: ARRL RTTY Roundup, NAQP RTTY, Weekly RTTY Test, CQ WW RTTY, CQ WPX RTTY, and two free forms for others
- Exports ADIF and Cabrillo
- A right click in the log transfers contacts to OpenLogBook, with the full frequency
- A time limit for one transmission. Esc stops at once

## Linux (64-bit Intel or AMD)
1. Install Wine, for example `sudo apt install wine`.
2. Get the `-Linux.tar.gz` file from the [latest release](https://github.com/AD8MP/OpenDigi/releases/latest), unpack it with `tar -xzf`, then run `./opendigi.sh` in the new folder. `README.txt` there tells about the COM ports and the sound.

## Your files
Settings and contacts are in the folder `data` beside `opendigi.exe`: `settings.json` and `contacts.jsonl`. Without OpenLogBook the downloaded `callbook.db` is there too, and your recordings in `recordings`. **File > Backup** makes copies of the log and the settings. It is never put in the source repository.

## Build
Windows: install MinGW-w64 (`winget install BrechtSanders.WinLibs.POSIX.UCRT`) and run `build.bat`. Linux: `apt install mingw-w64 zip`, then `./build.sh`. `installer/build.bat` or `installer/build.sh` then makes the setup program and its zip, and `python linux/package.py` the download for Linux.

Test of the modem, on any computer with g++:

    g++ -O2 -std=c++17 -Isrc tests/modem_test.cpp src/modem.cpp -o modem_test && ./modem_test
    g++ -O2 -std=c++17 tests/psk_test.cpp src/psk.cpp src/modem.cpp -o psk_test && ./psk_test

`tests/listen_file.cpp` plays a WAV recording through both decoders and prints when it changed the mode, and the text.

`src/shared` holds files from OpenLogBook (toolkit, radio control, sound). Changes made to them for OpenDigi are marked in the code or in `Version history.md`.

## How RTTY works, and where that comes from
- Five-bit code of ITA2, in its American form (US-TTY); start bit, five bits, 1.5 stop bits; 45.45 baud; 170 Hz shift; mark is the higher radio frequency. In LSB sound mark is 2125 Hz and space 2295 Hz. [ITA2 at Crypto Museum](https://www.cryptomuseum.com/ref/ita2/)
- Operating, contests, AFSK and FSK, filters, levels: Ed Muns, W0YK, *RTTY Contesting*, [Contest University](https://www.contestuniversity.com/) 2014
- Radios with a USB port, CAT, and keying with DTR and RTS: Bob Wilson, N6TV, [*Everything You Need to Know About USB and Serial Interfaces*](https://www.kkn.net/~n6tv/)
- Automatic threshold correction: the work of Kok Chen, W7AY
- Cutting static before the narrow filters, comparing the two tones, copying one tone alone (mark-only, space-only) and choosing the better of several receivers (diversity): long known methods of radio receivers and RTTY converters. The code for them in `src/modem.cpp` was written for OpenDigi; none of it is taken from MMTTY or another RTTY program

## How PSK31 works, and where that comes from
- One tone, 31.25 steps a second. A turn of the phase by 180 degrees is a 0, no turn is a 1. The strength follows a cosine through each turn. Letters are in Varicode: codes of different length without two zeros together, and two zeros between them. A message begins with turns and ends with a plain tone. Designed by Peter Martinez, G3PLX; [PSK31 specification at the ARRL](https://www.arrl.org/psk31-spec)
- The code in `src/psk.cpp` was written for OpenDigi from that description. The table of the Varicode was checked against G3PLX's own list
- Levels without ALC, and the RSQ report: the PSK31 pages of the ARRL and of K0PIR, the ALC page of DXLab
- Bands and frequencies: the band plans of the [ARRL](https://www.arrl.org/band-plan) and the IARU regions 1 and 2, AA5AU's [RTTY frequencies](https://www.aa5au.com/), the PSK31 lists of Wikipedia and several clubs, compared in December 2026

## Other sources
- Exchanges and dates of the ARRL RTTY Roundup, NAQP and Weekly RTTY Test: the contest modules of OpenLogBook

## License
Copyright (C) 2026 AD8MP. GNU General Public License v3.0, see `LICENSE`. Parts made by others are in `THIRD-PARTY-NOTICES.txt`.
