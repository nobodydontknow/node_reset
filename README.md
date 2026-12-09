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
| 6 | PB1 | Unused |
| 7 | PB2 | Optional debug LED (auto-detected) |
| 8 | VCC | Supply + |

The reset output is open-drain: it floats while idle (the target's own pull-up holds its reset HIGH) and is driven LOW for 500ms to reset the target.

## Reset at start-up and after a brown-out

The target is also reset 0.5 seconds after every start-up of node_reset, so it begins in a known state. This includes recovery from a brown-out. If the supply drops below ~2.7V, the ATtiny's brown-out detector (BOD) holds it in reset. When the voltage recovers, the ATtiny restarts and resets the target.

This requires the BOD fuse to be set to 2.7V, which is PlatformIO's default for this board. To save power, the BOD is switched off while the ATtiny sleeps and switched back on at each wake-up, about every 9 seconds. A low voltage that is still present at a wake-up is detected. A dip that starts and ends between two wake-ups is missed.

Unused pins are held by internal pull-ups to avoid floating inputs.

## Debug output

### LED (default build)

Connect an LED with a series resistor from physical pin 7 (PB2) to ground. At power-up the firmware checks for the LED and only flashes it if one is found. With no LED attached the flash sequence is skipped and the device starts immediately.

When an LED is detected: if no delay resistor is present, the LED first flashes `101010` as a marker. It then flashes the maxWakes value. The LED is also lit for the duration of each reset pulse.

Each number is flashed as follows:

| Part | LED pattern |
| --- | --- |
| Start of number | 2 s solid on, then 1 s off |
| Digits 1–9 | that many quick blinks (200 ms on / 300 ms off) |
| Zero | one long 1 s blink |
| Between digits | 1.5 s off |

Leading zeros are not shown. For example, `305` is: start marker, 3 quick blinks, pause, 1 long blink, pause, 5 quick blinks.

The LED is detected by reading the pin through the internal pull-up: an attached LED holds the pin near its forward voltage, well below VCC. Red, green and yellow LEDs are detected reliably. Blue and white LEDs have a higher forward voltage and may not be detected when the battery is low. The LED is checked only at power-up, so attaching one later requires a power cycle.

### `DEBUG_SERIAL 1`

Set `DEBUG_SERIAL` to 1 at the top of `src/main.cpp` for serial output at 2400bps (8N1) on physical pin 5 (PB0), via software bit-bang routines. Serial and LED code together don't fit in the ATtiny13A's 1KB flash, so this build leaves out LED support.

At startup it prints open or resistor-present status, the ADC reading and maxWakes. It prints `Rst` each time a reset is triggered.

## Setting reset delay via resistor

At power-up, pin 2 is read with the ATtiny's internal pull-up enabled. A resistor from pin 2 to ground forms a voltage divider with the pull-up, and the resulting ADC reading sets the delay.

- **Shorted to ground** (below about 500Ω): ~27 seconds, used for testing.
- **Open** (no resistor, or above about 54k): maximum of 7 days.
- **In between:** the delay scales linearly with the ADC reading, from ~27 seconds up to nearly 7 days.

The delay is only read at power-up. Changing the resistor requires a power cycle.

### Reference Guide for Common Resistors

These values are estimates based on a typical ~35k internal pull-up. The real pull-up varies from roughly 20k to 50k between chips and with voltage and temperature, so actual delays can differ significantly. Use `DEBUG_SERIAL` to read the actual ADC and maxWakes values for your chip.

| Resistor Value | Approx. ADC | Approx. maxWakes | Approx. Reset Delay |
| --- | --- | --- | --- |
| 0 (wire link) | 0 | 3 | ~27 seconds (testing) |
| 1k | 28 | 1,430 | ~3.6 hours |
| 2.2k | 60 | 4,940 | ~12.5 hours |
| 4.7k | 121 | 11,600 | ~1.2 days |
| 10k | 227 | 23,300 | ~2.5 days |
| 22k | 394 | 41,600 | ~4.4 days |
| 33k | 496 | 52,800 | ~5.6 days |
| 47k | 586 | 62,700 | ~6.6 days |
| ∞ (open) | ~1023 | 66,465 | 7 days |

Timing is based on the watchdog running at ~9.1 seconds per wake (`WAKES_PER_DAY`), measured on one chip. The watchdog oscillator varies by about ±10% between chips and with temperature.
