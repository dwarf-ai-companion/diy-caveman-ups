# Caveman UPS Installation Manual

## Overview

The Caveman UPS is a battery-backed power system with automatic graceful shutdown triggered by an Arduino DUE microcontroller monitoring battery voltage. When the battery voltage drops below a configurable threshold (default: 12V), the system initiates a clean shutdown without requiring external network infrastructure or traditional UPS hardware.

**Architecture:**
- Deep cycle marine battery (13.2V nominal) → Pure sine wave inverter → 120V AC system power
- Arduino DUE monitors battery voltage via ADC (pin A4)
- Voltage divider (50kΩ trimpot) scales 0-13.2V to 0-3.3V for ADC
- Serial daemon on host reads voltage telemetry and shutdown signals
- Graceful system halt triggered when threshold is reached

## Hardware Requirements

### Power Stage
- Deep cycle marine battery (12.6-13.2V nominal)
- Pure sine wave inverter (2000W minimum recommended)
- RV converter/charger (65A, 4-stage smart charging) for maintaining battery
- Heavy gauge battery cable (2AWG minimum)
- Isolation switch on battery positive

### Monitoring Stage
- Arduino DUE microcontroller
- Pinfox enclosure or equivalent (100x60x25mm minimum)
- 50kΩ trimpot (voltage divider adjustment)
- Terminal connectors and jumper wires
- Hot glue or potting for weatherproofing
- Velcro strips for non-permanent mounting

### Host Computer
- Linux system with SysVinit (Devuan, Debian, etc.)
- USB port for Arduino serial communication
- /dev/ttyACM0 or persistent symlink via udev

## Software Setup

### 1. Arduino Sketch

Upload `ups_watchdog.ino` to the Arduino DUE:

1. Install Arduino IDE (1.8.x or later)
2. Add Arduino SAM board support (Tools → Boards Manager → Arduino SAM Boards)
3. Open `ups_watchdog.ino`
4. Set Board: Arduino Due (Native USB Port)
5. Connect DUE via native USB port
6. Sketch → Upload

**Default Configuration:**
- Trip voltage: 12.0V
- Hysteresis: 0.3V (prevents shutdown chatter)
- Check interval: 5000ms
- Serial baud: 9600

The sketch monitors voltage and sends two types of serial output:
- `V: 12.34V (ADC: 3945)` - voltage telemetry (every 5 seconds)
- `SHUTDOWN_REQUEST` - critical signal when threshold hit (repeats 5x)

### 2. Linux Daemon Setup

#### A. Create udev rule for persistent serial symlink

Create `/etc/udev/rules.d/99-ups-watchdog.rules`:

```
SUBSYSTEM=="tty", KERNEL=="ttyACM*", ATTRS{idVendor}=="2a03", ATTRS{idProduct}=="003d", SYMLINK+="ttyUPSWatchdog", MODE="0660", GROUP="nut"
```

Reload udev:
```bash
sudo udevadm control --reload-rules
sudo udevadm trigger
```

Verify the symlink appears:
```bash
ls -la /dev/ttyUPSWatchdog
# Should show: lrwxrwxrwx 1 root root 7 May 23 22:15 /dev/ttyUPSWatchdog -> ttyACM0
```

**Note:** Vendor ID `2a03` is Arduino.org (used by Arduino DUE). If using a different board, verify with `lsusb`.

#### B. Install relay daemon

Copy `ups_relay.sh` to `/usr/local/bin/`:

```bash
sudo cp ups_relay.sh /usr/local/bin/ups_relay.sh
sudo chmod 755 /usr/local/bin/ups_relay.sh
sudo chown root:root /usr/local/bin/ups_relay.sh
```

The relay daemon reads from `/dev/ttyUPSWatchdog` and:
- Writes voltage telemetry to `/tmp/ups_status` (updated every 5 seconds)
- Catches `SHUTDOWN_REQUEST` and executes `shutdown -h +0`
- Logs all activity to `/var/log/ups_relay.log`

#### C. Install init script

Create `/etc/init.d/ups-watchdog`:

```bash
#!/bin/sh
### BEGIN INIT INFO
# Provides:          ups-watchdog
# Required-Start:    $local_fs $syslog
# Required-Stop:     $local_fs $syslog
# Default-Start:     2 3 4 5
# Default-Stop:      0 1 6
# Short-Description: Arduino battery voltage watchdog with graceful shutdown
### END INIT INFO

PIDFILE="/var/run/ups-watchdog.pid"

case "$1" in
    start)
        echo "Starting Caveman UPS Watchdog Monitor..."
        /usr/local/bin/ups_relay.sh > /dev/null 2>&1 &
        echo $! > "$PIDFILE"
        ;;
    stop)
        echo "Stopping Caveman UPS Watchdog Monitor..."
        if [ -f "$PIDFILE" ]; then
            kill "$(cat "$PIDFILE")"
            rm -f "$PIDFILE"
        else
            pkill -f ups_relay.sh
        fi
        ;;
    restart)
        $0 stop
        sleep 1
        $0 start
        ;;
    status)
        if pgrep -f ups_relay.sh > /dev/null; then
            echo "UPS Watchdog is running"
            exit 0
        else
            echo "UPS Watchdog is not running"
            exit 3
        fi
        ;;
    *)
        echo "Usage: $0 {start|stop|restart|status}"
        exit 1
        ;;
esac
exit 0
```

Set permissions:
```bash
sudo chmod 755 /etc/init.d/ups-watchdog
sudo chown root:root /etc/init.d/ups-watchdog
```

#### D. Enable on boot

```bash
sudo update-rc.d ups-watchdog defaults
```

Verify it's enabled:
```bash
sudo update-rc.d -n ups-watchdog enable
```

