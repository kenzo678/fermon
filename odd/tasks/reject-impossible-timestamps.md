# Feature: reject-impossible-timestamps

> Estado: **terminado** (2026-12-01). Rama `feat/reject-impossible-timestamps`.

## Objetivo
Que la ingesta rechace lecturas con un `recorded_at` que ningún sensor real pudo producir, antes de
conectar el ESP32 (F1 de `esp32-homemade-sensors.md`).

## Problema y por qué
Hasta ahora solo se exigía que `recorded_at` tuviera zona horaria. Un ESP32 que publica antes de
sincronizar NTP manda `1970-01-01T...Z`; un DS3231 que perdió la pila arranca en `2000-01-01`. Esas
lecturas se guardaban: registraban el tanque con un `first_seen_at` de 1970, ensuciaban los gráficos
y, con un reloj adelantado, la evaluación de alertas (que usa `recorded_at`) quedaba adelantada.

## Decisiones
- Regla pura en el dominio, `check_recorded_at(recorded_at, now)`; la hora actual la pone
  `IngestReading` con un `clock` inyectable (por defecto `datetime.now(UTC)`). No va en
  `Reading.__post_init__` porque depende de la hora y las lecturas guardadas deben poder cargarse.
- Futuro: se tolera un desfase de reloj de 5 min (`MAX_CLOCK_SKEW`).
- Pasado: piso fijo 2025-01-01 (`EARLIEST_RECORDED_AT`), no una antigüedad máxima: un dispositivo
  puede reenviar su buffer horas o días después de un corte y esas lecturas son válidas.
- Se valida antes de registrar el tanque: una lectura rechazada no crea tanques.
- Ambas entradas (MQTT y HTTP) pasan por `IngestReading`: MQTT descarta con advertencia, HTTP 422.

## Tareas
- [x] T1 — Regla de dominio + uso en `IngestReading` (TDD), tests de los dos adaptadores.
- [x] T2 — Spec `reading-ingestion`, README.

## Criterios de aceptación
- `recorded_at` en 1970/2000 o > 5 min en el futuro → rechazado, nada guardado, ningún tanque nuevo.
- Lectura de hace 2 días → aceptada.

## Progreso
- RED: `test_reading_time.py` falla al importar (`EARLIEST_RECORDED_AT` no existe); 4 tests nuevos de
  `test_ingest_reading.py` fallan; con la implementación retirada, los 4 casos nuevos de MQTT y HTTP
  fallan (la lectura se guardaba).
- GREEN: suite completa del backend 1033 passed; ruff y mypy limpios.
- Dos tests de integración (`test_readings_api_integration.py`) publicaban lecturas 6 min en el
  futuro para cruzar el umbral de 5 min de alerta. Ahora configuran `alert_out_of_range_seconds=60`
  y separan las lecturas 90 s, sin salir del desfase permitido.
