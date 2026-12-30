# UV-5R Mini apps by sandrexx

Four apps for the Baofeng UV-5R Mini with the [Open UV-5R Mini](https://github.com/MegaTheLEGEND/Open-UV5R-Mini) firmware.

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

## ZONEFLASH

Opens your zones in one step: pick a zone from the colored tiles, see its channels with name and frequency, listen and talk right there.

![ZoneFlash: zones, channels, a signal, talking, and the color sets](zoneflash/screens.png)

### Before you start

1. Make your zones on the web page: **Tools**, then **Zones**, and write them to the radio.
2. Install ZONEFLASH.
3. Optional, for opening it with one key: on the radio go to **MENU, SYSTEM, BUTTON MAP, = PRESS** and choose **ZONEFLASH**. Now a short press of the side key `=` opens it. Holding `=` keeps its own job (monitor, unless you changed it).

### How it works

1. **Zones.** The app always opens here. Each tile shows the zone's number, how many channels it has and the first 9 letters of its name. The zone in use is already highlighted. Press its number, or choose with UP / DOWN and press MENU. There are 8 zones a page; go on with DOWN to see the others.
2. **Channels.** Nine a page, with the full name and the receive frequency. The top bar shows the zone's full name and where you are (4/48). If you were already on a channel of this zone, the cursor starts there.
3. **Listen.** The radio follows the cursor: move with UP / DOWN and you hear that channel at once. The row turns green while there is a signal.
4. **Talk.** Press PTT and you transmit on the highlighted channel, with its own shift, tone and power. The app stays open. A red bar shows the frequency you are really transmitting on, so on a repeater you see the input. If the radio may not transmit there, a yellow bar says why.
5. **Stay or go back.** MENU closes the app and leaves the radio on that channel, in that zone: UP / DOWN on the main screen then move inside the zone. EXIT goes back to the zones and puts the radio back on the channel or frequency it had before.

It works on the selected side, shown at the top right (SIDE A or SIDE B). If that side was on a frequency (VFO), choosing a channel with MENU switches it to channels, and V/M brings your frequency back.

### Keys

| Key | Zones | Channels |
| --- | --- | --- |
| 1 - 9, 0 | open that zone (0 is zone 10) | |
| UP / DOWN | choose | choose, and listen to it |
| MENU | open the zone | stay on this channel and close the app |
| * | | next page |
| # | next color set | next color set |
| PTT | talks on the channel or frequency you had before | talks on the highlighted channel |
| EXIT or = | quit | back to the zones, everything as before |

### Colors

Press `#` to go through nine color sets: Meadow, Fire, Neon, Italy, Sea, Gold, Daylight, Candy, Army. The name shows at the bottom and the radio remembers your choice. Italy, Daylight and Candy have a light background.

### Good to know about ZONEFLASH

- It only reads your zones and channels. It never changes them.
- Look at the highlighted row before you press PTT: that is where you transmit.
- Dual watch waits while the app is open.
- "NO ZONES" means there are none in the radio yet: make them on the web page.

## Good to know

- ZONEFLASH was made and checked in the emulator with system 1.0.28.

- Made for system version d0be929 or newer. If the page says a function is missing, update the radio first.
- SAT TALK is a big app (over 16 KB): it needs a system with the 48 KB app slot, such as d0be929.
- Transmit only where your licence allows it. SAT TALK needs an amateur radio licence.

## Licence and credit

These apps are built on, and use parts of, **Open UV-5R Mini** by MegaTheLEGEND and its contributors:
https://github.com/MegaTheLEGEND/Open-UV5R-Mini

They are shared under the same licence, see [LICENSE.md](LICENSE.md): free to use, change and share with credit, not to be sold.
