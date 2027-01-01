OpenDigi @VERSION@ - RTTY and PSK31 for amateur radio, for Linux (64-bit Intel or AMD)

This is the Windows program, run by Wine, a free add-on that runs Windows programs
on Linux. Wine gets a folder of its own for OpenDigi and touches nothing else.

TO RUN
1. Install Wine once. In a terminal:
     Ubuntu, Mint, Debian:  sudo apt install wine
     Fedora:                sudo dnf install wine
     Arch, Manjaro:         sudo pacman -S wine
     openSUSE:              sudo zypper install wine
2. Keep these files together in a folder of your own, such as ~/OpenDigi.
   The program keeps your contacts beside itself, in the data folder.
3. In a terminal in that folder:  ./opendigi.sh
   The first start takes up to a minute. A message that "wine32 is missing" can be ignored.
4. In Settings enter your callsign, and choose your radio, its COM port (see below)
   and its sound input and output.
5. Press Radio to RTTY, and click between the two lines of a signal. The button beside
   Lock TX changes to PSK31 and back; with Auto on, OpenDigi does it by itself.

To put OpenDigi in your applications menu:  ./opendigi.sh --menu
Press F1 in the program for the User's Guide. Try sending with a dummy load first.

Without OpenLogBook, OpenDigi downloads the free callsign lists of the USA and Canada and
a country list (about 190 MB) soon after the first start, and renews them once a week.
Settings > Lookup turns this off.

CONNECTING A RADIO BY USB
Your radio's USB port has a COM number in Settings:
     /dev/ttyUSB0 is COM11, ttyUSB1 is COM12, and so on
     /dev/ttyACM0 is COM21, ttyACM1 is COM22, and so on
     ./opendigi.sh --ports  lists the ones connected now
The first time, Linux may not let you use the port. Run this, then log out and in:
     sudo usermod -aG dialout $USER        (Arch: uucp instead of dialout)
You can also use flrig or rigctld running on the same computer.

SOUND
The sound of the radio's USB port has the name that Linux gives it, often with "USB Audio"
or "PCM29xx Audio Codec" in it. Choose it for both input and output in Settings > Sound.
Connect the radio before you start OpenDigi. Set the levels with the Output and Input dials,
or in the sound settings of Linux.

OPENLOGBOOK
Both programs can run side by side. Put their folders beside each other, such as
~/OpenDigi and ~/OpenLogBook, and OpenDigi finds OpenLogBook's callsign lists too.

IF SOMETHING IS WRONG
     ./opendigi.sh --reset  sets up the Wine folder again. Contacts and settings are kept.
The Wine folder is ~/.local/share/opendigi/wine

FROM OPENRTTY
OpenDigi was called OpenRTTY before. To keep your contacts and settings, close OpenRTTY and
move its data folder into the new folder OpenDigi before the first start.

TO UPDATE
Close OpenDigi and unpack the new version over the old one. Your contacts and settings are
in the data folder, which stays as it is. The same data folder works on Windows.

Source code and new versions: https://github.com/AD8MP/OpenDigi
License: GNU General Public License v3.0, see LICENSE.txt
Parts made by others: see THIRD-PARTY-NOTICES.txt
