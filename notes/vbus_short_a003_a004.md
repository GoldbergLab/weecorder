# VBUS-to-GND short under the module on A003 and A004 (2026-11-23, confirmed 11-24)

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

| item | position | copper gap to the VBUS track |
|---|---|---|
| pad 12, VBUS | (114.35, 119.062) | source of the track |
| pad 14, GND (VSS) | (115.00, 119.062) | 0.102 mm (horizontal run), 0.137 mm (vertical run) |
| **pad 15, GND (P0.20 tied to GND)** | (115.325, 118.412) | **0.100 mm** (vertical run between pads 14 and 15), **0.087 mm** along the run at y = 118.1 that skirts the top of the pad |
| VBUS escape track, 0.1 mm wide | pad 12 → (114.675, 118.737) → (115.0, 118.7) → up between pads 14 and 15 to (115.0, 118.1) → right along the top of pad 15 to (115.475, 118.1) → on toward the pogo pad | |

The track is under solder mask, but each pad's mask window is the pad plus
the board's 0.05 mm mask clearance on each side. The window edge of pad
15 is therefore **0.04 mm from the VBUS track's copper edge** (0.05 mm at
pad 14). Mask registration at the fab is typically ±0.05 mm, so on some
boards the window exposes a sliver of the VBUS track. Molten solder on
the pad wets anything exposed inside its window, and a 0.12 mm paste print
on a 0.35 mm pad has plenty to spare: the bridge is a GND pad to the VBUS
track, under the module, invisible from the edge. That it appears on some
boards and not others is what a registration-dependent fault looks like;
it is not a paste-volume or placement fault, though both make it more
likely.

**Confirmed on A004 (2026-11-24):** with the module lifted, solder had
spilled from pad 15 onto the VBUS track. No exposed copper was visible on
the track after cleaning, so the break in the mask is below what the
microscope shows, which a 0.04 mm dam would be. The module went back on
with no solder on pads 14 and 15. Pad 15 is a GPIO (P0.20) that the layout
grounds only to join the top pour, reserved in the board DTS, so leaving
it dry costs nothing; pad 14 is one of ten VSS pads.

The same geometry applies to any track threaded through the LGA's 0.30 mm
channels (the spec's class B and C signals), but VBUS is the one that
hugs a ground pad.

## What to do

- **Now (any board from this PCB batch):** no paste on pads 14 and 15
  (wipe them after printing); both are ground and neither is needed. A
  dab of UV mask over the track beside pad 15 is extra insurance. A
  thinner stencil (0.10 mm) helps too but does not remove the cause.
- **Next PCB revision:** take VBUS off the top layer at pad 12 with a via
  in the inner block (as the spec already does for the other fixed USB and
  reset escapes) instead of running it along pad 14, or route it out
  between pads 10 and 12 away from any ground pad; and give every track in
  the LGA channels a mask-to-window margin of at least 0.1 mm, which at
  this pitch means no track beside a pad window at all.
- Add a DRC rule or a manual check for "track copper within 0.1 mm of a
  different-net mask window" to the §13.1 inspection list.

Written 2026-11-23 evening; A004's rework result goes in the inventory.
