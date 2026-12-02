# Nodo ESP32 (F1/F2 de `odd/tasks/esp32-homemade-sensors.md`)

Lee la temperatura de un DS18B20 y, opcionalmente, la presión que le manda el Arduino Nano (MPX5999D).
Pone la hora (NTP, con el DS3231 de respaldo) y publica cada lectura por MQTT con QoS 1 en
`fermon/tanks/<TANK_ID>/readings`, con el mismo payload que el simulador. Muestra el estado en la OLED.

- `lib/fermon_core/`: lógica sin dependencias de Arduino (payload, hora, cola, validaciones, presión,
  parser serie, backoff). Tiene tests nativos.
- `src/main.cpp`: conecta esa lógica con el hardware.
- `include/config.h`: id del tanque, pines, intervalos, calibración. `include/secrets.h`: WiFi y
  contraseña MQTT (ignorado por git; copiar de `secrets.example.h`).

## Conexiones (ESP32 DevKit)

| Componente | Pin del componente | ESP32 |
| --- | --- | --- |
| DS18B20 | rojo / negro / amarillo (datos) | 3V3 / GND / **GPIO4**, con **4.7 kΩ entre datos y 3V3** |
| OLED SSD1306 (0x3C) | VCC / GND / SDA / SCL | 3V3 / GND / **GPIO21** / **GPIO22** |
| RTC DS3231 (0x68) | VCC / GND / SDA / SCL | 3V3 / GND / GPIO21 / GPIO22 (mismo bus que la OLED) |
| LED verde (broker conectado) | ánodo, con 220 Ω | GPIO25 |
| LED amarillo (lectura confirmada) | ánodo, con 220 Ω | GPIO26 |
| LED rojo (problema) | ánodo, con 220 Ω | GPIO27 |
| Botón A (cambiar pantalla) | un lado a GND | GPIO32 |
| Botón B (cero de presión, mantener 3 s) | un lado a GND | GPIO33 |
| Nano TX (presión, F2) | por el conversor de nivel 5 V → 3.3 V | GPIO16 (RX2), **GND común** |

Los módulos DS3231 tipo ZS-042 cargan la pila: con una CR2032 (no recargable) hay que quitar el
resistor o diodo del circuito de carga, o usar una LIR2032.

El LED rojo se enciende si la hora no es válida, si el DS18B20 da una lectura imposible (desconectado:
-127; sin conversión: 85) o si la cola se llenó y se perdieron lecturas (queda encendido hasta reiniciar).

## Preparar

1. En el servidor (README principal, «Broker MQTT»):
   - crear el usuario MQTT del dispositivo con el mismo nombre que `TANK_ID`;
   - poner en `.env` `MQTT_BIND_ADDRESS=<IP local de la PC>` y recrear el broker
     (`docker compose up -d --force-recreate mosquitto`): por defecto solo escucha en `127.0.0.1` y
     el ESP32 no lo alcanza;
   - reservar esa IP en el router (reserva DHCP), para que no cambie;
   - si hay un firewall activo, permitir el puerto 1883 solo desde la red local.
2. `cp include/secrets.example.h include/secrets.h` y completar WiFi (**2.4 GHz**, el ESP32 no usa
   5 GHz), la IP local de la PC con Docker (la misma de `MQTT_BIND_ADDRESS`) y la contraseña del
   dispositivo.
3. Si hace falta, cambiar `TANK_ID` en `include/config.h`.

## Compilar, probar y flashear (todo en Docker)

Desde la raíz del repositorio. La primera compilación descarga el toolchain del ESP32 (~unos minutos);
queda en el volumen `platformio`.

```sh
docker compose --profile firmware run --rm firmware                    # tests nativos de fermon_core
docker compose --profile firmware run --rm firmware pio run -e esp32   # compilar el firmware
# Flashear y ver el monitor serie (el puerto puede ser /dev/ttyUSB0 o /dev/ttyACM0: ver `ls /dev/tty*`)
docker compose --profile firmware run --rm --device /dev/ttyUSB0 firmware \
  pio run -e esp32 -t upload --upload-port /dev/ttyUSB0
docker compose --profile firmware run --rm --device /dev/ttyUSB0 firmware \
  pio device monitor -p /dev/ttyUSB0 -b 115200
```

Si la subida no arranca, mantener presionado el botón BOOT de la placa al empezar a subir.

## Funcionamiento

- Cada 30 s (`kSampleIntervalMs`) toma una lectura de cada sensor. **No registra nada sin hora válida**
  (posterior a 2025-01-01): el servidor la rechazaría. Al arrancar usa la hora del DS3231 si es válida;
  cuando NTP sincroniza, corrige el DS3231.
- Las lecturas van a una cola de 512 (~2 h de corte con dos sensores). Se publican de a una y salen de
  la cola solo cuando el broker confirma (PUBACK); sin confirmación en 15 s se reenvían. Los duplicados
  no importan: el servidor guarda cada lectura una vez.
- Reconexión al broker con espera creciente de 1 a 30 s. El WiFi reconecta solo.
- Pantallas (botón A): 1) temperatura, presión y estado; 2) IP, señal, hora UTC, origen de la hora,
  enviadas y perdidas; 3) diagnóstico de presión.

## Presión (F2)

Poner `PRESSURE_ENABLED` en 1 en `include/config.h` cuando el Nano esté conectado. El sketch del
Nano está en `../nano-pressure/` (conexiones del sensor y puesta en marcha en su README). Manda por
serie (9600 baudios) una línea por segundo:

```
ADC <cuentas>\n        cuentas 0..1023 del ADC de 10 bits (puede ser un promedio con decimales)
```

El MPX5999D es ratiométrico: con el sensor y el ADC del Nano alimentados por los mismos 5 V,
`cuentas / 1023 = Vout / Vs`, y la presión sale de la función de transferencia del datasheet
(`Vout = Vs × (0.000901 × P_kPa + 0.04)`). Una línea de más de 5 s de antigüedad no se usa.

Calibración en dos puntos:
1. **Cero**: con la manguera abierta al aire, mantener el botón B 3 s. Se guarda en la flash.
2. **Ganancia**: a 1–2 bar, comparar con el manómetro de referencia y poner
   `kPressureGain = manómetro / lectura del nodo` en `include/config.h`; recompilar.

## Problemas comunes

| Síntoma (monitor serie / pantalla) | Causa probable |
| --- | --- |
| `no DS18B20 found`, T `--.-` | Falta el pull-up de 4.7 kΩ o el cable amarillo no está en GPIO4 |
| `clock not set yet` | Sin WiFi o sin acceso a internet para NTP, y DS3231 ausente o sin pila |
| `MQTT disconnected (reason ...)` repetido | `MQTT_HOST` distinto de `MQTT_BIND_ADDRESS` (o la IP de la PC cambió), un firewall que bloquea el 1883, o usuario/contraseña (el usuario es `TANK_ID`) |
| Publica pero no aparece en el dashboard | `docker compose logs -f ingestor`: el motivo del descarte está en el log |
