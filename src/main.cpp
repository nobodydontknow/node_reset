#include <Arduino.h>
#include <avr/sleep.h>
#include <avr/wdt.h>
#include <util/delay.h> // Native AVR cycle-accurate delay header

// --- DEBUG CONFIGURATION ---
// LED blink codes are always built in and only run if an LED is detected on LED_PIN
// at power-up. Serial and LED together exceed the ATtiny13A's 1KB flash, so enabling
// DEBUG_SERIAL removes the LED code.
#define DEBUG_SERIAL 0  // 2400 baud bit-bang serial output on TX_PIN
#define LED_SUPPORT (!DEBUG_SERIAL)
#define LED_DIAG     0  // 1 = skip detection, force LED on and flash the raw LED-detect ADC reading

#ifndef WDTIE
#define WDTIE WDIE
#endif

// --- PIN ASSIGNMENTS ---
const uint8_t RESET_PIN = PB4;          // Physical Leg 3 (PB4) -> Reset output (open-drain)
#define TX_PIN PB0                      // Physical Leg 5 (PB0) -> Serial TX (DEBUG_SERIAL)
const uint8_t LED_PIN = PB2;            // Physical Leg 7 (PB2) -> Debug LED (auto-detected)
const analog_pin_t LED_ADC = A1;        // ADC channel for PB2, used for LED detection
const analog_pin_t DELAY_PIN = A3;      // Physical Leg 2 (PB3) -> Delay input
// PB1 (leg 6) is unused

// --- CALIBRATED CONSTANTS ---
// Measured: the Watchdog runs at ~9.1 seconds per wake cycle (same at 3.97V and 5V).
// 86,400 seconds / 9.1 seconds = ~9,495 wakes per day.
// The watchdog oscillator varies ~+/-10% between chips and with temperature.
const uint32_t WAKES_PER_DAY = 9495UL;

// CRITICAL: Must use uint32_t to hold numbers above 65,535
volatile uint32_t wakeCount = 0;
uint16_t resetDays = 7;  // Default to 7 days maximum
uint32_t maxWakes;       // Will be calculated based on ADC reading
uint16_t adcValue;       // ADC reading of DELAY_PIN with internal pull-up enabled

// ADC thresholds (reading taken with internal pull-up forming a divider with the resistor)
const uint16_t ADC_SHORT_MAX = 15;   // Below this = shorted to GND (test mode)
const uint16_t ADC_OPEN_MIN  = 620;  // Above this = no resistor present

// LED detection: with the internal pull-up on, an LED + resistor to GND clamps the pin
// near the LED's low-current forward voltage (~1.6V red to ~2.6V white = ADC ~430-700
// at 3.8V). With nothing attached the pull-up holds the pin at VCC (ADC ~1023).
const uint16_t LED_DETECT_MAX = 900; // Below this = LED attached


ISR(WDT_vect) {
  wakeCount++;
}


#if LED_SUPPORT
bool ledPresent = false;

// Returns true if an LED (with series resistor) is connected from LED_PIN to GND.
// Leaves the pin as a LOW output if so, otherwise as an input with pull-up.
bool detectLed() {
  pinMode(LED_PIN, INPUT_PULLUP);
  delayMicroseconds(500); // Let the pin settle through the pull-up
  if ((uint16_t)analogRead(LED_ADC) < LED_DETECT_MAX) {
    // Drive LOW so the pull-up doesn't leak ~50-100uA through the LED during sleep
    digitalWrite(LED_PIN, LOW);
    pinMode(LED_PIN, OUTPUT);
    return true;
  }
  return false;
}

// --- LIGHTWEIGHT BLINK DEBUGGER ROUTINE ---
// Start marker: 2s solid on, then 1s off.
// Digits 1-9: that many quick blinks (200ms on / 300ms off).
// Zero: one long 1s blink, so it can't be mistaken for a 1 or missed.
// Digits are separated by 1.5s off. Leading zeros are not shown.
// Does nothing if no LED was detected at power-up.
void flashNumber(uint32_t val) {
  if (!ledPresent) return;

  uint32_t divisor = 100000UL;  // Handle up to 6 digits
  bool started = false;

  digitalWrite(LED_PIN, HIGH); delay(2000); // Start marker
  digitalWrite(LED_PIN, LOW);  delay(1000);

  while (divisor > 0) {
    uint8_t digit = 0;

    while (val >= divisor) {
      val -= divisor;
      digit++;
    }

    if (digit > 0 || started || divisor == 1) {
      started = true;

      if (digit == 0) {
        digitalWrite(LED_PIN, HIGH); delay(1000);
        digitalWrite(LED_PIN, LOW);  delay(300);
      } else {
        for (uint8_t i = 0; i < digit; i++) {
          digitalWrite(LED_PIN, HIGH); delay(200);
          digitalWrite(LED_PIN, LOW);  delay(300);
        }
      }
      delay(1200); // + 300ms after last blink = 1.5s gap between digits
    }
    divisor /= 10;
  }
}
#endif

