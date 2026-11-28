# PWM audio

PWM is the cheap way to make sound along with composite video: an RC low-pass filter turns the PWM
pulses into audio. Driving the filter straight from the board's pins would let the chip's noise
through, so put a logic buffer in between, powered from a low-noise regulator (LDO).

## Filter

The NES's sound is mono, so NESmite sends the same sound on both PWM pins. Each channel needs a
resistor and two capacitors.

```
PWM L / R -- [logic buffer] --[220 Ω]--+--[+ 47 µF -]-- jack left (tip) / right (ring)
                                       |
                                    [47 nF]
                                       |
                                     ground -------- jack sleeve
```


## Example

An LP5907-3.3 regulator turns the board's 5 V into a clean 3.3 V for a 74LVC2G34 buffer. Place the
ceramic capacitors close to the ICs.

```
             LP5907-3.3
           +------------+
5 V ---+---| IN     OUT |---+--- 3.3 V
       +---| EN         |   |
       |   |        GND | [1 µF]
    [1 µF] +------------+   |
       |          |         |
ground +----------+---------+

                74LVC2G34
              +-----------+
PWM L --------| 1A     1Y |-------- left filter
ground ---+---| GND   VCC |---+---- 3.3 V
          |   |           |   |
PWM R ----|---| 2A     2Y |---|---- right filter
          |   +-----------+   |
          +------[100 nF]-----+
```
