# ESP32 WiFi Source Locator

A handheld tool that shows which way a WiFi transmitter is, and estimates where
it is on a map. It can listen for Bluetooth LE devices instead: trackers,
beacons, earbuds, watches.

Six Seeed XIAO ESP32 boards listen through six directional antennas arranged in
a ring. An M5Stack Tab5 compares what they hear, draws an arrow towards the
source, and builds a signal map as you walk. A GPS or RTK receiver is optional
and adds real coordinates. Everything sits in one 3D-printed holder with a
pistol grip.

It is a listening tool: it never joins, probes or disturbs the networks and
devices it hears.

[![The assembled locator: a printed hub with six antenna boards as spokes, a tablet on top and a grip underneath](docs/holder.png)](https://evilgenius79.github.io/Esp32-WiFi-source-locator/)

**[Open the interactive 3D model](https://evilgenius79.github.io/Esp32-WiFi-source-locator/)** to turn it, pull it apart and tap any
part to see what it is.

| Scan: pick a device | Hunt: follow the arrow |
| --- | --- |
| ![Scan screen](docs/scan.png) | ![Hunt screen](docs/hunt.png) |
| **Map: estimate a position** | **Map with GPS: just walk** |
| ![Map screen](docs/map.png) | ![Map screen with GPS](docs/map_gps.png) |
| **Bluetooth: what is nearby** | **Bluetooth: hunt a tracker** |
| ![Scan screen in Bluetooth mode](docs/ble_scan.png) | ![Hunt screen with a Bluetooth target](docs/ble_hunt.png) |

The screenshots come from the PC preview in `tab5/sim`, using simulated signals.

## In use

<img src="docs/in_use.jpg" width="360" alt="The finished unit held in one hand and aimed at a WiFi router on a dresser across the room. The arrow on its screen points straight ahead at the router.">

The first build, aimed at an access point across the room (circled, top). The
Hunt screen (circled, bottom) points straight at it: bearing 352, "straight
ahead", with the front antenna at -19 dBm and the other five 4 to 20 dB lower.
The network's name is covered in the photo.

## Contents

**Start here**

- [Status](#status): what has been proven on real hardware and what has not
- [How it works](#how-it-works)
- [What you need](#what-you-need)

**Build it**

1. [Print the holder](#1-print-the-holder)
2. [Flash the firmware](#2-flash-the-firmware)
3. [Wire it](#3-wire-it)
4. [First power-up](#4-first-power-up)

**Use it**

- [Using it](#using-it): [Scan](#scan), [Hunt](#hunt), [Map](#map), [Bluetooth LE](#bluetooth-le), [Nodes tab](#nodes-tab)
- [Troubleshooting](#troubleshooting)

**Options and background**

- [Antennas](#antennas)
- [GPS receiver](#gps-receiver-optional)
- [SD card log](#sd-card-log-optional)
- [Updating the nodes from the SD card](#updating-the-nodes-from-the-sd-card)
- [Remote nodes](#remote-nodes-optional)

**The project**

- [Roadmap](#roadmap): what is planned
- [Words used here](#words-used-here)
- [Developing](#developing)
- [Use it responsibly](#use-it-responsibly) and [Licence](#licence)
- [See it in 3D](#see-it-in-3d): a model you can turn, at the bottom of this page

## Status

This is a new project. One unit has been built. Please read this before you buy
parts.

| What | Where it stands |
| --- | --- |
| Scan and Hunt on WiFi | **Works** on the first build: a Tab5 with six XIAO ESP32-C3 nodes on the one-edge wiring. Scan lists real networks and clients, and Hunt points at the chosen one. |
| How accurate the arrow is | **Checked once, at close range.** Held about two metres from an access point in the same room and aimed at it, the arrow read straight ahead (bearing 352, 95 % confidence): the photo above. The builder's verdict after trying it: "works extremely well". Not measured at a distance, through walls or off to the sides. |
| Battery read-out, **Flip screen** | **Work** on that build. |
| GPS receiver | **Works.** A Quectel LG290P board on G7 was found without any setting up, at 460800 baud, and gave a fix from 7 satellites while still indoors. |
| Map | **Runs; accuracy not checked yet.** It records GPS readings and draws them. It has not been tried against a source at a known spot. On the first try, with every reading taken in one small patch, it named a spot 100 m away that those readings could not support. It now says "can't tell yet" in that case; that fix has not been back on hardware. |
| SD card log | The card is recognised. **The log files themselves have not been checked.** |
| Bluetooth LE mode, **Hide unnamed** | **Not run on hardware yet.** The firmware builds, the advertisement parser is unit-tested, and the screens are checked in the PC preview. |
| Updating the nodes from the SD card | **Not run on hardware yet.** The update logic is unit-tested on a PC against simulated nodes: lost and damaged pieces, slow wiring, a node that restarts half way, an update stopped at any point, firmware that does not start or cannot make itself heard. The screens are checked in the PC preview. How it behaves on the real wires, and the fall-back to the old firmware on a real node, have not been tried. |
| Remote nodes | **Not tried on hardware.** |
| XIAO S3 and C6 as nodes | **Compiled only.** The one build uses C3 boards. There is a specific doubt about the C6: in the version of the Arduino core this project builds with, the part that lets a node answer the Tab5 over the wires has code for the C3 and S3 but none for the C6. Nobody has tried one. The C3 is the safe choice. |
| Printed holder | **Printed and assembled once.** The antennas, tablet, cradle and handle fit. The cradle's corner brackets had to be notched by hand to free the Tab5's power button and Port A; the print file has since been changed to match. |
| Changed cradle, table stand | **Not printed yet.** |
| Locating maths, WiFi frame parser, Bluetooth parser, GPS parser | Unit-tested on a PC. |
| Screens | Checked in a PC preview with simulated signals. |

Bug reports and fixes are welcome, especially from first power-ups. What comes
next is in the [Roadmap](#roadmap).

## How it works

- **Scan.** The nodes hop across WiFi channels 1 to 13 and note every
  transmitter they hear: access points (with their names) and client devices
  (by MAC address). The Tab5 merges the lists; tap one to select it.
- **Hunt.** All nodes lock onto the target's channel and report the signal
  strength of every frame it sends. Each antenna "votes" for the direction it
  points, weighted by how strongly it hears the target, which gives the bearing
  arrow. The big number, the bar and the click rate rise as you get closer.
- **Map.** The Tab5 fits a distance-against-signal model to readings taken at
  different places and paints where the source most likely is. With GPS the
  readings are recorded as you walk; without it, or indoors, you tap the map
  where you are standing.
- **Bluetooth.** The same radios can listen for Bluetooth LE instead. Every
  Bluetooth LE device announces itself with short "advertisements", a few times
  a second or every couple of seconds. The nodes collect them, and Hunt and Map
  then work on a Bluetooth device exactly as they do on a WiFi one.

It is 2.4 GHz only: none of the XIAO C3, S3 or C6 has a 5 GHz radio.

Unfamiliar terms are explained under [Words used here](#words-used-here).

## What you need

For the build shown here, with six antennas:

| Qty | Part | Notes |
| --- | --- | --- |
| 1 | M5Stack Tab5 | Display and controller |
| 6 | Seeed XIAO ESP32-C3, -S3 or -C6 | Any mix. One per antenna. Only the C3 has been run so far. |
| 6 | 2.4 GHz PCB Yagi antenna with SMA connector | The holder is drawn for boards 50 mm wide at the connector end and 2 mm thick. See [Antennas](#antennas). |
| 6 | U.FL to SMA lead, 10 to 15 cm | XIAO to antenna |
| 1 | Printed holder | Five part designs, 13 pieces, plus an optional table stand. See [hardware/](hardware/README.md). |
| 24 | M3 x 12 screws, 20 M3 nuts, 6 small cable ties | 20 screws cap or pan head, 4 countersunk |
| 1 | I2C splitter board, or a scrap of stripboard | The junction for the four shared wires. A plain pin-header "I2C expansion board" with a Grove socket is ideal. |
| | Thin hook-up wire, heat-shrink tube | Solder the joints; push-on jumper sockets work loose in a handheld |
| 1 | Capacitor, 470 to 1000 uF, 10 V or more | Optional. Across 5V and GND at the junction. |
| 0-1 | GPS, GNSS or RTK receiver with a 3.3 V serial output | Optional. See [GPS receiver](#gps-receiver-optional). |
| 0-1 | microSD card, formatted FAT32 | Optional. Every hunt is logged to it, and it carries new firmware to the nodes. See [SD card log](#sd-card-log-optional) and [Updating the nodes](#updating-the-nodes-from-the-sd-card). |
| 0-8 | Extra XIAOs and USB power banks | Optional remote nodes for the map |

You also need a soldering iron, a 3D printer (or someone who has one) and a
computer with a USB cable for flashing.

The firmware accepts 3 to 8 antennas. The printable holder is drawn for six.

## Build it

Four steps: print, flash, wire, switch on. Flash the XIAOs before you solder
them in; it is much easier while they are loose.

### 1. Print the holder

Full instructions, settings and assembly steps are in
[hardware/README.md](hardware/README.md). Click a file to see it in 3D.

| File | Print | Size on the bed (mm) |
| --- | --- | --- |
| [hub.stl](hardware/stl/hub.stl) | 1 | 160 x 160 x 82 |
| [clamp.stl](hardware/stl/clamp.stl) | 6 | 15 x 40 x 4.8 |
| [cradle.stl](hardware/stl/cradle.stl) | 1 | 200 x 99 x 33 |
| [latch.stl](hardware/stl/latch.stl) | 4 | 20 x 9 x 3 |
| [handle.stl](hardware/stl/handle.stl) | 1 | 72 x 72 x 112 |
| [stand.stl](hardware/stl/stand.stl) | 1, optional | 190 x 190 x 74 |

All parts print without supports in PETG or PLA. If your antenna boards are a
different size, change two numbers in
[hardware/holder.scad](hardware/holder.scad) and re-export.

![Exploded view of the holder](docs/holder_exploded.png)

### 2. Flash the firmware

The firmware is built and uploaded with [PlatformIO](https://platformio.org/install/cli),
a free command-line tool. Ready-made files that need no tools are on the
[Roadmap](#roadmap).

1. Install PlatformIO and download this repository (the green **Code** button,
   then **Download ZIP**, or `git clone`).
2. Decide how you will wire the data lines (see [step 3](#3-wire-it)). If you
   choose the one-edge wiring, add `-DSAME_SIDE_WIRING` to every node's flags
   below.
3. Flash each XIAO with its own id, one at a time over USB, and **label it**.
   The id is the number of the antenna it will serve. The hub has the numbers
   0 to 5 on its clamp walls: 0 is the front antenna, and they go clockwise
   seen from above.
4. Flash the Tab5.

Pick the environment for the board: `c3`, `s3` or `c6`.

```sh
cd node
PLATFORMIO_BUILD_FLAGS="-DNODE_ID=0" pio run -e c3 -t upload
PLATFORMIO_BUILD_FLAGS="-DNODE_ID=1" pio run -e c3 -t upload
# ...and so on up to id 5

cd ../tab5
pio run -t upload
```

Add these to the flags where they apply. Every flag goes inside the same quotes
as the id, for example `"-DNODE_ID=0 -DSAME_SIDE_WIRING"`.

| Flag | When |
| --- | --- |
| `-DSAME_SIDE_WIRING` | You wire the data lines to D10 and D8 (see step 3). All the nodes must match. |
| `-DUSE_EXT_ANTENNA` | XIAO C6 only. It starts on its built-in antenna; this switches it to the U.FL connector. |

Good to know:

- **Windows PowerShell:** set the flags first with
  `$env:PLATFORMIO_BUILD_FLAGS="-DNODE_ID=1"`.
- **Checking or changing a node later:** open `pio device monitor`. Typing
  `info` shows the node's id, I2C address, data pins and which radio it is
  listening on. Typing `id 2` changes the id, which is stored on the node.
- **Updating:** nodes and Tab5 can be updated in either order, and old and new
  firmware work together for WiFi. Bluetooth needs both: a Tab5 that can ask
  for it, and nodes that know it. The Nodes tab marks a node that does not as
  *WiFi only*.
- **Updating the nodes later, without USB:** once a node runs firmware version
  4 or later, the Tab5 can send it new firmware from a file on its SD card. See
  [Updating the nodes from the SD card](#updating-the-nodes-from-the-sd-card).
- **Tab5 will not accept an upload:** hold its reset button for about two
  seconds until the LED blinks quickly, then try again.
- **Tab5 mounted the other way up:** tap **Flip screen** on the Nodes tab; it
  is remembered. To make it the starting state, build the Tab5 with
  `PLATFORMIO_BUILD_FLAGS="-DSCREEN_FLIP=1"`.

### 3. Wire it

All the XIAOs share four wires to the Tab5's **Port A**, the red Grove socket:
5V, GND and two data lines. The Tab5's battery powers everything through them.

![Wiring diagram: six XIAO nodes in parallel on four wires to the Tab5, and two wires to an optional GPS receiver](docs/wiring.svg)

#### Which XIAO pads

There are two ways to connect the data lines. Pick one and use it for every
node.

![Top view of a XIAO showing the pads used by the standard wiring and by the one-edge wiring](docs/xiao_pins.svg)

| | Standard | One edge |
| --- | --- | --- |
| 5V | 5V | 5V |
| GND | GND | GND |
| SDA (Tab5 G53) | D4 | D10 |
| SCL (Tab5 G54) | D5 | D8 |
| Build flag | none | `-DSAME_SIDE_WIRING` |

**One edge** puts all four wires on the same side of the board as 5V and GND,
which makes for a neater harness. Leave the 3V3 and D9 pads empty. D9 is the
BOOT pin on the XIAO C3: a bus line there can stop the board from starting.

Connect the splitter's power rail to the XIAO's **5V** pad, never to 3V3.

#### The junction

- Put a splitter board or a piece of stripboard at the centre of the hub, so
  every XIAO gets four short wires of about the same length. A cable tie around
  the centre column holds it. One lead then goes through a window at the foot
  of the column and up inside it to the tablet.
- Keep the total wiring under about 50 cm.
- Multiplexer-type hubs (TCA9548A or PCA9548A, such as M5Stack's PaHUB) work
  too: the Tab5 switches all their channels on.
- Solder the joints and sleeve them with heat-shrink. Thin stranded wire copes
  best with movement. Enamelled wire of 0.25 to 0.3 mm also works if you strip
  it fully, fix it down, and take care to tell the 24 identical wires apart.
- Support the wires a centimetre back from each joint with a cable tie, glue or
  UV resin, so they do not flex where the solder ends.

#### Power

- Six XIAOs draw roughly 0.5 A at 5 V while listening. On the Tab5's own battery
  (14.8 Wh) expect very roughly 2 to 3 hours. That is an estimate, not a
  measurement.
- The nodes start their radios one after another to keep the switch-on surge
  small. A 470 to 1000 uF capacitor across 5V and GND at the junction helps
  too. Mind its polarity.
- If nodes still reset or drop out, feed their 5V from a USB power bank instead,
  with its ground joined to the Tab5's.
- **Unplug the Tab5's cable from the junction before connecting any XIAO to a
  computer.** A XIAO's 5V pad is joined to its USB socket, so otherwise the
  computer feeds 5 V back into the tablet.
- The top bar shows the Tab5's battery level and whether it is charging. The
  level is worked out from the battery voltage, so treat it as a rough guide:
  it reads high while charging and sags under load. The battery charges through
  the Tab5's USB-C socket, also while the locator is running.

#### Before you solder all six

1. With only the Tab5 connected and running the firmware, measure the junction:
   5V should read about +5 V against GND.
2. Wire one XIAO and check it appears on the Nodes tab. If it does not, swap its
   SDA and SCL wires; that does no harm. Then wire the rest the same way.
3. If the *Errors* column on the Nodes tab keeps climbing later, add a 4.7 kOhm
   pull-up resistor from SDA to 3V3 and another from SCL to 3V3. Any XIAO's 3V3
   pad will do.

### 4. First power-up

The firmware is young, so check these in order:

1. The Tab5 shows the Scan screen in landscape. If it says "No sensor nodes
   found", see [Troubleshooting](#troubleshooting). If the picture is upside
   down for the way your Tab5 sits in the holder, tap **Flip screen** on the
   Nodes tab.
2. The Nodes tab lists every node with the right board type. *Errors* counts
   every exchange that had to be repeated; a few now and then are normal, a
   number that climbs steadily on one node points at that node's wiring.
3. Scan fills with your own access point within a few seconds.
4. Hunt your own access point from a few metres away. Every antenna should show
   a reading, and *Frames/s* should be around 10 or more.
5. Tap **Spin cal**, turn once on the spot, then check the arrow follows as you
   turn.
6. With a GPS receiver: the Nodes tab should show *on G.. @ ...* within about 15
   seconds, then a fix once its antenna sees the sky.

## Using it

Four tabs run along the top:

| Tab | What it is for |
| --- | --- |
| **Scan** | See what is transmitting nearby and pick one device |
| **Hunt** | An arrow towards that device, and how strong it is |
| **Map** | Where that device probably is, from readings taken as you move |
| **Nodes** | The health of each antenna's board, GPS and SD card, and a few settings |

The routine is always the same: pick a device on Scan, then tap **Hunt** or
**Map**. **Stop** lets the device go again.

### Scan

1. Wait a few seconds for the list to fill. The strongest signals are at the
   top.
2. Narrow it down if you like: **All**, **Access points** or **Clients**.
   **Hide unnamed** leaves out the networks that hide their name, and is
   remembered. **Clear** empties the list so it fills afresh.
3. Tap the device you want, then **Hunt** or **Map**.

**WiFi / Bluetooth** chooses what the antennas listen for. See
[Bluetooth LE](#bluetooth-le).

### Hunt

1. **The first time, calibrate.** Tap **Spin cal** and turn once on the spot
   over about 12 seconds, holding the unit level. This evens out differences
   between boards and antennas. It is remembered: do it again only after you
   change a board, an antenna or a lead.
2. **Follow the arrow**, watching that the signal number keeps rising. Turn
   slowly: readings are averaged over about half a second.

What the screen shows:

- **The arrow and the number in the ring:** the direction to the device, in
  degrees clockwise from straight ahead. FRONT is antenna 0. Beside it the
  screen says *confident direction* or *weak direction*; the arrow fades
  towards grey as the antennas agree less.
- **The big number:** signal strength in dBm. Closer to zero is stronger: -40
  is close, -80 is far or behind walls.
- **The coloured wedges and the row of numbers:** what each antenna hears.
- **Channel - and +:** the channel the nodes listen on, for when a client's
  channel was guessed wrong.
- **Sound:** a click that speeds up as the signal gets stronger.

### Map

Both kinds of map paint the same picture. **Warm colours mark where the source
could be, and dark areas are ruled out.** The cross-hair is the best estimate.
Coloured dots are your readings.

**With GPS (outdoors): just walk.**

- A reading is kept for every spot about 1.5 m apart. Standing still or passing
  again averages more samples into it. This also runs while you are on the Hunt
  tab.
- Walk in two directions, an L or a loop. Readings along one straight line
  cannot tell which side the source is on.
- The map is north-up and zooms by itself. It shows the distance and compass
  direction from you to the estimate, and its latitude and longitude.
- The map only names a spot when the readings can carry one:
  - **can't tell yet** means the signal was much the same everywhere you have
    been. Standing still gives this, however long you wait. Walk further.
  - **far off, E** means the source is well outside your walk. The direction is
    a guide, the distance is not. Head that way and it firms up.

**Without GPS (indoors), or with Position set to taps:**

- Choose an **Area** size that covers the space.
- Walk, and at each stop stand still for two seconds, then tap the map where
  you are standing.
- Three readings give a first estimate. Eight or more, spread out, give a much
  better one.

On either map, lower **Path loss n** in open space and raise it where there are
many walls. **Undo** removes the last reading and **Clear** removes them all.

### Bluetooth LE

Tap **Bluetooth** on the Scan tab. The nodes restart to change radio, which
takes about three seconds and empties the list; tap **WiFi** to go back. From
there on it is the same routine: pick a device, then **Hunt** or **Map**. The
spin calibration is shared, since it is the same radios and antennas.

The list shows **everything** the nodes hear. What is written on each row
depends on what the device sends:

- **Its name**, if it sends one. The nodes only listen, and many devices give
  their name only to something that asks for it, so expect a good share
  without one.
- Otherwise **what its advertisement gives away**: *Apple Find My device*
  (an AirTag, or another Apple device away from its owner), *Tile tracker*,
  *Samsung SmartTag*, *Google Find My Device tag*, *Chipolo tracker*, iBeacon,
  earbuds, heart-rate straps and the like, or just the maker (*Apple device*,
  *Microsoft device*...).
- **(no name)** when it says nothing we recognise.
- **private** beside the address means the device swaps its address for a new
  random one from time to time: most phones, watches and trackers do, anything
  from every few minutes to once a day.

Two buttons narrow the list, and both are off until you tap them:

- **Trackers** keeps only the rows recognised as location trackers. Tap
  **All** to see everything again. A tracker of a kind the firmware does not
  know still appears under **All**, without the label.
- **Hide unnamed** leaves out the **(no name)** rows.

Good to know:

- **A changed address ends the hunt.** The target is followed by its address.
  When that changes, Hunt shows "no signal" and the device turns up in the Scan
  list as a new entry: pick it again there. Bring the unit close to the thing
  first if you can; the strongest entry in the list is then the one you want.
- **Slow senders.** A tracker away from its owner advertises about once every
  two seconds, where an access point sends ten beacons a second. The arrow
  still works, from an average of the last few advertisements, but it needs
  several seconds to settle after you turn. Turn in steps and wait.
- **Range** is shorter than WiFi's: Bluetooth devices transmit at a small
  fraction of an access point's power.
- **Remote nodes** are not used in Bluetooth mode.
- The type labels come from published descriptions of those advertisements;
  they have not been checked against the real devices yet.

### Nodes tab

One row for each antenna's board:

| Column | Meaning |
| --- | --- |
| **Board** | Which XIAO it is, and the version of its firmware (*v4*). A node that shows no version runs firmware older than version 4. In Bluetooth mode a note beside it says *Bluetooth* (listening), *changing* (restarting), *WiFi only* (older firmware on that node) or *BLE failed* (its Bluetooth radio did not start). |
| **Signal** | How strongly it hears the target, or *scanning* |
| **Frames/s** | How many of the target's transmissions it catches each second |
| **Cal** | The correction from **Spin cal**, in dB. All zeros means it has not been done. |
| **Errors** | Exchanges with the Tab5 that had to be repeated |
| **Antenna direction** | Where that antenna points: 0 is straight ahead, clockwise seen from above. Change it with **-** and **+** if your ring is built differently. |

Below the list are the GPS and SD card states, and five buttons:

- **Even spacing** sets the antenna directions evenly round the circle.
- **Reset calibration** forgets the spin calibration.
- **Remote nodes** switches [remote nodes](#remote-nodes-optional) on or off.
- **Flip screen** turns the picture 180 degrees.
- **Update nodes** shows what node firmware the SD card holds and sends it to
  the nodes. It is lit when the card has something newer than a node runs. See
  [Updating the nodes from the SD card](#updating-the-nodes-from-the-sd-card).

### Good to know

- **Quiet targets.** A device only shows up while it transmits. Access points
  always do, about ten times a second. An idle phone may say nothing for many
  seconds, and the display shows "no signal" until it speaks again.
- **Private MAC addresses.** Phones that are not connected to a network use
  random, changing addresses and cannot be followed. Once connected, the address
  stays fixed for that network.
- **Wrong channel.** A client's channel is a best guess. If Hunt shows no
  signal, step the channel with **-** and **+**, or hunt the access point it
  talks to.
- **Reflections.** Indoors, signals bounce. Trust the trend over several steps
  more than any single reading, and expect map results to be good to a few
  metres, not centimetres.

## Troubleshooting

| What you see | What to check |
| --- | --- |
| "No sensor nodes found" | The lead is in the Tab5's **Port A** (the red socket). The junction reads about 5 V. SDA and SCL are not swapped: swapping them does no harm, so try it. The nodes were flashed with the flag that matches your wiring (`-DSAME_SIDE_WIRING` or none). |
| One node is missing from the Nodes tab | Its four wires. Its id: two nodes with the same id answer over each other. Plug it into a computer (after unplugging the Tab5's lead from the junction) and type `info` in `pio device monitor`. |
| *Errors* keeps climbing | Add the two 4.7 kOhm pull-up resistors described under [Before you solder all six](#before-you-solder-all-six). Shorten the wiring. |
| Nodes reset or drop out | Power. Add the capacitor at the junction, or feed the nodes from a power bank: see [Power](#power). |
| A node shows no signal while the others do | Its antenna lead: the small U.FL plug must click onto the XIAO. A node without an antenna hears almost nothing. |
| The arrow stays grey | The antennas must be directional: see [Antennas](#antennas). Run **Spin cal**. Check on the Nodes tab that the antenna directions match your ring. |
| The arrow points the wrong way round | The ids must go clockwise seen from above, with 0 at the front. Fix an id from the node's console (`id 2`), or change its direction on the Nodes tab. |
| Hunt says "no signal" | The device is quiet right now, or its channel was guessed wrong (step it with **-** and **+**), or it changed its address. See [Good to know](#good-to-know). |
| The screen is upside down | **Flip screen** on the Nodes tab. |
| The Tab5 will not accept an upload | Hold its reset button for about two seconds until the LED blinks quickly, then try again. |
| GPS: *not found* or *no NMEA* | The receiver's TX goes to one of the searched pins, and its ground to the Tab5's. Its serial output must be 3.3 V. Give the search 15 seconds. See [GPS receiver](#gps-receiver-optional). |
| GPS is found but there is no fix | The antenna needs open sky. Indoors, set **Position** to taps on the Map. |
| SD card: *not readable* | The card must be FAT32. Cards over 32 GB come as exFAT and have to be reformatted. |
| **Update nodes** says *needs one more update over USB first* | That node runs firmware older than version 4, which cannot take an update over the wires. Flash it over USB once more; after that the SD card will do. |
| New node firmware is on the card but no update is offered | The card is read when it goes in: take it out and put it back. The file must end in `.bin` and sit at the top of the card or in its `wsl` folder. Nothing is offered while you are hunting, or when the nodes already run that version. **Update nodes** on the Nodes tab shows what the card holds and why a file was turned down. |
| An update ends with *too much got lost on the wires*, or shows many pieces *repeated* | The same cure as for a climbing *Errors* count: the two pull-up resistors, shorter wiring. Then **Try those again**. The node still runs its old firmware meanwhile. |
| A node *went back to its old firmware* | The new firmware started, but the Tab5 did not hear it answer within 40 seconds, so the node dropped it. Tap **Try those again**. If it happens every time, that firmware file is at fault, not the node. |
| The Map says "can't tell yet" | The signal was much the same everywhere you have been. Walk further, in two directions. |
| The Bluetooth list stays empty | Open the Nodes tab and read the note beside each board. A node's console says more: `info` prints `radio=bluetooth`, how many advertisements it has heard and, after a failed start, the step it stopped at. |
| The battery percentage jumps about | It is worked out from the voltage, so it reads high on charge and sags under load. Treat it as a rough guide. |

Still stuck? Open an issue with a photo of the Nodes tab.

## Antennas

Direction finding relies on each node hearing better in one direction than the
others, so the antennas must be directional. With plain stock antennas there is
almost no difference between nodes and the arrow stays grey.

This build uses PCB Yagi antennas, the long boards with a row of stripes. They
have a fairly narrow beam, which is why it uses six of them rather than four:

| Antennas in the ring | Narrow beam, about 50 degrees | Wide beam, about 90 degrees |
| --- | --- | --- |
| 4 | 22 degrees average error, 38 in the gaps | 13 average, 20 worst |
| 6 | 10 average, 14 worst | 11 average, 12 worst |
| 8 | 7 average, 10 worst | 9 average, 11 worst |

These numbers are from a simulation with a noisy signal and assumed beam
shapes, not from measurements. Two things follow from them:

- Stand the boards **on edge**, with the stripes vertical. The beam is wider
  that way round, and it matches the vertical antennas most routers use. The
  holder does this.
- Use **six**, 60 degrees apart, or four wide-beam antennas such as patches.

Point the end with the short stripes outwards; the connector end is the back.

## GPS receiver (optional)

Any receiver that sends standard NMEA text works: u-blox (ZED-F9P, NEO-M8 or
M9), Quectel LC29H or LG290P, Unicore UM980 and so on. It needs two
connections, and a third if it has no power supply of its own:

| Receiver | Tab5 M5-Bus header |
| --- | --- |
| TX (serial out, 3.3 V) | **G7**, or another of the pins listed below |
| GND | GND |
| 5V in, if it needs power | 5V |

Nothing is ever sent to the receiver, so its RX pin can stay unconnected.

Fast receivers need no setting up: the serial buffer is sized for one that
fills a 460800 baud line with ten fixes a second, which is how a Quectel LG290P
arrives. Waveshare's LG290P board labels its NMEA output `TXD3`.

You do not have to say which pin or baud rate you used. The Tab5 watches these
pins for serial traffic, tries the common baud rates from 9600 to 921600, and
remembers what worked:

`G7, G38, G16, G17, G6, G3, G4, G2, G48, G47, G51, G45, G52, G18, G19, G5`

Do not use G35 or G37, which are not searched. G35 decides how the Tab5 starts,
so a receiver holding it low at power-up would stop it booting, and G37 is one
of the Tab5's own outputs.

The Nodes tab shows how the search is going: *searching...*, *not found* (no
traffic on those pins), *G7: no NMEA* (traffic, but not NMEA text), or
*on G7 @ 115200* followed by the fix. To use another pin, or to skip the
search, set it when you build:

```sh
cd tab5
PLATFORMIO_BUILD_FLAGS="-DGPS_RX_PIN=7 -DGPS_BAUD=115200" pio run -t upload
```

The receiver must output **GGA** sentences, which carry position and fix
quality. **RMC** adds your direction of travel, and the date for the SD card
log. The fix type is shown as GPS, DGPS, RTK float or RTK fixed. The Tab5 does
not supply RTK corrections; an uncorrected fix of about a metre is already
finer than signal strength can locate a transmitter.

A GPS receiver is not a compass. It knows which way you are **moving**, not
which way the unit is facing, so the Hunt arrow can only be laid on the map
while you walk with the unit pointing ahead of you.

## SD card log (optional)

Put a microSD card in the Tab5's slot and every hunt is written to it, so you
can look at a search afterwards in a spreadsheet or plot it on a map. Without a
card everything works as before.

- **The card must be FAT32.** Cards up to 32 GB normally are. Larger ones come
  formatted as exFAT and have to be reformatted; the Nodes tab says *not
  readable* if it cannot use the card.
- **One file per target:** `wsl/hunt0001.csv`, `hunt0002.csv` and so on. A file
  starts when you begin hunting or mapping a device and ends when you tap
  **Stop** or pick another one. A message shows the file name, and the Nodes
  tab shows it with a running row count.
- **Four rows a second** while the nodes are tracking, about 2 MB an hour.
- Rows reach the card every two seconds. Tap **Stop** before pulling the card
  or switching off, or the last two seconds may be missing.

| Column | Meaning |
| --- | --- |
| `ms` | Milliseconds since the Tab5 was switched on |
| `utc` | Date and time from the GPS receiver, if there is one |
| `lat`, `lon`, `fix`, `sats`, `hdop` | GPS position and its quality (`fix`: 1 GPS, 2 DGPS, 4 RTK fixed, 5 RTK float) |
| `course` | Direction of travel in degrees, while walking |
| `rssi` | Signal strength of the target on the strongest antenna, dBm |
| `bearing`, `conf` | The arrow on the Hunt screen: degrees clockwise from straight ahead, and confidence 0 to 1 |
| `raw_bearing`, `raw_conf` | The same from that instant's readings alone, before smoothing |
| `a0` ... `a7` | Signal strength on each antenna, dBm, after calibration |
| `pos_x`, `pos_y` | Your position on a GPS map, metres east and north of its origin |
| `est_x`, `est_y`, `est_lat`, `est_lon` | Where the map puts the source. Empty while the map cannot tell. |
| `readings` | Map readings taken so far |

A field is left empty when its value is not known at that moment. Lines that
start with `#` are notes: the target's address, name and channel, each
antenna's direction and calibration, and each reading tapped on the map. A new
note is written whenever one of those changes.

## Updating the nodes from the SD card

Once the nodes are soldered into the hub, their USB sockets are hard to get at.
So the Tab5 can give them new firmware itself: it reads the file from its
microSD card and sends it to one node after another over the same four wires it
talks to them on. No radio is used.

**This has not run on real hardware yet.** It is tested on a PC against
simulated nodes; see [Status](#status). The first tries on real nodes may well
turn up problems. A failed update leaves a node on the firmware it had.

### One last time over USB

Only node firmware from **version 4** on knows how to take an update. A node on
an older version has to be flashed over USB once more, as in
[step 2](#2-flash-the-firmware). The Nodes tab shows each node's version beside
its board; a node that shows none is older than 4.

### How to do it

1. Build the node firmware. One file serves every node of the same board type:

   ```sh
   cd node
   pio run -e c3        # or s3, c6
   ```

   The file is `node/.pio/build/c3/firmware.bin`. (`tools/build_firmware.sh`
   also writes it, as `firmware/node-update-xiao-c3.bin`.)
2. Copy it onto the microSD card: at the top of the card, or into its `wsl`
   folder. Any name will do as long as it ends in `.bin`.
3. Put the card into the Tab5. The card is read when it goes in, and when the
   Tab5 is switched on.
4. If the file is newer than what a node runs, the Tab5 offers the update by
   itself. Tap **Update ... nodes**. At any other time, **Update nodes** on the
   Nodes tab brings up the same screen; it also lets you send a file of the
   same version again.
5. Leave it to work. The nodes are done one after the other. Each one makes
   room, takes the firmware (a bar shows how far it is), checks it and restarts
   into it. **Stop** breaks off: the node in hand keeps its old firmware,
   unless it already has all of the new one, and the nodes still waiting are
   left alone.

![The update screen: two nodes updated, the third at 43 %, three waiting their turn](docs/update.png)

The screen while an update runs (from the PC preview).

Good to know:

- **A node stays who it is.** Its number and its data pins are kept through an
  update, whatever the file was built for. So the flags `-DNODE_ID=...` and
  `-DSAME_SIDE_WIRING` do not matter for this file. (Flashing a node over USB
  is different: that always makes it what the flashed firmware was built for.)
- **`-DUSE_EXT_ANTENNA` does matter.** It is part of the program. Build the file
  for XIAO C6 nodes with it, as before.
- **How long it takes.** Roughly a minute for each node on wiring that carries
  a fast bus, and up to about two and a half minutes on wiring that does not.
  These are estimates from the simulation, not measurements. The Tab5 tries
  400 kHz first, then 200, and otherwise sends at the usual 100 kHz. The speed
  in use is shown beside the bar.
- **Hunting waits.** While an update runs, the Tab5 talks to nobody else.
- **Several files on the card.** The newest version for each board type is
  used, so one card can carry files for C3, S3 and C6 nodes. The complete
  images that are flashed over USB at address 0x0 are recognised as well.
- **Files that are turned down:** node firmware older than version 4, firmware
  for remote nodes, the Tab5's own firmware, node firmware that needs a newer
  Tab5 firmware than the one running, and anything damaged or cut short. The
  screen names the file and says why.
- **Remote nodes** have no wires to the Tab5 and are still updated over USB.

### If something goes wrong

A node has room for two copies of its firmware. The new one goes into the spare
place, and the one that is running is not touched until the new one has arrived
whole and been checked.

| What happens | What the node does |
| --- | --- |
| The power goes, a wire comes off, or you tap **Stop** while the firmware is on its way | It keeps running the firmware it had. Told to stop, or having heard nothing more for 10 seconds, it restarts and carries on as before. |
| A piece arrives damaged or not at all | The Tab5 sends it again. Every piece carries a checksum, and the node only counts a piece once it is written. |
| The whole file arrives, but is not what was sent | The node checks it twice, against a checksum from the Tab5 and against the fingerprint (SHA-256) at the end of the file, and refuses it. |
| The new firmware starts, but cannot talk to the Tab5, or hangs | The new firmware is on trial. The Tab5 asks it what it runs and, once the answer has arrived in one piece, tells it to stay. If that has not happened within 40 seconds, the node goes back to the old firmware by itself. The Tab5 then reports *went back to its old firmware*. |

One case is not covered: new firmware that talks to the Tab5 perfectly well but
is broken in some other way. That node needs its USB cable again.

## Remote nodes (optional)

Extra XIAOs can sit at fixed spots and feed the map over ESP-NOW. They need
only power.

```sh
cd node
PLATFORMIO_BUILD_FLAGS="-DNODE_ID=0" pio run -e c3_remote -t upload   # shows up as R0
```

Then switch **Remote nodes** on, on the Nodes tab. It is off by default, and
while it is off the handheld never transmits anything.

A remote node finds the handheld by itself when you start tracking a target,
and appears on the Map and Nodes tabs. Drag it on the map to where it really
is. Leave the stock antenna on remote nodes: the map assumes they hear equally
well in every direction. In this mode the lowest-numbered wired node and each
remote node send short broadcast packets on the target's channel.

## Roadmap

Where the project is heading. Nothing here has a date, and the order is a plan,
not a promise. Ideas and help are welcome: open an issue.

### First: prove what is already built

These exist in the firmware or the print files but have not been through a
real test. [Status](#status) has the details.

- [ ] Bluetooth LE mode on real nodes
- [ ] The Bluetooth type labels, against real trackers and beacons
- [ ] **Hide unnamed**
- [ ] The Map with GPS, outdoors, against a source at a known spot
- [ ] The Map's "can't tell yet" and "far off" messages
- [ ] The SD card log: open a file and check its columns
- [ ] Updating the nodes from the SD card, on real nodes and real wiring
- [ ] Remote nodes
- [ ] XIAO S3 and C6 as nodes
- [ ] Print the changed cradle and the table stand
- [ ] Measure how accurate the arrow is, at several distances and angles

### Next

| Feature | What it adds | Needs |
| --- | --- | --- |
| **Fox beacon** | Firmware for a spare XIAO that transmits on a known channel. A hide-and-seek target and, more usefully, a known source for measuring how accurate the arrow really is. | One spare XIAO |
| **Bearing lines on the Map** | Today the Map works from signal strength alone and ignores the arrow. Each stop would draw a line towards the source, and the source is where the lines cross. That should be far more accurate, and it works for a source well outside your walk. | Firmware only while walking (it uses the GPS direction of travel) |
| **Compass support** | Bearing lines while standing still, or while sweeping the unit from side to side. | A compass module on the same four wires as the nodes |
| **Ready-made firmware files** | Download and flash from a web browser, with no PlatformIO to install. | Firmware files published with each release |
| **Wardriving and survey mode** | Log every network and Bluetooth device with its GPS position, and export for WiGLE or Google Earth. With bearing lines it could place each access point, not just record where it was heard. | Firmware only |
| **How sure is the Map** | Show the estimate as "about 40 m, give or take 15". | Firmware only |

### Ideas for later

| Idea | What it adds | Needs |
| --- | --- | --- |
| **Tracker-following alert** | In Bluetooth mode, warn when the same tracker stays with you as you move. | Firmware only. Trackers that change address limit how long one can be followed. |
| **Drone Remote ID** | Newer drones broadcast their identity and position over WiFi and Bluetooth. Decode that and point at the drone. | Firmware only |
| **Rogue access point check** | Flag a network name coming from an unexpected device, or bursts of disconnect frames, then hunt the source. | Firmware only |
| **Coverage survey** | Walk the house or the yard and get a strength map of your own WiFi. | Firmware only; reuses the Map |
| **Log viewer** | A web page that opens the SD card logs and replays a hunt on a map. | No firmware change |
| **Antenna pattern calibration** | Learn each antenna's real beam shape from the fox beacon, for a more accurate arrow than Spin cal alone gives. | The fox beacon |
| **Bluetooth names on request** | Ask devices for their names instead of only listening, so fewer rows say "(no name)". It makes the nodes transmit, so it would be a switch that is off by default. | Firmware only |
| **The Tab5 updating itself from the card** | The same for the Tab5's own firmware, so that no computer is needed after the first flash. | Firmware only |
| **A screen that turns itself** | Use the Tab5's motion sensor in place of the **Flip screen** button. | Firmware only |
| **GPS on the Tab5's USB port** | One cable in place of three soldered wires. | A USB serial driver in the Tab5 firmware, which would have to be written |
| **5 GHz** | Hunt networks on the 5 GHz band. | XIAO ESP32-C5 boards and 5 GHz antennas |
| **Other bands** | Sub-GHz remotes and sensors (CC1101), other 2.4 GHz radios (nRF24), or anything a software radio can tune. | Different radio boards and antennas: really a sister project |
| **Table stand in the 3D viewer** | See the stand in the interactive model. | The viewer only |

### Not planned

- **RTK corrections (NTRIP).** A plain GPS fix is already finer than signal
  strength can place a transmitter.
- **Anything that transmits at other people's devices.** No jamming, no
  disconnecting clients, no joining networks. This is a listening tool.

## Words used here

| Word | Meaning |
| --- | --- |
| **Access point (AP)** | The box that provides a WiFi network: a router, a mesh unit, a hotspot |
| **Client** | A device that uses a WiFi network: a phone, a laptop, a camera |
| **MAC address** | A device's hardware address, six pairs of letters and digits such as `3C:71:BF:00:05:A0`. It is how a client is told apart from the next one. |
| **Channel** | One of the 13 slices of the 2.4 GHz band. A network sits on one channel. |
| **dBm** | Signal strength. The numbers are negative, and closer to zero is stronger: -40 is very strong, -60 is good, -80 is weak. |
| **dB** | A difference in signal strength. 10 dB is ten times the power. |
| **Node** | One XIAO board with its antenna |
| **Bearing** | A direction as an angle. On Hunt it is degrees clockwise from straight ahead. |
| **Spin cal** | The one-off calibration: turn once on the spot so every antenna sees the same signal in turn |
| **Advertisement** | The short message a Bluetooth LE device sends out to announce itself |
| **Path loss n** | How fast a signal fades with distance: about 2 in the open, 3 to 4 through walls |
| **NMEA, GGA, RMC** | The text a GPS receiver sends. GGA carries the position, RMC the direction of travel and the date. |
| **RTK** | A way of correcting GPS to a few centimetres. Not needed here. |
| **I2C** | The two-wire link (SDA and SCL) between the Tab5 and the nodes |
| **ESP-NOW** | The short radio messages that remote nodes report with |

## Developing

| Path | What |
| --- | --- |
| `node/` | XIAO firmware: WiFi packet sniffer, Bluetooth LE scanner, I2C slave, ESP-NOW relay and remote node |
| `tab5/` | Tab5 firmware: `main.cpp` (hardware), `app.cpp` (logic and screens) |
| `tab5/sim/` | PC preview that renders the screens to image files |
| `common/` | Shared code: wire protocol, 802.11 frame parser, Bluetooth advertisement parser, NMEA parser, locating maths, log format, and sending new firmware to a node (`wsl_fw.h`) |
| `test/` | Unit tests that run on a PC, with stand-ins for the node bus and the nodes on it (`fw_fake.h`) |
| `hardware/` | The printable holder: OpenSCAD model, print files, assembly notes |
| `hardware/viewer/`, `docs/viewer/` | Source and output of the interactive 3D viewer |
| `docs/make_diagrams.py` | Draws the wiring and pin diagrams |

```sh
# Unit tests
g++ -std=c++17 -Wall -I common test/test_locate.cpp -o /tmp/test_locate && /tmp/test_locate

# Screen preview (after one `pio run` in tab5/); writes images to tab5/sim/out
tab5/sim/build.sh

# Ready-to-flash firmware files in firmware/, one per node id plus the Tab5.
# Each is a complete image to write at address 0x0 with esptool or a browser flasher.
# FLIP=1 builds the Tab5 with its screen turned 180 degrees.
# tab5-update.bin goes at 0x10000 instead: it updates a Tab5 that already runs
# this firmware and keeps its saved settings, which a complete image erases.
# node-update-xiao-c3.bin is for the Tab5's SD card: the Tab5 sends it to the nodes.
tools/build_firmware.sh

# What the Tab5 would make of a firmware file: its version, its board, or why not
/tmp/test_locate firmware/node-update-xiao-c3.bin

# Print files, pictures and the 3D viewer, after changing hardware/holder.scad
hardware/build.sh

# Put the rebuilt viewer online (GitHub Pages serves the gh-pages branch)
hardware/viewer/publish.sh
```

## Use it responsibly

Only use this on networks and devices you own or are authorised to investigate.
Laws on monitoring radio traffic differ between countries; check yours.

## Licence

[MIT](LICENSE). Build it, change it, share it.

## See it in 3D

Drag the model below to turn it and scroll to zoom. It is a simplified outline
of the assembled unit. The [full-colour interactive model](https://evilgenius79.github.io/Esp32-WiFi-source-locator/) shows every
part, with a slider that pulls them apart. Each print file also opens as a 3D
model on GitHub: see the table under [Print the holder](#1-print-the-holder).

This section is last on purpose: where the model cannot be drawn, it appears as
a very long block of numbers.

<!-- model:start (generated by hardware/viewer/build.py from the real model; do not edit by hand) -->
```stl
solid holder
facet normal 1 0 0
outer loop
vertex -2 38 19.5
vertex -2 78 4
vertex -2 78 19.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -2 78 4
vertex -2 38 19.5
vertex -2 38 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -7 78 19.5
vertex -2 38 19.5
vertex -2 78 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -2 38 19.5
vertex -7 78 19.5
vertex -7 38 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -7 38 4
vertex -2 78 4
vertex -2 38 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -2 78 4
vertex -7 38 4
vertex -7 78 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -7 38 4
vertex -7 78 19.5
vertex -7 78 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -7 78 19.5
vertex -7 38 4
vertex -7 38 19.5
endloop
endfacet
facet normal 0 1 0
outer loop
vertex -2 78 4
vertex -7 78 19.5
vertex -2 78 19.5
endloop
endfacet
facet normal 0 1 0
outer loop
vertex -7 78 19.5
vertex -2 78 4
vertex -7 78 4
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -7 38 4
vertex -2 38 19.5
vertex -7 38 19.5
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -2 38 19.5
vertex -7 38 4
vertex -2 38 4
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 7 38 19.5
vertex 7 78 4
vertex 7 78 19.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 7 78 4
vertex 7 38 19.5
vertex 7 38 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 2 78 19.5
vertex 7 38 19.5
vertex 7 78 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 7 38 19.5
vertex 2 78 19.5
vertex 2 38 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 2 38 4
vertex 7 78 4
vertex 7 38 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 7 78 4
vertex 2 38 4
vertex 2 78 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 2 38 4
vertex 2 78 19.5
vertex 2 78 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 2 78 19.5
vertex 2 38 4
vertex 2 38 19.5
endloop
endfacet
facet normal 0 1 0
outer loop
vertex 7 78 4
vertex 2 78 19.5
vertex 7 78 19.5
endloop
endfacet
facet normal 0 1 0
outer loop
vertex 2 78 19.5
vertex 7 78 4
vertex 2 78 4
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 2 38 4
vertex 7 38 19.5
vertex 2 38 19.5
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 7 38 19.5
vertex 2 38 4
vertex 7 38 4
endloop
endfacet
facet normal 0 0.09 1
outer loop
vertex -1.5 167 44
vertex 1.5 62 54
vertex 1.5 167 44
endloop
endfacet
facet normal 0 0.09 1
outer loop
vertex 1.5 62 54
vertex -1.5 167 44
vertex -1.5 62 54
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -1.5 62 4
vertex -1.5 167 44
vertex -1.5 167 14
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -1.5 167 44
vertex -1.5 62 4
vertex -1.5 62 54
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 1.5 62 54
vertex 1.5 167 14
vertex 1.5 167 44
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 1.5 167 14
vertex 1.5 62 54
vertex 1.5 62 4
endloop
endfacet
facet normal 0 1 0
outer loop
vertex 1.5 167 14
vertex -1.5 167 44
vertex 1.5 167 44
endloop
endfacet
facet normal 0 1 0
outer loop
vertex -1.5 167 44
vertex 1.5 167 14
vertex -1.5 167 14
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -1.5 62 4
vertex 1.5 62 54
vertex -1.5 62 54
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 1.5 62 54
vertex -1.5 62 4
vertex 1.5 62 4
endloop
endfacet
facet normal 0 0.09 -1
outer loop
vertex -1.5 62 4
vertex 1.5 167 14
vertex 1.5 62 4
endloop
endfacet
facet normal 0 0.09 -1
outer loop
vertex 1.5 167 14
vertex -1.5 62 4
vertex -1.5 167 14
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex 32 20.5 4
vertex 66.5 40.5 19.5
vertex 32 20.5 19.5
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex 66.5 40.5 19.5
vertex 32 20.5 4
vertex 66.5 40.5 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 64 45 19.5
vertex 32 20.5 19.5
vertex 66.5 40.5 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 32 20.5 19.5
vertex 64 45 19.5
vertex 29.5 25 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 32 20.5 4
vertex 64 45 4
vertex 66.5 40.5 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 64 45 4
vertex 32 20.5 4
vertex 29.5 25 4
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex 64 45 4
vertex 29.5 25 19.5
vertex 64 45 19.5
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex 29.5 25 19.5
vertex 64 45 4
vertex 29.5 25 4
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex 66.5 40.5 19.5
vertex 64 45 4
vertex 64 45 19.5
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex 64 45 4
vertex 66.5 40.5 19.5
vertex 66.5 40.5 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex 32 20.5 4
vertex 29.5 25 19.5
vertex 29.5 25 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex 29.5 25 19.5
vertex 32 20.5 4
vertex 32 20.5 19.5
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex 36.5 13 4
vertex 71 33 19.5
vertex 36.5 13 19.5
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex 71 33 19.5
vertex 36.5 13 4
vertex 71 33 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 68.5 37.5 19.5
vertex 36.5 13 19.5
vertex 71 33 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 36.5 13 19.5
vertex 68.5 37.5 19.5
vertex 34 17.5 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 36.5 13 4
vertex 68.5 37.5 4
vertex 71 33 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 68.5 37.5 4
vertex 36.5 13 4
vertex 34 17.5 4
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex 68.5 37.5 4
vertex 34 17.5 19.5
vertex 68.5 37.5 19.5
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex 34 17.5 19.5
vertex 68.5 37.5 4
vertex 34 17.5 4
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex 71 33 19.5
vertex 68.5 37.5 4
vertex 68.5 37.5 19.5
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex 68.5 37.5 4
vertex 71 33 19.5
vertex 71 33 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex 36.5 13 4
vertex 34 17.5 19.5
vertex 34 17.5 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex 34 17.5 19.5
vertex 36.5 13 4
vertex 36.5 13 19.5
endloop
endfacet
facet normal 0.08 0.04 1
outer loop
vertex 144 85 44
vertex 54.5 29.5 54
vertex 145.5 82 44
endloop
endfacet
facet normal 0.08 0.04 1
outer loop
vertex 54.5 29.5 54
vertex 144 85 44
vertex 53 32.5 54
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex 144 85 14
vertex 53 32.5 54
vertex 144 85 44
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex 53 32.5 54
vertex 144 85 14
vertex 53 32.5 4
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex 54.5 29.5 54
vertex 145.5 82 14
vertex 145.5 82 44
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex 145.5 82 14
vertex 54.5 29.5 54
vertex 54.5 29.5 4
endloop
endfacet
facet normal 0.89 0.45 0
outer loop
vertex 145.5 82 44
vertex 144 85 14
vertex 144 85 44
endloop
endfacet
facet normal 0.89 0.45 0
outer loop
vertex 144 85 14
vertex 145.5 82 44
vertex 145.5 82 14
endloop
endfacet
facet normal -0.89 -0.45 0
outer loop
vertex 54.5 29.5 4
vertex 53 32.5 54
vertex 53 32.5 4
endloop
endfacet
facet normal -0.89 -0.45 0
outer loop
vertex 53 32.5 54
vertex 54.5 29.5 4
vertex 54.5 29.5 54
endloop
endfacet
facet normal 0.08 0.04 -1
outer loop
vertex 54.5 29.5 4
vertex 144 85 14
vertex 145.5 82 14
endloop
endfacet
facet normal 0.08 0.04 -1
outer loop
vertex 144 85 14
vertex 54.5 29.5 4
vertex 53 32.5 4
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex 34 -17.5 4
vertex 68.5 -37.5 19.5
vertex 34 -17.5 19.5
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex 68.5 -37.5 19.5
vertex 34 -17.5 4
vertex 68.5 -37.5 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 36.5 -13 19.5
vertex 68.5 -37.5 19.5
vertex 71 -33 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 68.5 -37.5 19.5
vertex 36.5 -13 19.5
vertex 34 -17.5 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 68.5 -37.5 4
vertex 36.5 -13 4
vertex 71 -33 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 36.5 -13 4
vertex 68.5 -37.5 4
vertex 34 -17.5 4
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex 71 -33 4
vertex 36.5 -13 19.5
vertex 71 -33 19.5
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex 36.5 -13 19.5
vertex 71 -33 4
vertex 36.5 -13 4
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex 68.5 -37.5 19.5
vertex 71 -33 4
vertex 71 -33 19.5
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex 71 -33 4
vertex 68.5 -37.5 19.5
vertex 68.5 -37.5 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex 34 -17.5 4
vertex 36.5 -13 19.5
vertex 36.5 -13 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex 36.5 -13 19.5
vertex 34 -17.5 4
vertex 34 -17.5 19.5
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex 29.5 -25 4
vertex 64 -45 19.5
vertex 29.5 -25 19.5
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex 64 -45 19.5
vertex 29.5 -25 4
vertex 64 -45 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 32 -20.5 19.5
vertex 64 -45 19.5
vertex 66.5 -40.5 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 64 -45 19.5
vertex 32 -20.5 19.5
vertex 29.5 -25 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 64 -45 4
vertex 32 -20.5 4
vertex 66.5 -40.5 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 32 -20.5 4
vertex 64 -45 4
vertex 29.5 -25 4
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex 66.5 -40.5 4
vertex 32 -20.5 19.5
vertex 66.5 -40.5 19.5
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex 32 -20.5 19.5
vertex 66.5 -40.5 4
vertex 32 -20.5 4
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex 64 -45 19.5
vertex 66.5 -40.5 4
vertex 66.5 -40.5 19.5
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex 66.5 -40.5 4
vertex 64 -45 19.5
vertex 64 -45 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex 29.5 -25 4
vertex 32 -20.5 19.5
vertex 32 -20.5 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex 32 -20.5 19.5
vertex 29.5 -25 4
vertex 29.5 -25 19.5
endloop
endfacet
facet normal 0.08 -0.04 1
outer loop
vertex 54.5 -29.5 54
vertex 144 -85 44
vertex 145.5 -82 44
endloop
endfacet
facet normal 0.08 -0.04 1
outer loop
vertex 144 -85 44
vertex 54.5 -29.5 54
vertex 53 -32.5 54
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex 145.5 -82 14
vertex 54.5 -29.5 54
vertex 145.5 -82 44
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex 54.5 -29.5 54
vertex 145.5 -82 14
vertex 54.5 -29.5 4
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex 53 -32.5 54
vertex 144 -85 14
vertex 144 -85 44
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex 144 -85 14
vertex 53 -32.5 54
vertex 53 -32.5 4
endloop
endfacet
facet normal 0.89 -0.45 0
outer loop
vertex 144 -85 44
vertex 145.5 -82 14
vertex 145.5 -82 44
endloop
endfacet
facet normal 0.89 -0.45 0
outer loop
vertex 145.5 -82 14
vertex 144 -85 44
vertex 144 -85 14
endloop
endfacet
facet normal -0.89 0.45 0
outer loop
vertex 53 -32.5 4
vertex 54.5 -29.5 54
vertex 54.5 -29.5 4
endloop
endfacet
facet normal -0.89 0.45 0
outer loop
vertex 54.5 -29.5 54
vertex 53 -32.5 4
vertex 53 -32.5 54
endloop
endfacet
facet normal 0.08 -0.04 -1
outer loop
vertex 144 -85 14
vertex 54.5 -29.5 4
vertex 145.5 -82 14
endloop
endfacet
facet normal 0.08 -0.04 -1
outer loop
vertex 54.5 -29.5 4
vertex 144 -85 14
vertex 53 -32.5 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 2 -78 4
vertex 2 -38 19.5
vertex 2 -38 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 2 -38 19.5
vertex 2 -78 4
vertex 2 -78 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 2 -38 19.5
vertex 7 -78 19.5
vertex 7 -38 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 7 -78 19.5
vertex 2 -38 19.5
vertex 2 -78 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 2 -78 4
vertex 7 -38 4
vertex 7 -78 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 7 -38 4
vertex 2 -78 4
vertex 2 -38 4
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 7 -78 19.5
vertex 7 -38 4
vertex 7 -38 19.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 7 -38 4
vertex 7 -78 19.5
vertex 7 -78 4
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 2 -78 4
vertex 7 -78 19.5
vertex 2 -78 19.5
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 7 -78 19.5
vertex 2 -78 4
vertex 7 -78 4
endloop
endfacet
facet normal 0 1 0
outer loop
vertex 7 -38 4
vertex 2 -38 19.5
vertex 7 -38 19.5
endloop
endfacet
facet normal 0 1 0
outer loop
vertex 2 -38 19.5
vertex 7 -38 4
vertex 2 -38 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -7 -78 4
vertex -7 -38 19.5
vertex -7 -38 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -7 -38 19.5
vertex -7 -78 4
vertex -7 -78 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -7 -38 19.5
vertex -2 -78 19.5
vertex -2 -38 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -2 -78 19.5
vertex -7 -38 19.5
vertex -7 -78 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -7 -78 4
vertex -2 -38 4
vertex -2 -78 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -2 -38 4
vertex -7 -78 4
vertex -7 -38 4
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -2 -78 19.5
vertex -2 -38 4
vertex -2 -38 19.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -2 -38 4
vertex -2 -78 19.5
vertex -2 -78 4
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -7 -78 4
vertex -2 -78 19.5
vertex -7 -78 19.5
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -2 -78 19.5
vertex -7 -78 4
vertex -2 -78 4
endloop
endfacet
facet normal 0 1 0
outer loop
vertex -2 -38 4
vertex -7 -38 19.5
vertex -2 -38 19.5
endloop
endfacet
facet normal 0 1 0
outer loop
vertex -7 -38 19.5
vertex -2 -38 4
vertex -7 -38 4
endloop
endfacet
facet normal 0 -0.09 1
outer loop
vertex -1.5 -62 54
vertex 1.5 -167 44
vertex 1.5 -62 54
endloop
endfacet
facet normal 0 -0.09 1
outer loop
vertex 1.5 -167 44
vertex -1.5 -62 54
vertex -1.5 -167 44
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 1.5 -167 44
vertex 1.5 -62 4
vertex 1.5 -62 54
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 1.5 -62 4
vertex 1.5 -167 44
vertex 1.5 -167 14
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -1.5 -167 14
vertex -1.5 -62 54
vertex -1.5 -62 4
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -1.5 -62 54
vertex -1.5 -167 14
vertex -1.5 -167 44
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -1.5 -167 14
vertex 1.5 -167 44
vertex -1.5 -167 44
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 1.5 -167 44
vertex -1.5 -167 14
vertex 1.5 -167 14
endloop
endfacet
facet normal 0 1 0
outer loop
vertex 1.5 -62 4
vertex -1.5 -62 54
vertex 1.5 -62 54
endloop
endfacet
facet normal 0 1 0
outer loop
vertex -1.5 -62 54
vertex 1.5 -62 4
vertex -1.5 -62 4
endloop
endfacet
facet normal 0 -0.09 -1
outer loop
vertex -1.5 -167 14
vertex 1.5 -62 4
vertex 1.5 -167 14
endloop
endfacet
facet normal 0 -0.09 -1
outer loop
vertex 1.5 -62 4
vertex -1.5 -167 14
vertex -1.5 -62 4
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex -32 -20.5 4
vertex -66.5 -40.5 19.5
vertex -32 -20.5 19.5
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex -66.5 -40.5 19.5
vertex -32 -20.5 4
vertex -66.5 -40.5 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -32 -20.5 19.5
vertex -64 -45 19.5
vertex -29.5 -25 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -64 -45 19.5
vertex -32 -20.5 19.5
vertex -66.5 -40.5 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -64 -45 4
vertex -32 -20.5 4
vertex -29.5 -25 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -32 -20.5 4
vertex -64 -45 4
vertex -66.5 -40.5 4
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex -64 -45 4
vertex -29.5 -25 19.5
vertex -64 -45 19.5
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex -29.5 -25 19.5
vertex -64 -45 4
vertex -29.5 -25 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex -64 -45 4
vertex -66.5 -40.5 19.5
vertex -66.5 -40.5 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex -66.5 -40.5 19.5
vertex -64 -45 4
vertex -64 -45 19.5
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex -29.5 -25 19.5
vertex -32 -20.5 4
vertex -32 -20.5 19.5
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex -32 -20.5 4
vertex -29.5 -25 19.5
vertex -29.5 -25 4
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex -36.5 -13 4
vertex -71 -33 19.5
vertex -36.5 -13 19.5
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex -71 -33 19.5
vertex -36.5 -13 4
vertex -71 -33 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -36.5 -13 19.5
vertex -68.5 -37.5 19.5
vertex -34 -17.5 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -68.5 -37.5 19.5
vertex -36.5 -13 19.5
vertex -71 -33 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -68.5 -37.5 4
vertex -36.5 -13 4
vertex -34 -17.5 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -36.5 -13 4
vertex -68.5 -37.5 4
vertex -71 -33 4
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex -68.5 -37.5 4
vertex -34 -17.5 19.5
vertex -68.5 -37.5 19.5
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex -34 -17.5 19.5
vertex -68.5 -37.5 4
vertex -34 -17.5 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex -68.5 -37.5 4
vertex -71 -33 19.5
vertex -71 -33 4
endloop
endfacet
facet normal -0.87 -0.49 0
outer loop
vertex -71 -33 19.5
vertex -68.5 -37.5 4
vertex -68.5 -37.5 19.5
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex -34 -17.5 19.5
vertex -36.5 -13 4
vertex -36.5 -13 19.5
endloop
endfacet
facet normal 0.87 0.49 0
outer loop
vertex -36.5 -13 4
vertex -34 -17.5 19.5
vertex -34 -17.5 4
endloop
endfacet
facet normal -0.08 -0.04 1
outer loop
vertex -54.5 -29.5 54
vertex -144 -85 44
vertex -53 -32.5 54
endloop
endfacet
facet normal -0.08 -0.04 1
outer loop
vertex -144 -85 44
vertex -54.5 -29.5 54
vertex -145.5 -82 44
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex -144 -85 14
vertex -53 -32.5 54
vertex -144 -85 44
endloop
endfacet
facet normal 0.5 -0.87 0
outer loop
vertex -53 -32.5 54
vertex -144 -85 14
vertex -53 -32.5 4
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex -54.5 -29.5 54
vertex -145.5 -82 14
vertex -145.5 -82 44
endloop
endfacet
facet normal -0.5 0.87 0
outer loop
vertex -145.5 -82 14
vertex -54.5 -29.5 54
vertex -54.5 -29.5 4
endloop
endfacet
facet normal -0.89 -0.45 0
outer loop
vertex -144 -85 14
vertex -145.5 -82 44
vertex -145.5 -82 14
endloop
endfacet
facet normal -0.89 -0.45 0
outer loop
vertex -145.5 -82 44
vertex -144 -85 14
vertex -144 -85 44
endloop
endfacet
facet normal 0.89 0.45 0
outer loop
vertex -53 -32.5 54
vertex -54.5 -29.5 4
vertex -54.5 -29.5 54
endloop
endfacet
facet normal 0.89 0.45 0
outer loop
vertex -54.5 -29.5 4
vertex -53 -32.5 54
vertex -53 -32.5 4
endloop
endfacet
facet normal -0.08 -0.04 -1
outer loop
vertex -144 -85 14
vertex -54.5 -29.5 4
vertex -53 -32.5 4
endloop
endfacet
facet normal -0.08 -0.04 -1
outer loop
vertex -54.5 -29.5 4
vertex -144 -85 14
vertex -145.5 -82 14
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex -34 17.5 4
vertex -68.5 37.5 19.5
vertex -34 17.5 19.5
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex -68.5 37.5 19.5
vertex -34 17.5 4
vertex -68.5 37.5 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -68.5 37.5 19.5
vertex -36.5 13 19.5
vertex -34 17.5 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -36.5 13 19.5
vertex -68.5 37.5 19.5
vertex -71 33 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -36.5 13 4
vertex -68.5 37.5 4
vertex -34 17.5 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -68.5 37.5 4
vertex -36.5 13 4
vertex -71 33 4
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex -71 33 4
vertex -36.5 13 19.5
vertex -71 33 19.5
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex -36.5 13 19.5
vertex -71 33 4
vertex -36.5 13 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex -71 33 4
vertex -68.5 37.5 19.5
vertex -68.5 37.5 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex -68.5 37.5 19.5
vertex -71 33 4
vertex -71 33 19.5
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex -36.5 13 19.5
vertex -34 17.5 4
vertex -34 17.5 19.5
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex -34 17.5 4
vertex -36.5 13 19.5
vertex -36.5 13 4
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex -29.5 25 4
vertex -64 45 19.5
vertex -29.5 25 19.5
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex -64 45 19.5
vertex -29.5 25 4
vertex -64 45 4
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -64 45 19.5
vertex -32 20.5 19.5
vertex -29.5 25 19.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -32 20.5 19.5
vertex -64 45 19.5
vertex -66.5 40.5 19.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -32 20.5 4
vertex -64 45 4
vertex -29.5 25 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -64 45 4
vertex -32 20.5 4
vertex -66.5 40.5 4
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex -66.5 40.5 4
vertex -32 20.5 19.5
vertex -66.5 40.5 19.5
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex -32 20.5 19.5
vertex -66.5 40.5 4
vertex -32 20.5 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex -66.5 40.5 4
vertex -64 45 19.5
vertex -64 45 4
endloop
endfacet
facet normal -0.87 0.49 0
outer loop
vertex -64 45 19.5
vertex -66.5 40.5 4
vertex -66.5 40.5 19.5
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex -32 20.5 19.5
vertex -29.5 25 4
vertex -29.5 25 19.5
endloop
endfacet
facet normal 0.87 -0.49 0
outer loop
vertex -29.5 25 4
vertex -32 20.5 19.5
vertex -32 20.5 4
endloop
endfacet
facet normal -0.08 0.04 1
outer loop
vertex -144 85 44
vertex -54.5 29.5 54
vertex -53 32.5 54
endloop
endfacet
facet normal -0.08 0.04 1
outer loop
vertex -54.5 29.5 54
vertex -144 85 44
vertex -145.5 82 44
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex -145.5 82 14
vertex -54.5 29.5 54
vertex -145.5 82 44
endloop
endfacet
facet normal -0.5 -0.87 0
outer loop
vertex -54.5 29.5 54
vertex -145.5 82 14
vertex -54.5 29.5 4
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex -53 32.5 54
vertex -144 85 14
vertex -144 85 44
endloop
endfacet
facet normal 0.5 0.87 0
outer loop
vertex -144 85 14
vertex -53 32.5 54
vertex -53 32.5 4
endloop
endfacet
facet normal -0.89 0.45 0
outer loop
vertex -145.5 82 14
vertex -144 85 44
vertex -144 85 14
endloop
endfacet
facet normal -0.89 0.45 0
outer loop
vertex -144 85 44
vertex -145.5 82 14
vertex -145.5 82 44
endloop
endfacet
facet normal 0.89 -0.45 0
outer loop
vertex -54.5 29.5 54
vertex -53 32.5 4
vertex -53 32.5 54
endloop
endfacet
facet normal 0.89 -0.45 0
outer loop
vertex -53 32.5 4
vertex -54.5 29.5 54
vertex -54.5 29.5 4
endloop
endfacet
facet normal -0.08 0.04 -1
outer loop
vertex -54.5 29.5 4
vertex -144 85 14
vertex -53 32.5 4
endloop
endfacet
facet normal -0.08 0.04 -1
outer loop
vertex -144 85 14
vertex -54.5 29.5 4
vertex -145.5 82 14
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -30 -33 63
vertex -30 31.5 92
vertex -30 33 87
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -30 31.5 92
vertex -30 -33 63
vertex -30 -35 67.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -59 31.5 92
vertex -59 -33 63
vertex -59 33 87
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -59 -33 63
vertex -59 31.5 92
vertex -59 -35 67.5
endloop
endfacet
facet normal 0 -0.96 -0.29
outer loop
vertex -59 33 87
vertex -30 31.5 92
vertex -59 31.5 92
endloop
endfacet
facet normal 0 -0.96 -0.29
outer loop
vertex -30 31.5 92
vertex -59 33 87
vertex -30 33 87
endloop
endfacet
facet normal 0 0.91 0.41
outer loop
vertex -30 -33 63
vertex -59 -35 67.5
vertex -30 -35 67.5
endloop
endfacet
facet normal 0 0.91 0.41
outer loop
vertex -59 -35 67.5
vertex -30 -33 63
vertex -59 -33 63
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 59 -33 63
vertex 59 31.5 92
vertex 59 33 87
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 59 31.5 92
vertex 59 -33 63
vertex 59 -35 67.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 30 31.5 92
vertex 30 -33 63
vertex 30 33 87
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 30 -33 63
vertex 30 31.5 92
vertex 30 -35 67.5
endloop
endfacet
facet normal 0 -0.96 -0.29
outer loop
vertex 30 33 87
vertex 59 31.5 92
vertex 30 31.5 92
endloop
endfacet
facet normal 0 -0.96 -0.29
outer loop
vertex 59 31.5 92
vertex 30 33 87
vertex 59 33 87
endloop
endfacet
facet normal 0 0.91 0.41
outer loop
vertex 59 -33 63
vertex 30 -35 67.5
vertex 59 -35 67.5
endloop
endfacet
facet normal 0 0.91 0.41
outer loop
vertex 30 -35 67.5
vertex 59 -33 63
vertex 30 -33 63
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 67 39 94.5
vertex 67 -40.5 60
vertex 67 40.5 90
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 67 -40.5 60
vertex 67 39 94.5
vertex 67 -42.5 65
endloop
endfacet
facet normal 0.03 -0.34 0.94
outer loop
vertex 67 39 94.5
vertex 59 31.5 92
vertex 67 -42.5 65
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex 67 39 94.5
vertex 30 31.5 92
vertex 59 31.5 92
endloop
endfacet
facet normal 0 -0.35 0.94
outer loop
vertex 30 31.5 92
vertex -30 31.5 92
vertex 30 -35 67.5
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex 67 39 94.5
vertex -30 31.5 92
vertex 30 31.5 92
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex -67 39 94.5
vertex -30 31.5 92
vertex 67 39 94.5
endloop
endfacet
facet normal -0.03 -0.35 0.94
outer loop
vertex -59 31.5 92
vertex -67 39 94.5
vertex -59 -35 67.5
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex -30 31.5 92
vertex -67 39 94.5
vertex -59 31.5 92
endloop
endfacet
facet normal -0.03 -0.35 0.94
outer loop
vertex 59 -35 67.5
vertex 67 -42.5 65
vertex 59 31.5 92
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex 30 -35 67.5
vertex 67 -42.5 65
vertex 59 -35 67.5
endloop
endfacet
facet normal 0 -0.35 0.94
outer loop
vertex -30 -35 67.5
vertex 30 -35 67.5
vertex -30 31.5 92
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex -30 -35 67.5
vertex 67 -42.5 65
vertex 30 -35 67.5
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex -67 -42.5 65
vertex -30 -35 67.5
vertex -59 -35 67.5
endloop
endfacet
facet normal 0 -0.32 0.95
outer loop
vertex -30 -35 67.5
vertex -67 -42.5 65
vertex 67 -42.5 65
endloop
endfacet
facet normal 0.03 -0.34 0.94
outer loop
vertex -67 -42.5 65
vertex -59 -35 67.5
vertex -67 39 94.5
endloop
endfacet
facet normal -0.03 0.35 -0.94
outer loop
vertex 67 -40.5 60
vertex 59 -33 63
vertex 67 40.5 90
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex 67 -40.5 60
vertex 30 -33 63
vertex 59 -33 63
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex 30 -33 63
vertex 15 -12.5 70.5
vertex 30 33 87
endloop
endfacet
facet normal -0.02 0.33 -0.94
outer loop
vertex 30 -33 63
vertex 14 -14 70
vertex 15 -12.5 70.5
endloop
endfacet
facet normal 0.01 0.36 -0.93
outer loop
vertex 30 -33 63
vertex 0 -20 67.5
vertex 14 -14 70
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex -30 -33 63
vertex 0 -20 67.5
vertex 30 -33 63
endloop
endfacet
facet normal 0.02 0.33 -0.94
outer loop
vertex -14 -14 70
vertex -30 -33 63
vertex -15 -12.5 70.5
endloop
endfacet
facet normal -0.01 0.36 -0.93
outer loop
vertex 0 -20 67.5
vertex -30 -33 63
vertex -14 -14 70
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex 67 -40.5 60
vertex -30 -33 63
vertex 30 -33 63
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex -67 -40.5 60
vertex -30 -33 63
vertex 67 -40.5 60
endloop
endfacet
facet normal 0.03 0.34 -0.94
outer loop
vertex -59 -33 63
vertex -67 -40.5 60
vertex -59 33 87
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex -30 -33 63
vertex -67 -40.5 60
vertex -59 -33 63
endloop
endfacet
facet normal 0.03 0.34 -0.94
outer loop
vertex 59 33 87
vertex 67 40.5 90
vertex 59 -33 63
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex 30 33 87
vertex 67 40.5 90
vertex 59 33 87
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -15 -12.5 70.5
vertex 30 33 87
vertex 15 -12.5 70.5
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -30 33 87
vertex -15 -12.5 70.5
vertex -30 -33 63
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -30 33 87
vertex 30 33 87
vertex -15 -12.5 70.5
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex -30 33 87
vertex 67 40.5 90
vertex 30 33 87
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex -67 40.5 90
vertex -30 33 87
vertex -59 33 87
endloop
endfacet
facet normal 0 0.37 -0.93
outer loop
vertex -30 33 87
vertex -67 40.5 90
vertex 67 40.5 90
endloop
endfacet
facet normal -0.03 0.35 -0.94
outer loop
vertex -67 40.5 90
vertex -59 33 87
vertex -67 -40.5 60
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -67 -40.5 60
vertex -67 39 94.5
vertex -67 40.5 90
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -67 39 94.5
vertex -67 -40.5 60
vertex -67 -42.5 65
endloop
endfacet
facet normal 0 0.95 0.32
outer loop
vertex 67 40.5 90
vertex -67 39 94.5
vertex 67 39 94.5
endloop
endfacet
facet normal 0 0.95 0.32
outer loop
vertex -67 39 94.5
vertex 67 40.5 90
vertex -67 40.5 90
endloop
endfacet
facet normal 0 -0.93 -0.37
outer loop
vertex -67 -40.5 60
vertex 67 -42.5 65
vertex -67 -42.5 65
endloop
endfacet
facet normal 0 -0.93 -0.37
outer loop
vertex 67 -42.5 65
vertex -67 -40.5 60
vertex 67 -40.5 60
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 -45 93.5
vertex -55 -40.5 95.5
vertex -55 -52 91.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 -41 82.5
vertex -55 -31 69.5
vertex -55 -36.5 84
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 -41 82.5
vertex -55 -42.5 65.5
vertex -55 -31 69.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 -52 91.5
vertex -55 -41 82.5
vertex -55 -45 93.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 -41 82.5
vertex -55 -52 91.5
vertex -55 -42.5 65.5
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex -67 -40.5 95.5
vertex -55 -52 91.5
vertex -55 -40.5 95.5
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex -55 -52 91.5
vertex -67 -40.5 95.5
vertex -67 -52 91.5
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex -67 -42.5 65.5
vertex -55 -31 69.5
vertex -55 -42.5 65.5
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex -55 -31 69.5
vertex -67 -42.5 65.5
vertex -67 -31 69.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -67 -42.5 65.5
vertex -67 -40.5 95.5
vertex -67 -31 69.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -67 -40.5 95.5
vertex -67 -42.5 65.5
vertex -67 -52 91.5
endloop
endfacet
facet normal 0 0.93 0.35
outer loop
vertex -55 -36.5 84
vertex -55 -31 69.5
vertex -60 -36.5 84
endloop
endfacet
facet normal 0 0.94 0.33
outer loop
vertex -60 -36.5 84
vertex -67 -40.5 95.5
vertex -60 -40.5 95.5
endloop
endfacet
facet normal 0 0.93 0.35
outer loop
vertex -67 -31 69.5
vertex -60 -36.5 84
vertex -55 -31 69.5
endloop
endfacet
facet normal 0.03 0.94 0.34
outer loop
vertex -60 -36.5 84
vertex -67 -31 69.5
vertex -67 -40.5 95.5
endloop
endfacet
facet normal 0 -0.94 -0.34
outer loop
vertex -67 -42.5 65.5
vertex -55 -52 91.5
vertex -67 -52 91.5
endloop
endfacet
facet normal 0 -0.94 -0.34
outer loop
vertex -55 -52 91.5
vertex -67 -42.5 65.5
vertex -55 -42.5 65.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 26.5 107
vertex -55 39 95
vertex -55 29.5 121
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 39 95
vertex -55 26.5 107
vertex -55 27.5 91
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 29.5 121
vertex -55 22.5 118.5
vertex -55 26.5 107
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 18 117
vertex -55 22.5 118.5
vertex -55 29.5 121
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 22.5 118.5
vertex -55 18 117
vertex -55 18 116.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -55 27.5 91
vertex -55 26.5 107
vertex -55 22 105.5
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex -67 29.5 121
vertex -55 18 117
vertex -55 29.5 121
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex -55 18 117
vertex -67 29.5 121
vertex -67 18 117
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex -67 27.5 91
vertex -55 39 95
vertex -55 27.5 91
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex -55 39 95
vertex -67 27.5 91
vertex -67 39 95
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -67 27.5 91
vertex -67 29.5 121
vertex -67 39 95
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -67 29.5 121
vertex -67 27.5 91
vertex -67 18 117
endloop
endfacet
facet normal 0 0.94 0.34
outer loop
vertex -55 39 95
vertex -67 29.5 121
vertex -55 29.5 121
endloop
endfacet
facet normal 0 0.94 0.34
outer loop
vertex -67 29.5 121
vertex -55 39 95
vertex -67 39 95
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -67 18 117
vertex -60 18 116.5
vertex -55 18 117
endloop
endfacet
facet normal -0.02 -0.94 -0.34
outer loop
vertex -67 18 117
vertex -60 22 105.5
vertex -60 18 116.5
endloop
endfacet
facet normal -0.03 -0.94 -0.34
outer loop
vertex -67 27.5 91
vertex -60 22 105.5
vertex -67 18 117
endloop
endfacet
facet normal 0 -0.93 -0.35
outer loop
vertex -55 27.5 91
vertex -60 22 105.5
vertex -67 27.5 91
endloop
endfacet
facet normal 0 -0.93 -0.35
outer loop
vertex -60 22 105.5
vertex -55 27.5 91
vertex -55 22 105.5
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex -55 18 117
vertex -60 18 116.5
vertex -55 18 116.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 67 -40.5 95.5
vertex 67 -42.5 65.5
vertex 67 -31 69.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 67 -42.5 65.5
vertex 67 -40.5 95.5
vertex 67 -52 91.5
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex 55 -40.5 95.5
vertex 67 -52 91.5
vertex 67 -40.5 95.5
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex 67 -52 91.5
vertex 55 -40.5 95.5
vertex 55 -52 91.5
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex 55 -42.5 65.5
vertex 67 -31 69.5
vertex 67 -42.5 65.5
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex 67 -31 69.5
vertex 55 -42.5 65.5
vertex 55 -31 69.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 -31 69.5
vertex 55 -41 82.5
vertex 55 -36.5 84
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 -42.5 65.5
vertex 55 -41 82.5
vertex 55 -31 69.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 -52 91.5
vertex 55 -41 82.5
vertex 55 -42.5 65.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 -41 82.5
vertex 55 -52 91.5
vertex 55 -45 93.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 -40.5 95.5
vertex 55 -45 93.5
vertex 55 -52 91.5
endloop
endfacet
facet normal 0 0.94 0.33
outer loop
vertex 67 -40.5 95.5
vertex 60 -36.5 84
vertex 60 -40.5 95.5
endloop
endfacet
facet normal -0.03 0.94 0.34
outer loop
vertex 67 -31 69.5
vertex 60 -36.5 84
vertex 67 -40.5 95.5
endloop
endfacet
facet normal 0 0.93 0.35
outer loop
vertex 55 -31 69.5
vertex 60 -36.5 84
vertex 67 -31 69.5
endloop
endfacet
facet normal 0 0.93 0.35
outer loop
vertex 60 -36.5 84
vertex 55 -31 69.5
vertex 55 -36.5 84
endloop
endfacet
facet normal 0 -0.94 -0.34
outer loop
vertex 55 -42.5 65.5
vertex 67 -52 91.5
vertex 55 -52 91.5
endloop
endfacet
facet normal 0 -0.94 -0.34
outer loop
vertex 67 -52 91.5
vertex 55 -42.5 65.5
vertex 67 -42.5 65.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 67 29.5 121
vertex 67 27.5 91
vertex 67 39 95
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 67 27.5 91
vertex 67 29.5 121
vertex 67 18 117
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex 55 29.5 121
vertex 67 18 117
vertex 67 29.5 121
endloop
endfacet
facet normal 0 -0.33 0.94
outer loop
vertex 67 18 117
vertex 55 29.5 121
vertex 55 18 117
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex 55 27.5 91
vertex 67 39 95
vertex 67 27.5 91
endloop
endfacet
facet normal 0 0.33 -0.94
outer loop
vertex 67 39 95
vertex 55 27.5 91
vertex 55 39 95
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 27.5 91
vertex 55 22 105.5
vertex 55 26.5 107
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 26.5 107
vertex 55 39 95
vertex 55 27.5 91
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 39 95
vertex 55 26.5 107
vertex 55 29.5 121
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 22.5 118.5
vertex 55 29.5 121
vertex 55 26.5 107
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 18 117
vertex 55 22.5 118.5
vertex 55 18 116.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex 55 22.5 118.5
vertex 55 18 117
vertex 55 29.5 121
endloop
endfacet
facet normal 0 0.94 0.34
outer loop
vertex 67 39 95
vertex 55 29.5 121
vertex 67 29.5 121
endloop
endfacet
facet normal 0 0.94 0.34
outer loop
vertex 55 29.5 121
vertex 67 39 95
vertex 55 39 95
endloop
endfacet
facet normal 0 -0.93 -0.35
outer loop
vertex 55 22 105.5
vertex 55 27.5 91
vertex 60 22 105.5
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 60 18 116.5
vertex 55 18 117
vertex 55 18 116.5
endloop
endfacet
facet normal 0 -1 0
outer loop
vertex 55 18 117
vertex 60 18 116.5
vertex 67 18 117
endloop
endfacet
facet normal 0.02 -0.94 -0.34
outer loop
vertex 60 22 105.5
vertex 67 18 117
vertex 60 18 116.5
endloop
endfacet
facet normal 0 -0.93 -0.35
outer loop
vertex 67 27.5 91
vertex 60 22 105.5
vertex 55 27.5 91
endloop
endfacet
facet normal 0.03 -0.94 -0.34
outer loop
vertex 60 22 105.5
vertex 67 27.5 91
vertex 67 18 117
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -68 24.5 89.5
vertex -68 -26.5 65.5
vertex -68 26.5 84.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex -68 -26.5 65.5
vertex -68 24.5 89.5
vertex -68 -28 70
endloop
endfacet
facet normal 0 -0.35 0.94
outer loop
vertex -128 24.5 89.5
vertex -68 -28 70
vertex -68 24.5 89.5
endloop
endfacet
facet normal 0 -0.35 0.94
outer loop
vertex -68 -28 70
vertex -128 24.5 89.5
vertex -128 -28 70
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -128 -26.5 65.5
vertex -68 26.5 84.5
vertex -68 -26.5 65.5
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -68 26.5 84.5
vertex -128 -26.5 65.5
vertex -128 26.5 84.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -128 -26.5 65.5
vertex -128 24.5 89.5
vertex -128 26.5 84.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -128 24.5 89.5
vertex -128 -26.5 65.5
vertex -128 -28 70
endloop
endfacet
facet normal 0 0.93 0.37
outer loop
vertex -68 26.5 84.5
vertex -128 24.5 89.5
vertex -68 24.5 89.5
endloop
endfacet
facet normal 0 0.93 0.37
outer loop
vertex -128 24.5 89.5
vertex -68 26.5 84.5
vertex -128 26.5 84.5
endloop
endfacet
facet normal 0 -0.95 -0.32
outer loop
vertex -128 -26.5 65.5
vertex -68 -28 70
vertex -128 -28 70
endloop
endfacet
facet normal 0 -0.95 -0.32
outer loop
vertex -68 -28 70
vertex -128 -26.5 65.5
vertex -68 -26.5 65.5
endloop
endfacet
facet normal 0 -0.35 0.94
outer loop
vertex -79.5 6 96
vertex -79.5 -18 87
vertex -75 -6 91.5
endloop
endfacet
facet normal -0.03 -0.35 0.94
outer loop
vertex -90.5 13.5 98.5
vertex -79.5 -18 87
vertex -79.5 6 96
endloop
endfacet
facet normal 0.02 -0.34 0.94
outer loop
vertex -90.5 13.5 98.5
vertex -90.5 -25.5 84.5
vertex -79.5 -18 87
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex -104 13.5 98.5
vertex -90.5 -25.5 84.5
vertex -90.5 13.5 98.5
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex -104 13.5 98.5
vertex -104 -25.5 84.5
vertex -90.5 -25.5 84.5
endloop
endfacet
facet normal 0.02 -0.34 0.94
outer loop
vertex -115 6 96
vertex -104 -25.5 84.5
vertex -104 13.5 98.5
endloop
endfacet
facet normal -0.03 -0.35 0.94
outer loop
vertex -115 6 96
vertex -115 -18 87
vertex -104 -25.5 84.5
endloop
endfacet
facet normal 0 -0.35 0.94
outer loop
vertex -115 -18 87
vertex -115 6 96
vertex -119 -6 91.5
endloop
endfacet
facet normal -0.95 -0.28 -0.1
outer loop
vertex -115 -14 75.5
vertex -119 -6 91.5
vertex -119 -2 80
endloop
endfacet
facet normal -0.95 -0.28 -0.1
outer loop
vertex -119 -6 91.5
vertex -115 -14 75.5
vertex -115 -18 87
endloop
endfacet
facet normal 0.58 0.75 0.31
outer loop
vertex -79.5 6 96
vertex -90.5 18 87.5
vertex -90.5 13.5 98.5
endloop
endfacet
facet normal 0.59 0.75 0.29
outer loop
vertex -90.5 18 87.5
vertex -79.5 6 96
vertex -79.5 10.5 84.5
endloop
endfacet
facet normal 0.95 0.3 0.12
outer loop
vertex -79.5 6 96
vertex -75 -2 80
vertex -79.5 10.5 84.5
endloop
endfacet
facet normal 0.94 0.31 0.11
outer loop
vertex -75 -2 80
vertex -79.5 6 96
vertex -75 -6 91.5
endloop
endfacet
facet normal 0 0.93 0.38
outer loop
vertex -90.5 18 87.5
vertex -104 13.5 98.5
vertex -90.5 13.5 98.5
endloop
endfacet
facet normal 0 0.93 0.38
outer loop
vertex -104 13.5 98.5
vertex -90.5 18 87.5
vertex -104 18 87.5
endloop
endfacet
facet normal 0 -0.94 -0.33
outer loop
vertex -104 -21.5 73
vertex -90.5 -25.5 84.5
vertex -104 -25.5 84.5
endloop
endfacet
facet normal 0 -0.94 -0.33
outer loop
vertex -90.5 -25.5 84.5
vertex -104 -21.5 73
vertex -90.5 -21.5 73
endloop
endfacet
facet normal 0.94 -0.31 -0.11
outer loop
vertex -75 -6 91.5
vertex -79.5 -14 75.5
vertex -75 -2 80
endloop
endfacet
facet normal 0.94 -0.31 -0.11
outer loop
vertex -79.5 -14 75.5
vertex -75 -6 91.5
vertex -79.5 -18 87
endloop
endfacet
facet normal -0.58 0.75 0.31
outer loop
vertex -104 18 87.5
vertex -115 6 96
vertex -104 13.5 98.5
endloop
endfacet
facet normal -0.59 0.75 0.29
outer loop
vertex -115 6 96
vertex -104 18 87.5
vertex -115 10.5 84.5
endloop
endfacet
facet normal -0.96 0.27 0.11
outer loop
vertex -119 -2 80
vertex -115 6 96
vertex -115 10.5 84.5
endloop
endfacet
facet normal -0.95 0.28 0.1
outer loop
vertex -115 6 96
vertex -119 -2 80
vertex -119 -6 91.5
endloop
endfacet
facet normal 0.58 -0.77 -0.27
outer loop
vertex -90.5 -25.5 84.5
vertex -79.5 -14 75.5
vertex -79.5 -18 87
endloop
endfacet
facet normal 0.58 -0.77 -0.27
outer loop
vertex -79.5 -14 75.5
vertex -90.5 -25.5 84.5
vertex -90.5 -21.5 73
endloop
endfacet
facet normal 0.02 0.34 -0.94
outer loop
vertex -79.5 -14 75.5
vertex -79.5 10.5 84.5
vertex -75 -2 80
endloop
endfacet
facet normal -0.02 0.34 -0.94
outer loop
vertex -90.5 -21.5 73
vertex -79.5 10.5 84.5
vertex -79.5 -14 75.5
endloop
endfacet
facet normal -0.02 0.34 -0.94
outer loop
vertex -90.5 -21.5 73
vertex -90.5 18 87.5
vertex -79.5 10.5 84.5
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -104 -21.5 73
vertex -90.5 18 87.5
vertex -90.5 -21.5 73
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -104 -21.5 73
vertex -104 18 87.5
vertex -90.5 18 87.5
endloop
endfacet
facet normal 0.02 0.34 -0.94
outer loop
vertex -115 -14 75.5
vertex -104 18 87.5
vertex -104 -21.5 73
endloop
endfacet
facet normal 0.02 0.34 -0.94
outer loop
vertex -115 -14 75.5
vertex -115 10.5 84.5
vertex -104 18 87.5
endloop
endfacet
facet normal -0.02 0.34 -0.94
outer loop
vertex -115 10.5 84.5
vertex -115 -14 75.5
vertex -119 -2 80
endloop
endfacet
facet normal -0.58 -0.77 -0.27
outer loop
vertex -115 -14 75.5
vertex -104 -25.5 84.5
vertex -115 -18 87
endloop
endfacet
facet normal -0.58 -0.77 -0.27
outer loop
vertex -104 -25.5 84.5
vertex -115 -14 75.5
vertex -104 -21.5 73
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 60 18 116.5
vertex 60 -36.5 84
vertex 60 22 105.5
endloop
endfacet
facet normal 1 0 0
outer loop
vertex 60 -36.5 84
vertex 60 18 116.5
vertex 60 -40.5 95.5
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex -60 18 116.5
vertex -55 -40.5 95.5
vertex -55 18 116.5
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex -55 -40.5 95.5
vertex -60 18 116.5
vertex -60 -40.5 95.5
endloop
endfacet
facet normal 0 -0.41 0.91
outer loop
vertex -55 18 116.5
vertex 55 18 116.5
vertex 55 22.5 118.5
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex 55 18 116.5
vertex -55 18 116.5
vertex 55 -40.5 95.5
endloop
endfacet
facet normal 0 -0.41 0.91
outer loop
vertex -55 18 116.5
vertex 55 22.5 118.5
vertex -55 22.5 118.5
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex -55 -40.5 95.5
vertex 55 -40.5 95.5
vertex -55 18 116.5
endloop
endfacet
facet normal 0 -0.41 0.91
outer loop
vertex 55 -40.5 95.5
vertex -55 -40.5 95.5
vertex 55 -45 93.5
endloop
endfacet
facet normal 0 -0.41 0.91
outer loop
vertex 55 -45 93.5
vertex -55 -40.5 95.5
vertex -55 -45 93.5
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex 55 18 116.5
vertex 60 -40.5 95.5
vertex 60 18 116.5
endloop
endfacet
facet normal 0 -0.34 0.94
outer loop
vertex 60 -40.5 95.5
vertex 55 18 116.5
vertex 55 -40.5 95.5
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -60 -36.5 84
vertex -55 22 105.5
vertex -55 -36.5 84
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -55 22 105.5
vertex -60 -36.5 84
vertex -60 22 105.5
endloop
endfacet
facet normal 0 0.32 -0.95
outer loop
vertex -55 -36.5 84
vertex 55 -36.5 84
vertex 55 -41 82.5
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex 55 -36.5 84
vertex -55 -36.5 84
vertex 55 22 105.5
endloop
endfacet
facet normal 0 0.32 -0.95
outer loop
vertex -55 -36.5 84
vertex 55 -41 82.5
vertex -55 -41 82.5
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex -55 22 105.5
vertex 55 22 105.5
vertex -55 -36.5 84
endloop
endfacet
facet normal 0 0.32 -0.95
outer loop
vertex 55 22 105.5
vertex -55 22 105.5
vertex 55 26.5 107
endloop
endfacet
facet normal 0 0.32 -0.95
outer loop
vertex 55 26.5 107
vertex -55 22 105.5
vertex -55 26.5 107
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex 55 -36.5 84
vertex 60 22 105.5
vertex 60 -36.5 84
endloop
endfacet
facet normal 0 0.34 -0.94
outer loop
vertex 60 22 105.5
vertex 55 -36.5 84
vertex 55 22 105.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -60 -36.5 84
vertex -60 18 116.5
vertex -60 22 105.5
endloop
endfacet
facet normal -1 0 0
outer loop
vertex -60 18 116.5
vertex -60 -36.5 84
vertex -60 -40.5 95.5
endloop
endfacet
facet normal 0 0.94 0.33
outer loop
vertex 55 26.5 107
vertex -55 22.5 118.5
vertex 55 22.5 118.5
endloop
endfacet
facet normal 0 0.94 0.33
outer loop
vertex -55 22.5 118.5
vertex 55 26.5 107
vertex -55 26.5 107
endloop
endfacet
facet normal 0 -0.94 -0.34
outer loop
vertex -55 -41 82.5
vertex 55 -45 93.5
vertex -55 -45 93.5
endloop
endfacet
facet normal 0 -0.94 -0.34
outer loop
vertex 55 -45 93.5
vertex -55 -41 82.5
vertex 55 -41 82.5
endloop
endfacet
facet normal -0.56 0.83 0
outer loop
vertex -30.5 74 0
vertex -56.5 56.5 3.5
vertex -30.5 74 3.5
endloop
endfacet
facet normal -0.56 0.83 0
outer loop
vertex -56.5 56.5 3.5
vertex -30.5 74 0
vertex -56.5 56.5 0
endloop
endfacet
facet normal 0.83 0.56 0
outer loop
vertex 74 30.5 3.5
vertex 56.5 56.5 0
vertex 56.5 56.5 3.5
endloop
endfacet
facet normal 0.83 0.56 0
outer loop
vertex 56.5 56.5 0
vertex 74 30.5 3.5
vertex 74 30.5 0
endloop
endfacet
facet normal 0.98 0.19 0
outer loop
vertex 80 0 3.5
vertex 74 30.5 0
vertex 74 30.5 3.5
endloop
endfacet
facet normal 0.98 0.19 0
outer loop
vertex 74 30.5 0
vertex 80 0 3.5
vertex 80 0 0
endloop
endfacet
facet normal -0.83 0.56 0
outer loop
vertex -74 30.5 0
vertex -56.5 56.5 3.5
vertex -56.5 56.5 0
endloop
endfacet
facet normal -0.83 0.56 0
outer loop
vertex -56.5 56.5 3.5
vertex -74 30.5 0
vertex -74 30.5 3.5
endloop
endfacet
facet normal -0.19 -0.98 0
outer loop
vertex -30.5 -74 0
vertex 0 -80 3.5
vertex -30.5 -74 3.5
endloop
endfacet
facet normal -0.19 -0.98 0
outer loop
vertex 0 -80 3.5
vertex -30.5 -74 0
vertex 0 -80 0
endloop
endfacet
facet normal 0.19 -0.98 0
outer loop
vertex 0 -80 0
vertex 30.5 -74 3.5
vertex 0 -80 3.5
endloop
endfacet
facet normal 0.19 -0.98 0
outer loop
vertex 30.5 -74 3.5
vertex 0 -80 0
vertex 30.5 -74 0
endloop
endfacet
facet normal 0.56 -0.83 0
outer loop
vertex 30.5 -74 0
vertex 56.5 -56.5 3.5
vertex 30.5 -74 3.5
endloop
endfacet
facet normal 0.56 -0.83 0
outer loop
vertex 56.5 -56.5 3.5
vertex 30.5 -74 0
vertex 56.5 -56.5 0
endloop
endfacet
facet normal 0.83 -0.56 0
outer loop
vertex 56.5 -56.5 3.5
vertex 74 -30.5 0
vertex 74 -30.5 3.5
endloop
endfacet
facet normal 0.83 -0.56 0
outer loop
vertex 74 -30.5 0
vertex 56.5 -56.5 3.5
vertex 56.5 -56.5 0
endloop
endfacet
facet normal -0.98 0.19 0
outer loop
vertex -80 0 0
vertex -74 30.5 3.5
vertex -74 30.5 0
endloop
endfacet
facet normal -0.98 0.19 0
outer loop
vertex -74 30.5 3.5
vertex -80 0 0
vertex -80 0 3.5
endloop
endfacet
facet normal 0.98 -0.19 0
outer loop
vertex 74 -30.5 3.5
vertex 80 0 0
vertex 80 0 3.5
endloop
endfacet
facet normal 0.98 -0.19 0
outer loop
vertex 80 0 0
vertex 74 -30.5 3.5
vertex 74 -30.5 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 74 -30.5 0
vertex 74 30.5 0
vertex 80 0 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 56.5 -56.5 0
vertex 74 30.5 0
vertex 74 -30.5 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 56.5 -56.5 0
vertex 56.5 56.5 0
vertex 74 30.5 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 30.5 -74 0
vertex 56.5 56.5 0
vertex 56.5 -56.5 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 30.5 -74 0
vertex 30.5 74 0
vertex 56.5 56.5 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 0 -80 0
vertex 30.5 74 0
vertex 30.5 -74 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 0 -80 0
vertex 0 80 0
vertex 30.5 74 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -30.5 -74 0
vertex 0 80 0
vertex 0 -80 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -30.5 -74 0
vertex -30.5 74 0
vertex 0 80 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -56.5 -56.5 0
vertex -30.5 74 0
vertex -30.5 -74 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -56.5 -56.5 0
vertex -56.5 56.5 0
vertex -30.5 74 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -74 -30.5 0
vertex -56.5 56.5 0
vertex -56.5 -56.5 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -74 -30.5 0
vertex -74 30.5 0
vertex -56.5 56.5 0
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -74 30.5 0
vertex -74 -30.5 0
vertex -80 0 0
endloop
endfacet
facet normal -0.19 0.98 0
outer loop
vertex 0 80 0
vertex -30.5 74 3.5
vertex 0 80 3.5
endloop
endfacet
facet normal -0.19 0.98 0
outer loop
vertex -30.5 74 3.5
vertex 0 80 0
vertex -30.5 74 0
endloop
endfacet
facet normal 0.19 0.98 0
outer loop
vertex 30.5 74 0
vertex 0 80 3.5
vertex 30.5 74 3.5
endloop
endfacet
facet normal 0.19 0.98 0
outer loop
vertex 0 80 3.5
vertex 30.5 74 0
vertex 0 80 0
endloop
endfacet
facet normal 0.56 0.83 0
outer loop
vertex 56.5 56.5 0
vertex 30.5 74 3.5
vertex 56.5 56.5 3.5
endloop
endfacet
facet normal 0.56 0.83 0
outer loop
vertex 30.5 74 3.5
vertex 56.5 56.5 0
vertex 30.5 74 0
endloop
endfacet
facet normal -0.83 -0.56 0
outer loop
vertex -56.5 -56.5 0
vertex -74 -30.5 3.5
vertex -74 -30.5 0
endloop
endfacet
facet normal -0.83 -0.56 0
outer loop
vertex -74 -30.5 3.5
vertex -56.5 -56.5 0
vertex -56.5 -56.5 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 74 30.5 3.5
vertex 74 -30.5 3.5
vertex 80 0 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 56.5 56.5 3.5
vertex 74 -30.5 3.5
vertex 74 30.5 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 56.5 56.5 3.5
vertex 56.5 -56.5 3.5
vertex 74 -30.5 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 30.5 74 3.5
vertex 56.5 -56.5 3.5
vertex 56.5 56.5 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 30.5 74 3.5
vertex 30.5 -74 3.5
vertex 56.5 -56.5 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 0 80 3.5
vertex 30.5 -74 3.5
vertex 30.5 74 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 0 80 3.5
vertex 0 -80 3.5
vertex 30.5 -74 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -30.5 74 3.5
vertex 0 -80 3.5
vertex 0 80 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -30.5 74 3.5
vertex -30.5 -74 3.5
vertex 0 -80 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -56.5 56.5 3.5
vertex -30.5 -74 3.5
vertex -30.5 74 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -56.5 56.5 3.5
vertex -56.5 -56.5 3.5
vertex -30.5 -74 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -74 30.5 3.5
vertex -56.5 -56.5 3.5
vertex -56.5 56.5 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -74 30.5 3.5
vertex -74 -30.5 3.5
vertex -56.5 -56.5 3.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -74 -30.5 3.5
vertex -74 30.5 3.5
vertex -80 0 3.5
endloop
endfacet
facet normal -0.98 -0.19 0
outer loop
vertex -74 -30.5 0
vertex -80 0 3.5
vertex -80 0 0
endloop
endfacet
facet normal -0.98 -0.19 0
outer loop
vertex -80 0 3.5
vertex -74 -30.5 0
vertex -74 -30.5 3.5
endloop
endfacet
facet normal -0.56 -0.83 0
outer loop
vertex -56.5 -56.5 0
vertex -30.5 -74 3.5
vertex -56.5 -56.5 3.5
endloop
endfacet
facet normal -0.56 -0.83 0
outer loop
vertex -30.5 -74 3.5
vertex -56.5 -56.5 0
vertex -30.5 -74 0
endloop
endfacet
facet normal -0.92 -0.39 0
outer loop
vertex -14 -14 70
vertex -20 0 70.5
vertex -20 0 4
endloop
endfacet
facet normal -0.92 -0.39 0
outer loop
vertex -14 -14 70
vertex -20 0 4
vertex -14 -14 4
endloop
endfacet
facet normal -0.75 -0.3 -0.6
outer loop
vertex -20 0 70.5
vertex -14 -14 70
vertex -15 -12.5 70.5
endloop
endfacet
facet normal 0.39 0.92 0
outer loop
vertex 14 14 4
vertex 0 20 70.5
vertex 14 14 70.5
endloop
endfacet
facet normal 0.39 0.92 0
outer loop
vertex 0 20 70.5
vertex 14 14 4
vertex 0 20 4
endloop
endfacet
facet normal 0.92 0.39 0
outer loop
vertex 20 0 70.5
vertex 14 14 4
vertex 14 14 70.5
endloop
endfacet
facet normal 0.92 0.39 0
outer loop
vertex 14 14 4
vertex 20 0 70.5
vertex 20 0 4
endloop
endfacet
facet normal 0.75 -0.3 -0.6
outer loop
vertex 14 -14 70
vertex 20 0 70.5
vertex 15 -12.5 70.5
endloop
endfacet
facet normal 0.92 -0.39 0
outer loop
vertex 20 0 70.5
vertex 14 -14 70
vertex 20 0 4
endloop
endfacet
facet normal 0.92 -0.39 0
outer loop
vertex 20 0 4
vertex 14 -14 70
vertex 14 -14 4
endloop
endfacet
facet normal -0.39 -0.92 0
outer loop
vertex -14 -14 4
vertex 0 -20 67.5
vertex -14 -14 70
endloop
endfacet
facet normal -0.39 -0.92 0
outer loop
vertex 0 -20 67.5
vertex -14 -14 4
vertex 0 -20 4
endloop
endfacet
facet normal -0.39 0.92 0
outer loop
vertex 0 20 4
vertex -14 14 70.5
vertex 0 20 70.5
endloop
endfacet
facet normal -0.39 0.92 0
outer loop
vertex -14 14 70.5
vertex 0 20 4
vertex -14 14 4
endloop
endfacet
facet normal -0.92 0.39 0
outer loop
vertex -20 0 4
vertex -14 14 70.5
vertex -14 14 4
endloop
endfacet
facet normal -0.92 0.39 0
outer loop
vertex -14 14 70.5
vertex -20 0 4
vertex -20 0 70.5
endloop
endfacet
facet normal 0.39 -0.92 0
outer loop
vertex 14 -14 4
vertex 0 -20 67.5
vertex 0 -20 4
endloop
endfacet
facet normal 0.39 -0.92 0
outer loop
vertex 0 -20 67.5
vertex 14 -14 4
vertex 14 -14 70
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 14 14 70.5
vertex 15 -12.5 70.5
vertex 20 0 70.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 0 20 70.5
vertex 15 -12.5 70.5
vertex 14 14 70.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -15 -12.5 70.5
vertex 0 20 70.5
vertex -14 14 70.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 0 20 70.5
vertex -15 -12.5 70.5
vertex 15 -12.5 70.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -15 -12.5 70.5
vertex -14 14 70.5
vertex -20 0 70.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 14 -14 4
vertex 14 14 4
vertex 20 0 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 0 -20 4
vertex 14 14 4
vertex 14 -14 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 0 -20 4
vertex 0 20 4
vertex 14 14 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -14 -14 4
vertex 0 20 4
vertex 0 -20 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -14 -14 4
vertex -14 14 4
vertex 0 20 4
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -14 14 4
vertex -14 -14 4
vertex -20 0 4
endloop
endfacet
facet normal -0.92 -0.38 0
outer loop
vertex -12 -12 -112
vertex -17 0 -0.5
vertex -17 0 -112
endloop
endfacet
facet normal -0.92 -0.38 0
outer loop
vertex -17 0 -0.5
vertex -12 -12 -112
vertex -12 -12 -0.5
endloop
endfacet
facet normal 0.38 0.92 0
outer loop
vertex 12 12 -112
vertex 0 17 -0.5
vertex 12 12 -0.5
endloop
endfacet
facet normal 0.38 0.92 0
outer loop
vertex 0 17 -0.5
vertex 12 12 -112
vertex 0 17 -112
endloop
endfacet
facet normal 0.92 0.38 0
outer loop
vertex 17 0 -0.5
vertex 12 12 -112
vertex 12 12 -0.5
endloop
endfacet
facet normal 0.92 0.38 0
outer loop
vertex 12 12 -112
vertex 17 0 -0.5
vertex 17 0 -112
endloop
endfacet
facet normal 0.92 -0.38 0
outer loop
vertex 12 -12 -0.5
vertex 17 0 -112
vertex 17 0 -0.5
endloop
endfacet
facet normal 0.92 -0.38 0
outer loop
vertex 17 0 -112
vertex 12 -12 -0.5
vertex 12 -12 -112
endloop
endfacet
facet normal -0.38 -0.92 0
outer loop
vertex -12 -12 -112
vertex 0 -17 -0.5
vertex -12 -12 -0.5
endloop
endfacet
facet normal -0.38 -0.92 0
outer loop
vertex 0 -17 -0.5
vertex -12 -12 -112
vertex 0 -17 -112
endloop
endfacet
facet normal -0.38 0.92 0
outer loop
vertex 0 17 -112
vertex -12 12 -0.5
vertex 0 17 -0.5
endloop
endfacet
facet normal -0.38 0.92 0
outer loop
vertex -12 12 -0.5
vertex 0 17 -112
vertex -12 12 -112
endloop
endfacet
facet normal -0.92 0.38 0
outer loop
vertex -17 0 -112
vertex -12 12 -0.5
vertex -12 12 -112
endloop
endfacet
facet normal -0.92 0.38 0
outer loop
vertex -12 12 -0.5
vertex -17 0 -112
vertex -17 0 -0.5
endloop
endfacet
facet normal 0.38 -0.92 0
outer loop
vertex 0 -17 -112
vertex 12 -12 -0.5
vertex 0 -17 -0.5
endloop
endfacet
facet normal 0.38 -0.92 0
outer loop
vertex 12 -12 -0.5
vertex 0 -17 -112
vertex 12 -12 -112
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 12 12 -0.5
vertex 12 -12 -0.5
vertex 17 0 -0.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 0 17 -0.5
vertex 12 -12 -0.5
vertex 12 12 -0.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex 0 17 -0.5
vertex 0 -17 -0.5
vertex 12 -12 -0.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -12 12 -0.5
vertex 0 -17 -0.5
vertex 0 17 -0.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -12 12 -0.5
vertex -12 -12 -0.5
vertex 0 -17 -0.5
endloop
endfacet
facet normal 0 0 1
outer loop
vertex -12 -12 -0.5
vertex -12 12 -0.5
vertex -17 0 -0.5
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 12 -12 -112
vertex 12 12 -112
vertex 17 0 -112
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 0 -17 -112
vertex 12 12 -112
vertex 12 -12 -112
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex 0 -17 -112
vertex 0 17 -112
vertex 12 12 -112
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -12 -12 -112
vertex 0 17 -112
vertex 0 -17 -112
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -12 -12 -112
vertex -12 12 -112
vertex 0 17 -112
endloop
endfacet
facet normal 0 0 -1
outer loop
vertex -12 12 -112
vertex -12 -12 -112
vertex -17 0 -112
endloop
endfacet
endsolid holder
```
<!-- model:end -->