#if DEBUG_SERIAL
// --- 2400 BAUD SERIAL TRANSMITTER ---
void send_char(char c) {
  uint8_t oldSREG = SREG;
  cli(); // Disable interrupts

  // Start Bit (LOW)
  PORTB &= ~(1 << TX_PIN);
  _delay_us(414); // 1/2400 baud = 416.67us, trimmed for loop overhead

  // 8 Data Bits
  for (uint8_t i = 0; i < 8; i++) {
    if (c & 1) PORTB |= (1 << TX_PIN);
    else       PORTB &= ~(1 << TX_PIN);
    c >>= 1;
    _delay_us(414);
  }

  // Stop Bit (HIGH)
  PORTB |= (1 << TX_PIN);
  _delay_us(700); // Stop bit duration

  SREG = oldSREG; // Restore interrupts
}

// Flash-based String Printer
void print_str_p(const char* str) {
  char c;
  while ((c = pgm_read_byte(str++))) {
    send_char(c);
    _delay_us(50);
  }
}

// Subtraction-Based Number Printer
void print_num(uint32_t val) {
  static const uint32_t divisors[] = {100000UL, 10000UL, 1000UL, 100UL, 10UL, 1UL};
  bool started = false;

  for (uint8_t i = 0; i < 6; i++) {
    uint32_t d = divisors[i];
    uint8_t digit = 0;
    while (val >= d) {
      val -= d;
      digit++;
    }
    if (digit > 0 || started || i == 5) {
      started = true;
      send_char('0' + digit);
    }
  }
}

#define DBG_STR(s) print_str_p(PSTR(s))
#define DBG_NUM(n) print_num(n)
#else
#define DBG_STR(s)
#define DBG_NUM(n)
#endif

bool isOpenPin() {
  // 1. Force ADC Channel A3 (PB3) and CLEAR REFS0 (Guarantees VCC Reference)
  ADMUX = (0 << REFS0) | (3 & 0x03);
  // Step 1: Turn on internal pull-up (~35k-50k ohm)
  pinMode(DELAY_PIN, INPUT_PULLUP);
  delayMicroseconds(500); // Give pull-up time to settle pin voltage
  // Keep this reading for scaling: without the pull-up, a resistor to GND just reads ~0
  adcValue = analogRead(DELAY_PIN);
  // Step 2: Turn off internal pull-up to save power
  pinMode(DELAY_PIN, INPUT);

  // EVALUATION:
  // - Open Pin: Internal pull-up easily pulls pin to VCC -> ADC reads ~1010-1023.
  // - Resistor to GND: Resistor forms a voltage divider with the internal pull-up,
  //   pulling the voltage down significantly.

  return (adcValue > ADC_OPEN_MIN);
}

// Pull RST to GND for 500ms, then release back to floating INPUT.
// The LED (if detected) is lit for the duration of the pulse.
void sendReset() {
  DBG_STR("Rst\n");

  #if LED_SUPPORT
  if (ledPresent) digitalWrite(LED_PIN, HIGH);
  #endif

  digitalWrite(RESET_PIN, LOW);
  pinMode(RESET_PIN, OUTPUT);
  delay(500);
  pinMode(RESET_PIN, INPUT);

  #if LED_SUPPORT
  if (ledPresent) digitalWrite(LED_PIN, LOW);
  #endif
}

