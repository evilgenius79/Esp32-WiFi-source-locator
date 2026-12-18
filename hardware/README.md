# Printable holder

One handheld unit for the whole locator: six Yagi antenna boards as spokes, six
XIAOs, the Tab5 tilted towards you, a GPS antenna shelf and a pistol grip.
A separate [stand](#stand-optional) lets you put it down.

![Assembled holder](../docs/holder.png)

| From above | Exploded |
| --- | --- |
| ![Top view](../docs/holder_top.png) | ![Exploded view](../docs/holder_exploded.png) |

> **Printed and assembled once** from the files here: the antennas, tablet,
> cradle, handle and XIAO boards all fitted. On that print the cradle's corner
> brackets held the Tab5's power button down and covered Port A, and had to be
> notched by hand. The cradle here has them cut back to match, but has not been
> printed again. The stand was added later and has not been printed yet either.
> The model is drawn for antenna boards 50 mm wide at the
> connector end and 2 mm thick; if yours differ, change `ant_w_back` and `ant_t`
> and re-export.

## Files

| File | What |
| --- | --- |
| `holder.scad` | The model. Every dimension is a named setting at the top. |
| `stl/*.stl` | Ready-to-slice parts, exported with the default settings. Click one on GitHub to see it in 3D. |
| `build.sh` | Re-exports the STL files, the pictures and the 3D viewer after you change a setting. |
| `viewer/` | Source of the interactive 3D viewer and of the small model in the main README. |

## Settings

Open `holder.scad` in [OpenSCAD](https://openscad.org) to change any of these.
The Customizer panel (Window > Customizer) shows them as fields.

| Setting | Default | What it is |
| --- | --- | --- |
| `ant_w_back` | 50 | Antenna board width at the connector end |
| `ant_t` | 2 | Board thickness. The clamp also grips boards from about 1 mm up to 2.5 mm. |
| `ant_len` | 105 | Board length, connector edge to tip (estimate; only affects the pictures) |
| `ant_w_front` | 30 | Board width at the tip (estimate; only affects the pictures) |
| `sma_clear` | 9 | Room needed around the connector and its plug, from the board's centre line |
| `tab_lift` | 16 | Gap behind the tablet. 16 clears the Tab5's battery pack and jumper wires on the back header. |
| `tab_tilt` | 20 | How far the screen leans back towards you, in degrees |
| `corner` | 16 | Length of the tablet corner brackets along the long edges |
| `corner_end` | 4 | Their length along the short edges, beside the tablet. Short, so the power button and Port A stay clear whichever way round the Tab5 goes in. |
| `end_drop` | 2 | Below the tablet the short-edge walls run on to brace the posts, stopping this far under it to leave room for a plug |
| `gps_shelf`, `gps_w`, `gps_d` | on, 60, 56 | Shelf for the GPS antenna, left of the tablet |
| `stand_r` | 95 | Radius of the stand's foot ring. Wider is steadier; 95 needs a 190 mm bed. |
| `stand_depth` | 70 | How much of the handle goes into the stand's socket |
| `stand_fit` | 1.4 | Play between handle and socket, on the diameter. Raise it if the handle sticks. |
| `stand_slots` | on | Slots in the socket, front and back, for a lanyard through the handle |

`ant_w_back` and `ant_t` matter most: they set the clamp height and the slot the
board sits in. After changing anything, run `hardware/build.sh stl`, or pick
each part in the `part` setting, press F6, and export it.

## Parts to print

| Part | Qty | Size on the bed (mm) | Notes |
| --- | --- | --- | --- |
| [`hub`](stl/hub.stl) | 1 | 160 x 160 x 82 | Floor down. Carries the antenna clamps, XIAO bays and the centre column. |
| [`clamp`](stl/clamp.stl) | 6 | 15 x 40 x 4.8 | Flat, with the small ridge on top. |
| [`cradle`](stl/cradle.stl) | 1 | 200 x 99 x 33 | Flat. 141 x 99 with `gps_shelf = false`, for smaller printers. |
| [`latch`](stl/latch.stl) | 4 | 20 x 9 x 3 | Flat. |
| [`handle`](stl/handle.stl) | 1 | 72 x 72 x 112 | Flange down, grip pointing up. |
| [`stand`](stl/stand.stl) | 1 | 190 x 190 x 74 | Optional. Foot ring down, socket pointing up. |

All parts are drawn to print **without supports**. PETG or PLA, 0.2 mm layers,
3 walls, 20 to 30 % infill. Do not use carbon-fibre or metal-filled filament:
it is conductive and will upset the antennas.

## Hardware

| Qty | Item | Where |
| --- | --- | --- |
| 20 | M3 x 12 screw, cap or pan head | 12 for the antenna clamps, 4 for the handle, 4 for the latches |
| 4 | M3 x 12 screw, countersunk | Cradle to column |
| 20 | M3 nut | Clamps (12), handle (4), column (4) |
| 6 | Small cable tie, 2.5 mm wide | One over each XIAO |
| 6 | U.FL to SMA pigtail, 10 to 15 cm | XIAO to antenna |

The latch screws cut their own thread in the plastic; do not overtighten them.

## Assembly

1. **Handle.** Push four nuts into the pockets under the handle's flange. Screw
   down through the hub floor (four holes around the column) into them.
2. **XIAOs.** Each bay sits between two antenna clamps with the USB socket
   facing outwards. Rest the board on the raised pad and tie it down through the
   two small slots. The long slots under the board are for header pins or wires.
3. **Antennas.** Each clamp wall has its number (0 to 5) on top. Push two nuts
   into the hex pockets on the outside of the wall. Stand the board on edge with
   its bottom back corner on the hub floor, its back edge against the step in
   the wall, and the short stripes pointing outwards. Fit a clamp plate on the
   other side, ridge towards the board, and tighten the two screws until the
   board is firm. The plate ends up very slightly tilted; that is intended.
4. **Pigtails.** Connect each XIAO to the antenna clockwise-before it, so the
   XIAO in the bay between antennas 0 and 1 serves antenna 0. Give that XIAO
   node id 0, and so on round.
5. **Wiring.** Fix the splitter board or stripboard to the centre column with a
   cable tie and run four short wires from each XIAO to it. Take the lead to
   the tablet through a window at the foot of the column and up inside it. The
   [main README](../README.md#3-wire-it) shows which pads to use.
6. **Cradle.** Slide four nuts into the slots near the top of the column. The
   column top is cut at an angle: the high side is the front. Put the cradle on
   with the GPS shelf to the left (seen from where you stand) and fix it with
   the four countersunk screws.
7. **Tablet.** Bring the wires up through the hole in the cradle, plug them in,
   drop the Tab5 between the corner posts with its top edge towards the front,
   and swing the four latches over its corners. If the battery or the cables
   only fit with the Tab5 the other way round, mount it that way and tap
   **Flip screen** on the Nodes tab: the picture turns, and the antenna
   directions still count from straight ahead. Either way round, the corner
   posts leave the power button, the USB sockets and Port A free.
8. **GPS antenna.** Tie or tape it to the shelf.

Antenna 0 points forwards, away from you, and the numbers go clockwise seen
from above. That matches the firmware's default layout, so the Nodes tab needs
no changes. If you ever take the antennas off, put each one back in the same
slot and run Spin cal again.

## Stand (optional)

![The locator standing in its stand](../docs/stand.png)

With the grip on, the unit cannot be put down without resting on its antennas.
The stand is a foot with a socket: lower the handle into it and the unit stands
upright with the antennas level, about 12 cm above the table.

- The handle is a loose fit and rests on the socket floor, so the unit lifts
  straight out with one hand. If it sticks on your print, raise `stand_fit`.
- The two slots are for a lanyard tied through the hole in the handle. They
  face front and back, like the hole.
- The foot ring is 190 mm across, a little over half the width of the unit. It
  stands securely, but a hard knock on an antenna tip can still tip it. For a
  steadier foot on a larger printer, raise `stand_r`; on a smaller one, lower
  it.
- Stick-on rubber feet under the ring stop it sliding on a smooth table.

## Design notes

- The antenna back edges sit 62 mm from the centre (`r_back`), which keeps
  neighbouring boards about 6 cm apart where they are closest. The whole unit is
  about 334 mm across with the default antenna length.
- The clamps grip only the bottom back corner of each board, below the
  connector, so there is no plastic or metal near the active stripes. Each
  clamp plate is a lever: a ridge at its outer end presses the board against
  the wall, so the exact board thickness does not matter.
- The tablet sits above the antennas and behind all of them, and your hand is
  below them on the grip.
- The model is drawn for six antennas. Other counts (`n_ant`) are not checked;
  more than six will need a larger `r_back` so the clamps and XIAO bays fit.
