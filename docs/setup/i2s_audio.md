# I2S audio

NESmite can generate I2S sound to go along with composite video, or with HDMI video for a display
without speakers.

## Common breakouts

![UDA1334A](photos/uda1334.jpeg) ![PCM5102A](photos/pcm5102a.jpeg)

Breakouts with a PCM5102A or a UDA1334A chip are common. They name their pins differently:

| Breakout pin | Connect to |
| --- | --- |
| BCLK or BCK | BCLK |
| LRCK, LCK or WSEL | LRCK |
| DIN | DIN |
| VIN or VCC | 5 V, or 3.3 V if the breakout asks for it |
| GND | ground |

Breakouts with a PCM5102A chip have a few more pins, or solder pads on the back: SCK, FLT, DEMP and
FMT go to ground, and XSMT to 3.3 V, or the sound stays muted. Some come with these already set.