void setup() {
  // Unused pins: enable internal pull-ups (DDRB is 0 at reset = input) so they don't float.
  // PB1 (leg 6) is always unused; TX is unused when DEBUG_SERIAL is off. LED_PIN gets
  // a pull-up too, and is switched to a LOW output below if an LED is detected.
  // PB5 (leg 1) is the ATtiny's own RESET and already has a permanent internal pull-up.
  uint8_t unusedPins = (1 << PB1) | (1 << LED_PIN);
  #if !DEBUG_SERIAL
  unusedPins |= (1 << TX_PIN);
  #endif
  PORTB |= unusedPins;

  // Open-drain idle state: pin floats so FakeTec's 3.3V pull-up holds RST HIGH
  digitalWrite(RESET_PIN, LOW);
  pinMode(RESET_PIN, INPUT);

  #if DEBUG_SERIAL
  DDRB |= (1 << TX_PIN);   // TX idles HIGH
  PORTB |= (1 << TX_PIN);
  _delay_ms(50);
  #endif

  #if LED_SUPPORT
  #if LED_DIAG
  // Take the same reading detectLed() uses, then force the LED on and flash it
  pinMode(LED_PIN, INPUT_PULLUP);
  delayMicroseconds(500);
  uint16_t ledAdc = analogRead(LED_ADC);
  digitalWrite(LED_PIN, LOW);
  pinMode(LED_PIN, OUTPUT);
  ledPresent = true;
  flashNumber(ledAdc);
  #else
  ledPresent = detectLed();
  #endif
  #endif

  // Boot reset: this runs on every start-up, including recovery from a brown-out
  // (the BOD holds the ATtiny in reset while VCC is below ~2.7V and releases it once
  // VCC recovers). Reset the repeater so it starts from a known state.
  delay(500);
  sendReset();

  if (isOpenPin()) {
    maxWakes = (uint32_t)resetDays * WAKES_PER_DAY;
    #if LED_SUPPORT
    flashNumber(101010); // Marker: no resistor present
    #endif
    DBG_STR("\nOpen\n");
  } else {
    // Scale linearly across the resistor band (ADC_SHORT_MAX..ADC_OPEN_MIN) so the
    // largest resistor below the open threshold approaches the full resetDays
    if (adcValue < ADC_SHORT_MAX) {
      maxWakes = 3; // Shorted = test mode, 3 wakes (~27s) before reset
    } else {
      maxWakes = (uint32_t)resetDays * WAKES_PER_DAY * (adcValue - ADC_SHORT_MAX)
                 / (ADC_OPEN_MIN - ADC_SHORT_MAX);
    }
    if (maxWakes < 3) maxWakes = 3; // Safeguard: Ensure at least 3 wakes before reset
    DBG_STR("\nRes\n");
  }

  DBG_STR("ADC ");
  DBG_NUM(adcValue);
  DBG_STR("\nmW ");
  DBG_NUM(maxWakes);
  DBG_STR("\n");

  #if LED_SUPPORT
  // flashNumber(adcValue); // Flash ADC value for debugging
  flashNumber(maxWakes);
  #endif

  // Turn off ADC peripherals to save power
  ADCSRA &= ~(1 << ADEN);
  ACSR |= (1 << ACD);
  // Disable PB3's digital input buffer: the pin is left floating when no resistor is
  // fitted, and a pull-up here would waste ~100uA through the resistor when one is.
  DIDR0 |= (1 << ADC3D);

  // Watchdog Configuration
  cli();
  MCUSR &= ~(1 << WDRF);
  WDTCR = (1 << WDCE) | (1 << WDE);
  WDTCR = (1 << WDTIE) | (1 << WDP3) | (1 << WDP0);
  sei();

  set_sleep_mode(SLEEP_MODE_PWR_DOWN);
  // RESET_PIN stays floating INPUT (pull-up off); FakeTec's own pull-up holds RST HIGH
}

void loop() {
  if (wakeCount >= maxWakes) {
    sendReset();
    wakeCount = 0;
  }

  // Turn the BOD off for the duration of sleep only (saves ~15-20uA); it re-enables
  // automatically on wake, so brown-out protection still applies while running.
  // A VCC dip below ~2.7V that is still present at the next wake (every ~9s) triggers
  // a brown-out reset; only dips that start and end within one sleep are missed.
  // Timed sequence: sleep_cpu() must follow within 3 cycles of sleep_bod_disable(),
  // and sei() delays interrupts by one instruction so the WDT can't fire in between.
  // Has no effect if the BOD is already disabled by fuse.
  cli();
  sleep_enable();
  sleep_bod_disable();
  sei();
  sleep_cpu();
  sleep_disable();
}
