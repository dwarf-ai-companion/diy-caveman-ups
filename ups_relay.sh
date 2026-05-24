#!/bin/sh
# /usr/local/bin/ups_relay.sh
# 
# Serial-to-NUT Watchdog Relay
# Reads Arduino DUE output on /dev/ttyUPSWatchdog
# - Voltage lines (V: ...) → written to /tmp/ups_status
# - SHUTDOWN_REQUEST → triggers NUT graceful shutdown
#
# Two-job middleware: telemetry logging + shutdown trigger

PORT="/dev/ttyUPSWatchdog"
BAUD="9600"
LOGFILE="/var/log/ups_relay.log"
STATUS_FILE="/tmp/ups_status"

# Initialize serial line parameters for text transmission
stty -F "$PORT" "$BAUD" cs8 -cstopb -parenb -icanon min 1 time 0 2>/dev/null

echo "[$(date)] UPS Watchdog Relay started on $PORT" >> "$LOGFILE"

# Read loop: handle both voltage telemetry and shutdown signals
while read -r line; do
    case "$line" in
        V:*)
            # Voltage telemetry line: write to status file for monitoring
            echo "$line" > "$STATUS_FILE"
            echo "[$(date)] Telemetry: $line" >> "$LOGFILE"
            logger -t UPS_WATCHDOG "$line"
            ;;
        *SHUTDOWN_REQUEST*)
            # Critical shutdown signal: trigger NUT daemon
            echo "[$(date)] CRITICAL: Low battery threshold hit! Initiating NUT shutdown sequence..." >> "$LOGFILE"
            logger -t UPS_WATCHDOG "SHUTDOWN_REQUEST received from Arduino DUE - initiating graceful shutdown"
            
            # Instruct the local NUT monitoring daemon to force an emergency shutdown
            upsmon -c fsd
            
            echo "[$(date)] Shutdown signal sent to NUT daemon" >> "$LOGFILE"
            break
            ;;
    esac
done < "$PORT"

echo "[$(date)] UPS Watchdog Relay terminated" >> "$LOGFILE"
