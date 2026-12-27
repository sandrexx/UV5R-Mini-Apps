# UV-5R Mini apps by sandrexx

Three apps for the Baofeng UV-5R Mini with the [Open UV-5R Mini](https://github.com/MegaTheLEGEND/Open-UV5R-Mini) firmware.

**[Add these apps to the web page](https://megathelegend.github.io/Open-UV5R-Mini/remote.html?add=sandrexx/UV5R-Mini-Apps)**, then press Install on the one you want.

## SCAN ZONE

Tick one or more zones and the radio scans all their channels. It stops on a signal and stays there, and PTT answers on that channel.

| Key | What it does |
| --- | --- |
| MENU | tick a zone; on a signal, leave the app on that channel |
| * | all zones |
| # | start, or go on after a stop |
| 0 | skip this channel until the next start |
| EXIT | stop, then quit |
| PTT | talk, only while stopped on a channel |

The zones are the ones you make on the web page (Tools, then Zones). The app only reads them.

## FM STATIONS

Searches the FM broadcast band (87.5 - 108 MHz) and keeps the stations in a list with their names, taken from RDS or typed by hand.

| Key | In the list | While playing |
| --- | --- | --- |
| MENU | play | name the station, or add a new one |
| UP / DOWN | choose | next / previous station |
| * and # | star / search | volume |
| 0 | name | digits type a frequency |
| = | delete (press twice) | |
| A/B | | starred stations only |
| EXIT | quit | back to the list |

## SAT TALK

Talk through the FM amateur satellites, from anywhere. Type your locator (once) and the time: the radio works out the passes by itself, with no phone and no internet.

- Satellites: SO-50, SO-131, AO-123, RS95S, ISS, PO-101, AO-91. The list says which ones were active when the app was made.
- Next passes with time, height and direction, the Doppler corrected, the uplink frequency and tone set for you.
- Three screens for each pass, changed with MENU: numbers, sky (where to point the antenna), map with the orbit.
- PTT works as soon as a satellite is open, even before it rises.
- No clock at hand? Press # when it asks for the time, choose how high the pass is and press MENU when you hear the satellite.

| Key | In the list | On a satellite |
| --- | --- | --- |
| MENU | open | numbers, sky, map |
| UP / DOWN | choose | other passes |
| 0 | set the time | noise on / off |
| # | set the locator | volume (with *) |
| 1 / 3 | | time 5 seconds back / forward |
| 6 | | high / low power |
| PTT | | talk |
| EXIT | quit | back to the list |

**The orbits are inside the app and get old.** After 35 days it says OLD ORBITS: install the newest version from here.

## Good to know

- Made for system version d0be929 or newer. If the page says a function is missing, update the radio first.
- SAT TALK is a big app (over 16 KB): it needs a system with the 48 KB app slot, such as d0be929.
- Transmit only where your licence allows it. SAT TALK needs an amateur radio licence.

## Licence and credit

These apps are built on, and use parts of, **Open UV-5R Mini** by MegaTheLEGEND and its contributors:
https://github.com/MegaTheLEGEND/Open-UV5R-Mini

They are shared under the same licence, see [LICENSE.md](LICENSE.md): free to use, change and share with credit, not to be sold.
