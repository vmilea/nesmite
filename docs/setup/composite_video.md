# Composite video

NESmite can generate composite video for CRT TVs. It tries to mimic the NTSC signal from a real NES,
with the same timing and voltages, and produces similar colors, edge fringes, and dot crawl. Games
also run at the NES's exact 60.1 frames per second.

The RP2040 and RP2350 have no DAC (digital-to-analog converter), so a resistor ladder builds the
signal from five pins:

```
C1 --[4.7 kΩ]--+
C2 --[2.2 kΩ]--+
C3 --[1 kΩ]----+---- RCA socket, center
C4 --[470 Ω]---+
C5 --[220 Ω]---+

ground ------------- RCA socket, outer ring
```

See the Raspberry Pi Pico [setup page](raspberry_pi_pico.md) for the pins and the file to flash.
Composite video also works on other boards, but you need to
[build the firmware yourself](../boards.md#building-for-a-board).

Warning: avoid Pico clones that replace the crystal with a cheaper ceramic resonator. Its clock is
too imprecise: the TV may not lock onto the signal, or may show the picture in black and white.
