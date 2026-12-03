#include <Arduino.h>
#include <avr/sleep.h>
#include <avr/wdt.h>
#include <util/delay.h> // Native AVR cycle-accurate delay header

// --- DEBUG CONFIGURATION ---
// Set one to 1 to enable. Both off = no debug output (smallest, lowest power).
#define DEBUG_SERIAL 0  // 2400 baud bit-bang serial output on TX_PIN
#define DEBUG_LED    0  // Blink-code output on LED_PIN (connect LED + resistor to GND)

#if DEBUG_SERIAL && DEBUG_LED
#error "DEBUG_SERIAL and DEBUG_LED together exceed the ATtiny13A's 1KB flash - enable only one"
#endif

#ifndef WDTIE
#define WDTIE WDIE
#endif

// --- PIN ASSIGNMENTS ---
const uint8_t RESET_PIN = PB4;          // Physical Leg 3 (PB4) -> Reset output (open-drain)
#define TX_PIN PB0                      // Physical Leg 5 (PB0) -> Serial TX (DEBUG_SERIAL)
const uint8_t LED_PIN = PB1;            // Physical Leg 6 (PB1) -> Debug LED (DEBUG_LED)
const analog_pin_t DELAY_PIN = A3;      // Physical Leg 2 (PB3) -> Delay input

// --- VOLTAGE-CALIBRATED CONSTANTS ---
// At 3.8V VCC, the Watchdog runs at ~8.2 seconds per wake cycle.
// 86,400 seconds / 8.2 seconds = ~10,536 wakes per day.
const uint32_t WAKES_PER_DAY = 10536UL;

// CRITICAL: Must use uint32_t to hold numbers above 65,535
volatile uint32_t wakeCount = 0;
uint16_t resetDays = 7;  // Default to 7 days maximum
uint32_t maxWakes;       // Will be calculated based on ADC reading
uint16_t adcValue;       // ADC reading of DELAY_PIN with internal pull-up enabled

// ADC thresholds (reading taken with internal pull-up forming a divider with the resistor)
const uint16_t ADC_SHORT_MAX = 15;   // Below this = shorted to GND (test mode)
const uint16_t ADC_OPEN_MIN  = 620;  // Above this = no resistor present


ISR(WDT_vect) {
  wakeCount++;
}


#if DEBUG_LED
// --- LIGHTWEIGHT BLINK DEBUGGER ROUTINE ---
// Each digit is shown as that many long blinks; a zero digit is one short blink.
void flashNumber(uint32_t val) {
  uint32_t divisor = 100000UL;  // Handle up to 6 digits
  bool started = false;

  digitalWrite(LED_PIN, LOW);
  delay(1500);

  while (divisor > 0) {
    uint8_t digit = 0;

    while (val >= divisor) {
      val -= divisor;
      digit++;
    }

    if (digit > 0 || started || divisor == 1) {
      started = true;

      if (digit == 0) {
        digitalWrite(LED_PIN, HIGH); delay(40);
        digitalWrite(LED_PIN, LOW);  delay(300);
      } else {
        for (uint8_t i = 0; i < digit; i++) {
          digitalWrite(LED_PIN, HIGH); delay(800);
          digitalWrite(LED_PIN, LOW);  delay(300);
        }
      }
      delay(1500);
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

void setup() {
  // Unused pins: enable internal pull-ups (DDRB is 0 at reset = input) so they don't float.
  // PB2 (leg 7) is always unused; TX/LED pins are unused when their debug option is off.
  // PB5 (leg 1) is the ATtiny's own RESET and already has a permanent internal pull-up.
  uint8_t unusedPins = (1 << PB2);
  #if !DEBUG_SERIAL
  unusedPins |= (1 << TX_PIN);
  #endif
  #if !DEBUG_LED
  unusedPins |= (1 << LED_PIN);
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

  #if DEBUG_LED
  digitalWrite(LED_PIN, LOW);
  pinMode(LED_PIN, OUTPUT);
  #endif

  if (isOpenPin()) {
    maxWakes = (uint32_t)resetDays * WAKES_PER_DAY;
    #if DEBUG_LED
    flashNumber(101010); // Marker: no resistor present
    #endif
    DBG_STR("\nOpen ");
  } else {
    // Scale linearly across the resistor band (ADC_SHORT_MAX..ADC_OPEN_MIN) so the
    // largest resistor below the open threshold approaches the full resetDays
    if (adcValue < ADC_SHORT_MAX) {
      maxWakes = 3; // Shorted = test mode, 3 wakes (~24s) before reset
    } else {
      maxWakes = (uint32_t)resetDays * WAKES_PER_DAY * (adcValue - ADC_SHORT_MAX)
                 / (ADC_OPEN_MIN - ADC_SHORT_MAX);
    }
    if (maxWakes < 3) maxWakes = 3; // Safeguard: Ensure at least 3 wakes before reset
    DBG_STR("\nScaled ");
  }

  DBG_NUM(resetDays);
  DBG_STR("\nADC ");
  DBG_NUM(adcValue);
  DBG_STR("\nmW ");
  DBG_NUM(maxWakes);
  DBG_STR("\n\n");

  #if DEBUG_LED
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
    DBG_STR("Rst\n");

    #if DEBUG_LED
    digitalWrite(LED_PIN, HIGH); // LED on for the duration of the reset pulse
    #endif

    // Pull RST to GND for 500ms, then release back to floating INPUT
    digitalWrite(RESET_PIN, LOW);
    pinMode(RESET_PIN, OUTPUT);
    delay(500);
    pinMode(RESET_PIN, INPUT);

    #if DEBUG_LED
    digitalWrite(LED_PIN, LOW);
    #endif

    wakeCount = 0;
  }

  // Turn the BOD off for the duration of sleep only (saves ~15-20uA); it re-enables
  // automatically on wake, so brown-out protection still applies while running.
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
