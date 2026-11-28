# FatFs

ChaN's FatFs R0.16 (<http://elm-chan.org/fsw/ff/>, license in `LICENSE.txt`), with the official
patches 1 and 2 (`ff16p1.diff`, `ff16p2.diff`) applied to `ff.c` and the line endings converted to
LF. Unmodified otherwise; update it as a whole.

Only the files the firmware builds are kept: `ff.c`, `ff.h`, `diskio.h` and `ffunicode.c`. The
configuration (`ffconf.h`) and the disk driver (`diskio.h`'s functions) are the firmware's, in
`src/platform/pico/`.
