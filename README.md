# node_reset
## Sends a periodic reset, based on attiny13a

Sends a reset to a target MCU at a fixed interval, up to a maximum of 7 days. The maximum number of days can be changed via the `resetDays` variable at the beginning of the code. The interval is set at power-up by a resistor on pin 2 (see below).

Connect MCU + to battery +, MCU - to battery -. Typically this is done by soldering to the battery pins on the target MCU PCB.

If a BMS is used, connect after the BMS.

Be sure to burn fuses to set clock to 9.6 MHz, otherwise serial output will not work and timing delays will be too long.

## Pinout

| Physical pin | Port | Function |
| --- | --- | --- |
| 1 | PB5 | ATtiny RESET (programming only) |
| 2 | PB3 | Delay resistor to GND (see below) |
| 3 | PB4 | Reset output -> connect to target MCU reset pin |
| 4 | GND | Ground |
| 5 | PB0 | Serial TX output (`DEBUG_SERIAL`) |
| 6 | PB1 | Debug LED output (`DEBUG_LED`) |
| 7 | PB2 | Unused |
| 8 | VCC | Supply + |

The reset output is open-drain: it floats while idle (the target's own pull-up holds its reset HIGH) and is driven LOW for 500ms to reset the target.

Unused pins are held by internal pull-ups to avoid floating inputs.

## Debug output

Debug output is selected with two defines at the top of `src/main.cpp`. Both are off by default. Only one can be enabled at a time because together they don't fit in the ATtiny13A's 1KB flash.

### `DEBUG_SERIAL 1`

Serial output at 2400bps (8N1) on physical pin 5 (PB0), via software bit-bang routines.

At startup it prints open or resistor-present status, the ADC reading and maxWakes. It prints `Rst` each time a reset is triggered.

### `DEBUG_LED 1`

Connect an LED with a series resistor from physical pin 6 (PB1) to ground.

At startup, if no resistor is present, the LED first flashes `101010` as a marker. It then flashes the maxWakes value. Each digit is shown as that many long blinks, and a zero digit is one short blink. The LED is also lit for the duration of each reset pulse.

## Setting reset delay via resistor

At power-up, pin 2 is read with the ATtiny's internal pull-up enabled. A resistor from pin 2 to ground forms a voltage divider with the pull-up, and the resulting ADC reading sets the delay.

- **Shorted to ground** (below about 500Ω): ~24 seconds, used for testing.
- **Open** (no resistor, or above about 54k): maximum of 7 days.
- **In between:** the delay scales linearly with the ADC reading, from ~24 seconds up to nearly 7 days.

The delay is only read at power-up. Changing the resistor requires a power cycle.

### Reference Guide for Common Resistors

These values are estimates based on a typical ~35k internal pull-up. The real pull-up varies from roughly 20k to 50k between chips and with voltage and temperature, so actual delays can differ significantly. Use `DEBUG_SERIAL` to read the actual ADC and maxWakes values for your chip.

| Resistor Value | Approx. ADC | Approx. maxWakes | Approx. Reset Delay |
| --- | --- | --- | --- |
| 0 (wire link) | 0 | 3 | 24 seconds (testing) |
| 1k | 28 | 1,600 | ~3.6 hours |
| 2.2k | 60 | 5,500 | ~12.5 hours |
| 4.7k | 121 | 12,900 | ~1.2 days |
| 10k | 227 | 25,800 | ~2.5 days |
| 22k | 394 | 46,200 | ~4.4 days |
| 33k | 496 | 58,600 | ~5.6 days |
| 47k | 586 | 69,600 | ~6.6 days |
| ∞ (open) | ~1023 | 73,752 | 7 days |

Timing is based on the watchdog running at ~8.2 seconds per wake at 3.8V (`WAKES_PER_DAY`). The watchdog oscillator also varies with voltage and temperature.