### 3. Clean Up Old UPS Configuration (if present)

If upgrading from a traditional UPS setup:

```bash
sudo /etc/init.d/nut-server stop
sudo /etc/init.d/nut-client stop
sudo update-rc.d nut-server disable
sudo update-rc.d nut-client disable
```

Remove old config:
```bash
sudo mv /etc/nut/ups.conf /etc/nut/ups.conf.old
```

## Calibration

### 1. Voltage Divider Adjustment

The trimpot is the voltage divider ratio. Adjustment is critical for accurate threshold detection.

With system running on battery (no load):

1. Check actual battery voltage with a multimeter on the battery terminals
2. Observe ADC value in the voltage output: `V: 12.84V (ADC: 3983)`
3. Adjust trimpot until ADC readings match expected values

**Expected relationship:**
- Battery 13.2V fully charged → ADC ~4095 (3.3V input to ADC)
- Battery 12.0V (trip point) → ADC ~3700 (2.88V input to ADC)
- Battery 11.0V low → ADC ~3338 (2.54V input to ADC)

If readings are off, the divider ratio needs adjustment. Measure actual voltage at the ADC pin (A4) with a multimeter and adjust the trimpot until the ratio matches.

### 2. Test Threshold

Monitor voltage in real-time:

```bash
tail -f /tmp/ups_status
```

Manually lower the trimpot (simulating discharge) and watch voltage drop. When it reaches 12V, the system should initiate shutdown.

## Operation

### Starting the Watchdog

```bash
sudo /etc/init.d/ups-watchdog start
```

### Monitoring Voltage

```bash
tail -f /tmp/ups_status
# Shows: V: 12.84V (ADC: 3983)
```

### Viewing Relay Logs

```bash
tail -f /var/log/ups_relay.log
```

### Stopping the Watchdog

```bash
sudo /etc/init.d/ups-watchdog stop
```

### Manual System Shutdown

If manual shutdown is needed (not battery-triggered):

```bash
sudo shutdown -h +0  # Halt immediately
sudo shutdown -r +0  # Reboot immediately
```

## Troubleshooting

### Serial Port Not Found

**Problem:** `/dev/ttyUPSWatchdog` doesn't exist after plugging in Arduino

**Solution:**
1. Check if device appears as `/dev/ttyACM0`:
   ```bash
   ls -la /dev/ttyACM*
   ```

2. Verify udev rule is loaded:
   ```bash
   sudo udevadm test /sys/class/tty/ttyACM0
   ```

3. Check vendor ID:
   ```bash
   lsusb | grep Arduino
   ```

4. Reload udev and replug Arduino:
   ```bash
   sudo udevadm control --reload-rules
   sudo udevadm trigger
   ```

### Relay Not Starting

**Problem:** Watchdog service shows as running but no voltage output

**Solution:**
1. Verify relay script exists and is executable:
   ```bash
   ls -la /usr/local/bin/ups_relay.sh
   # Should be: -rwxr-xr-x 1 root root
   ```

2. Test relay manually:
   ```bash
   sudo /usr/local/bin/ups_relay.sh &
   cat /dev/ttyUPSWatchdog
   ```

3. Check permissions on serial port:
   ```bash
   ls -la /dev/ttyACM0
   # Should be writable by nut group or user
   ```

### Inaccurate Voltage Readings

**Problem:** Voltage readings don't match actual battery voltage

**Solution:**
1. Verify ADC reference voltage (3.3V on Arduino DUE)
2. Adjust trimpot to calibrate divider ratio
3. Check for loose connections on voltage divider circuit
4. Verify 50kΩ trimpot is correct value (not 10k or 100k)

### System Reboots Instead of Halting

**Problem:** Shutdown triggers but system reboots

**Solution:**
1. Verify shutdown command works manually:
   ```bash
   sudo shutdown -h +0
   ```

2. Check relay logs for errors:
   ```bash
   tail -f /var/log/ups_relay.log
   ```

3. Ensure old UPS daemon (upsmon) is disabled:
   ```bash
   ps aux | grep upsmon
   # Should show no upsmon processes
   ```

### No Voltage Output File

**Problem:** `/tmp/ups_status` is not being created

**Solution:**
1. Verify relay is running:
   ```bash
   ps aux | grep ups_relay
   ```

2. Check relay logs:
   ```bash
   tail /var/log/ups_relay.log
   ```

3. Verify `/tmp` is writable:
   ```bash
   touch /tmp/test_write && rm /tmp/test_write
   ```

4. Restart the relay:
   ```bash
   sudo /etc/init.d/ups-watchdog restart
   ```

## Performance Notes

- ADC reads every 5 seconds (configurable in sketch)
- Voltage output updates every 5 seconds
- Hysteresis prevents shutdown chatter (default 0.3V)
- Serial communication at 9600 baud (standard for Arduino)
- Relay daemon uses minimal CPU (<0.1%)
- Battery voltage visible in `/tmp/ups_status` for monitoring tools or dashboards

## Future Enhancements

- OLED display showing real-time voltage and status
- EEPROM configuration storage (persistent settings across reboots)
- Wake-on-LAN support for remote restart
- Mobile monitoring via network socket
- Configurable trip voltage via serial commands
- Battery health estimation based on discharge curve

## Support

For issues or questions, check:
1. Relay logs: `/var/log/ups_relay.log`
2. System logs: `journalctl -u ups-watchdog` or `tail -f /var/log/syslog`
3. Serial output: `cat /dev/ttyUPSWatchdog`
4. Voltage file: `cat /tmp/ups_status`

---

**Version:** 1.0  
**Last Updated:** May 2026  
**Status:** Operational
