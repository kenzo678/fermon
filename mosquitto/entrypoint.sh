#!/bin/sh
# Builds the broker's password and ACL files, then starts Mosquitto.
#
# Service passwords come from the environment and are hashed with `mosquitto_passwd -U`, so they
# never appear in a command line. Devices are added to mosquitto/devices.passwd (already hashed;
# see the README) and appended as they are.
set -eu

: "${MQTT_INGESTOR_PASSWORD:?set MQTT_INGESTOR_PASSWORD (see the README, MQTT broker)}"
: "${MQTT_SIMULATOR_PASSWORD:?set MQTT_SIMULATOR_PASSWORD (see the README, MQTT broker)}"

config=/mosquitto/config
run=/mosquitto/run
umask 077
rm -rf "$run"
mkdir -p "$run"

printf 'fermon-ingestor:%s\nfermon-simulator:%s\n' \
  "$MQTT_INGESTOR_PASSWORD" "$MQTT_SIMULATOR_PASSWORD" > "$run/passwd"
unset MQTT_INGESTOR_PASSWORD MQTT_SIMULATOR_PASSWORD
mosquitto_passwd -U "$run/passwd"

if [ -f "$config/devices.passwd" ]; then
  if grep -qE '^(fermon-ingestor|fermon-simulator):' "$config/devices.passwd"; then
    echo "devices.passwd must not redefine the service users" >&2
    exit 1
  fi
  cat "$config/devices.passwd" >> "$run/passwd"
fi
cp "$config/acl" "$run/acl"

# Mosquitto drops to this user and wants its files private and owned by it.
chown -R 1883:1883 "$run"

exec /docker-entrypoint.sh "$@"
