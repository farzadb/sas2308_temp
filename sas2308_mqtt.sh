#!/bin/bash

MQTT_HOST="192.168.128.92"
MQTT_PORT="1883"
TRUENAS="truenas_admin@192.168.128.12"
BINARY="/root/sas2308_temp"
DEVICE="/dev/mpt2ctl"

DISCOVERY_TOPIC="homeassistant/sensor/sas2308_ioc_temp/config"
STATE_TOPIC="homeassistant/sensor/sas2308_ioc_temp/state"

DISCOVERY_PAYLOAD='{
  "name": "SAS2308 IOC Temperature",
  "unique_id": "sas2308_ioc_temp",
  "state_topic": "homeassistant/sensor/sas2308_ioc_temp/state",
  "unit_of_measurement": "°C",
  "device_class": "temperature",
  "value_template": "{{ value_json.temp_c }}",
  "device": {
    "identifiers": ["sas2308_hba"],
    "name": "SAS2308 HBA",
    "model": "SAS2308",
    "manufacturer": "Broadcom/LSI"
  }
}'

# Publish discovery config (retained so HA picks it up after restart)
mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -t "$DISCOVERY_TOPIC" -m "$DISCOVERY_PAYLOAD" -r

# Get temperature from TrueNAS
TEMP=$(ssh "$TRUENAS" "sudo $BINARY --json $DEVICE" 2>/dev/null)

if [ -z "$TEMP" ]; then
    echo "Error: failed to get temperature from TrueNAS" >&2
    exit 1
fi

# Publish state
mosquitto_pub -h "$MQTT_HOST" -p "$MQTT_PORT" \
    -t "$STATE_TOPIC" -m "$TEMP"
