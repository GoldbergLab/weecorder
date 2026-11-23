# VBUS-to-GND short under the module on A003 and A004 (2026-11-23)

Two boards in a row came off the top-side reflow with a dead short
(0.2 Ω) between VBUS and GND. On A003 it was found at first docking (slot
1's hub port latched off) after the card was already on; on A004 at the
new pre-card gate (spec §13.2). On A003 the voltage-drop probe put the
short at the module (under 1 mV between the pogo pad and U6 at 100 mA,
C14 removed first and not the cause). A001 and A002, same stencil, same
paste, do not have it.

## What the layout does there

From `hardware/weecorder_board_backpack/weecorder_board_backpack.kicad_pcb`
(U1 at 111.65, 115.262; pads 0.35 mm square on 0.65 mm pitch, so 0.30 mm
of copper gap between neighbours):

| item | position | distance to GND pad 14 copper |
|---|---|---|
| pad 12, VBUS | (114.35, 119.062) | 0.300 mm (next pad in the row) |
| pad 14, GND | (115.00, 119.062) | |
| VBUS escape track, 0.1 mm wide | pad 12 → (114.675, 118.737) → (114.963, 118.737) → (115.0, 118.7) → up to (115.0, 118.1) | **0.102 mm** along the horizontal run, 0.137 mm on the vertical run that sits directly above pad 14 |

The track is under solder mask, but pad 14's mask window is the pad plus
the board's 0.05 mm mask clearance on each side. The window edge is
therefore **0.05 mm from the VBUS track's copper edge**. Mask registration
at the fab is typically ±0.05 mm, so on some boards the pad 14 window
exposes a sliver of the VBUS track. Molten solder on pad 14 wets anything
exposed inside its window, and a 0.12 mm paste print on a 0.35 mm pad has
plenty to spare: the bridge is pad 14 to the VBUS track, under the module,
invisible from the edge. That it appears on some boards and not others is
what a registration-dependent fault looks like; it is not a paste-volume
or placement fault, though both make it more likely.

The same geometry applies to any track threaded through the LGA's 0.30 mm
channels (the spec's class B and C signals), but VBUS is the one that
hugs a ground pad.

## What to do

- **Now (A004 rework, and any board from this PCB batch):** before
  reflow, inspect pad 14's mask window at the top edge under the
  microscope for exposed copper. Where a sliver shows, a dab of UV mask or
  a very small aperture reduction on pad 14 (wipe half its paste off with
  a needle after printing) removes the risk. A thinner stencil (0.10 mm)
  helps too but does not remove the exposed copper.
- **Next PCB revision:** take VBUS off the top layer at pad 12 with a via
  in the inner block (as the spec already does for the other fixed USB and
  reset escapes) instead of running it along pad 14, or route it out
  between pads 10 and 12 away from any ground pad; and give every track in
  the LGA channels a mask-to-window margin of at least 0.1 mm, which at
  this pitch means no track beside a pad window at all.
- Add a DRC rule or a manual check for "track copper within 0.1 mm of a
  different-net mask window" to the §13.1 inspection list.

Written 2026-11-23 evening; A004's rework result goes in the inventory.
