/*
 * CAVEMAN UPS WATCHDOG
 * Arduino DUE - Battery voltage monitoring + NUT daemon graceful shutdown
 * 
 * SYSTEM ARCHITECTURE:
 * Deep cycle marine battery (13.2V fully charged) → 2000W inverter → 120V AC
 * Monolith + peripherals draw from AC (via PSU).
 * Arduino DUE monitors battery voltage via ADC.
 * When battery drops to 12V, Arduino triggers graceful system shutdown via NUT.
 * System powers down → current draw stops → battery voltage recovers naturally.
 * Future: WOL (Wake-on-LAN) for remote restart.
 * 
 * Hardware:
 * - ADC pin A4 (PA4): Battery voltage input (via 50kΩ trimpot voltage divider)
 * - USB: Power (5V from inverter) + Serial comm to NUT daemon
 * 
 * Voltage divider: Battery 0-13.2V → 50kΩ trimpot → A4 → GND
 * Divider ratio: 13.2V input / 3.3V output = 4.0x
 * ADC scaling: 13.2V input = ~3.3V at ADC = 4095 counts (safe margin)
 * Conversion: battery_voltage = (adc_reading / 4095) * 3.3V * 4.0
 * 
 * VOLTAGE OUTPUT:
 * Serial line: "V: 12.34V (ADC: 3945)"
 * Read by /usr/local/bin/ups_relay.sh which writes to /tmp/ups_status
 * 
 * SHUTDOWN SIGNAL:
 * Serial line: "SHUTDOWN_REQUEST"
 * Read by /usr/local/bin/ups_relay.sh which triggers NUT daemon
 */

// Configuration (stored in EEPROM, load on boot)
struct Config {
  float trip_voltage;     // Voltage threshold to trigger shutdown (volts)
  float hysteresis;       // Voltage band to prevent chatter (volts)
  int check_interval_ms;  // ADC read interval (milliseconds)
  int serial_baud;        // Serial baud rate
};

Config config;
bool shutdown_triggered = false;
unsigned long last_check_time = 0;
float last_voltage = 0.0;

// EEPROM addresses (Arduino DUE has 4KB EEPROM)
const int EEPROM_TRIP_ADDR = 0;
const int EEPROM_HYST_ADDR = 10;
const int EEPROM_INTERVAL_ADDR = 20;

// ADC configuration
const int ADC_PIN = A4;                  // PA4 (ADC4) - clean pin, no CAN conflicts
const int ADC_RESOLUTION_BITS = 12;      // DUE has 12-bit ADC
const float VREF = 3.3;                  // ADC reference voltage
const float BATTERY_MAX_VOLTAGE = 13.2;  // Marine battery fully charged
const float ADC_MAX_VALUE = 4095.0;      // 12-bit max

void setup() {
  // Initialize serial (USB on Arduino DUE)
  Serial.begin(9600);
  delay(2000);  // Wait for serial port to stabilize

  Serial.println("\n=== CAVEMAN UPS WATCHDOG ===");
  Serial.println("Booting...");

  // Initialize ADC
  analogReadResolution(ADC_RESOLUTION_BITS);
  pinMode(ADC_PIN, INPUT);

  // Load configuration from EEPROM
  load_config();

  Serial.print("Trip voltage: ");
  Serial.print(config.trip_voltage);
  Serial.println(" V");
  Serial.print("Hysteresis: ");
  Serial.print(config.hysteresis);
  Serial.println(" V");
  Serial.print("Check interval: ");
  Serial.print(config.check_interval_ms);
  Serial.println(" ms");

  Serial.println("Ready.");
  Serial.flush();
}

void loop() {
  unsigned long now = millis();

  // Check voltage at configured interval
  if (now - last_check_time >= config.check_interval_ms) {
    last_check_time = now;
    check_voltage();
  }

  // Keep serial responsive
  delay(100);
}

