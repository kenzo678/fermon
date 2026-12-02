# Feature: mqtt-authentication

> Estado: **terminado** (2026-12-01). Rama `feat/mqtt-authentication`.

## Objetivo
Que el broker MQTT exija usuario y contraseña antes de que el ESP32 (F1 de
`esp32-homemade-sensors.md`) se conecte por la red local. Adelanta la parte de credenciales de F4.

## Problema y por qué
`mosquitto.conf` tenía `allow_anonymous true` y el puerto 1883 está publicado: cualquier equipo de la
red podía publicar lecturas falsas en cualquier tanque (y abrir o cerrar alertas) o leerlas todas.

## Decisiones
- `allow_anonymous false` + `password_file` + `acl_file`. Mosquitto 2.1.
- Usuarios de servicio `fermon-ingestor` (solo lee `fermon/tanks/+/readings`) y `fermon-simulator`
  (solo publica). Contraseñas en `.env` (`MQTT_INGESTOR_PASSWORD`, `MQTT_SIMULATOR_PASSWORD`);
  Compose falla con un mensaje claro si faltan (`${VAR:?...}`), así no existe una contraseña por defecto
  pública.
- `mosquitto/entrypoint.sh` arma el archivo de contraseñas al arrancar: escribe `usuario:contraseña`
  con `printf` (builtin, no queda en argv), lo hashea en el lugar con `mosquitto_passwd -U` y le agrega
  `mosquitto/devices.passwd`. Copia la ACL a `/mosquitto/run` con dueño `mosquitto` y permisos 0600.
- Dispositivos: usuario = id del tanque, ACL `pattern write fermon/tanks/%u/readings`: un dispositivo
  robado o mal configurado solo puede escribir en su tanque. `devices.passwd` (ya hasheado) en
  `.gitignore`; se gestiona con `mosquitto_passwd` interactivo (README).
- Las pruebas de integración usan el prefijo `fermon-test`: ambos usuarios de servicio tienen
  `readwrite` ahí, y las pruebas usan las credenciales del propio contenedor.
- Backend (`MQTT_USERNAME`/`MQTT_PASSWORD`) y simulador (`SIM_MQTT_USERNAME`/`SIM_MQTT_PASSWORD`):
  contraseña como `SecretStr`; sin credenciales se conecta anónimo (útil fuera de Compose).
- Fuera de alcance: TLS (sigue en F4). Sin TLS la contraseña viaja en claro: aceptable solo en LAN.

## Tareas
- [x] T1 — Settings y fábricas de cliente con credenciales (backend y simulador), TDD.
- [x] T2 — Broker: config, ACL, entrypoint, Compose, pruebas de integración con credenciales.
- [x] T3 — README («Broker MQTT»), AGENTS.md, ESTADO, plan del ESP32.

## Criterios de aceptación
- Conexión anónima o con contraseña errónea → rechazada (`Not authorized`).
- El ingestor se suscribe y guarda lecturas; el simulador publica.
- Un dispositivo publica en su tanque; en otro tanque el broker descarta el mensaje.
- El ingestor no puede publicar en `fermon/...`.

## Progreso
- RED: 8 tests del simulador y 22 del backend fallan (campos `mqtt_username`/`mqtt_password` inexistentes
  y fábricas sin credenciales).
- GREEN: backend 1018 passed (incluye la integración MQTT contra el broker con contraseña), simulador
  87 passed (incluye su integración); ruff y mypy limpios.
- Verificación manual contra el broker real (script aiomqtt con contraseñas descartables): anónimo y
  contraseña errónea rechazados; `tank-esp32` publica en su tópico, su publicación en `tank-1` no llega;
  la escritura del ingestor en `fermon/` no llega. Se borró la lectura de prueba de la base dev.