void check_voltage() {
  // Read ADC multiple times and average to reduce noise
  int sum = 0;
  const int SAMPLES = 10;
  for (int i = 0; i < SAMPLES; i++) {
    sum += analogRead(ADC_PIN);
    delayMicroseconds(100);
  }
  int adc_value = sum / SAMPLES;

  // Convert ADC reading to actual voltage
  // ADC reads 0-3.3V, but actual battery is 0-13.2V (via 50kΩ trimpot divider)
  // Divider ratio: 13.2V / 3.3V = 4.0x
  const float DIVIDER_RATIO = 4.0;
  float battery_voltage = (adc_value / ADC_MAX_VALUE) * VREF * DIVIDER_RATIO;

  // Output voltage to serial (ups_relay.sh reads and logs to /tmp/ups_status)
  Serial.print("V: ");
  Serial.print(battery_voltage, 2);
  Serial.print("V (ADC: ");
  Serial.print(adc_value);
  Serial.println(")");
  Serial.flush();

  last_voltage = battery_voltage;

  // Shutdown trigger logic with hysteresis
  if (!shutdown_triggered) {
    // Normal state: check if we've dropped below trip point
    if (battery_voltage < config.trip_voltage) {
      shutdown_triggered = true;
      trigger_shutdown();
    }
  } else {
    // Shutdown already triggered: only reset if voltage recovers well above trip
    if (battery_voltage > (config.trip_voltage + config.hysteresis)) {
      shutdown_triggered = false;
      Serial.println(">>> Shutdown reset (voltage recovered)");
      Serial.flush();
    }
  }
}

void trigger_shutdown() {
  Serial.println("\n!!! VOLTAGE CRITICAL !!!");
  Serial.print("Voltage: ");
  Serial.print(last_voltage, 2);
  Serial.print("V below threshold: ");
  Serial.print(config.trip_voltage);
  Serial.println("V");
  Serial.flush();

  // Send shutdown command to NUT daemon on host
  Serial.println("SHUTDOWN_REQUEST");

  // Flash status: repeat shutdown signal to ensure delivery
  for (int i = 0; i < 5; i++) {
    delay(500);
    Serial.println("SHUTDOWN_REQUEST");
  }

  Serial.println("Shutdown signal sent. Awaiting host graceful shutdown...");
  Serial.flush();
}

void load_config() {
  // Default configuration for deep cycle marine battery
  config.trip_voltage = 12.0;       // Shutdown at 12V (safe discharge for marine battery)
  config.hysteresis = 0.3;          // 0.3V band to prevent shutdown chatter
  config.check_interval_ms = 5000;  // Check every 5 seconds
  config.serial_baud = 9600;

  // TODO: Load from EEPROM if implemented
  // For now, defaults are hard-coded above.
  // To add EEPROM support:
  // - Read float from EEPROM_TRIP_ADDR, etc.
  // - Validate ranges before accepting (e.g., 11.0V to 13.5V)

  Serial.println("Config loaded (marine battery defaults).");
}

void save_config() {
  // TODO: Implement EEPROM write
  // eeprom_write_float(EEPROM_TRIP_ADDR, config.trip_voltage);
  // etc.
}

/* 
 * SERIAL PROTOCOL (to NUT daemon on host via ups_relay.sh)
 * 
 * Arduino → Host:
 *   "V: 11.45V (ADC: 3456)"     - Voltage telemetry (every 5 seconds)
 *   "SHUTDOWN_REQUEST"           - Trigger graceful shutdown (repeat 5x on critical)
 * 
 * ups_relay.sh reads all lines:
 *   - Lines starting with "V:" → written to /tmp/ups_status
 *   - Lines with "SHUTDOWN_REQUEST" → triggers upsmon -c fsd
 * 
 * GRACEFUL SHUTDOWN FLOW:
 * 1. Battery voltage drops to 12V
 * 2. Arduino sends SHUTDOWN_REQUEST to serial 5 times
 * 3. ups_relay.sh receives signal and calls upsmon shutdown
 * 4. Monolith + peripherals power down gracefully
 * 5. Current draw stops → battery voltage rises back
 * 6. System sits idle, waiting for power-on signal
 * 
 * FUTURE: Wake-on-LAN (WOL)
 * - Configure NIC for remote wake on magic packet
 * - Allows remote restart from any network node
 * - Separate project; architecture supports it
 */
