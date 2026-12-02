# Feature: esp32-homemade-sensors

> Estado: **planificado, sin iniciar** (2026-11-25). Sensores decididos y lista de compra cerrada
> (2026-11-26); falta comprarlos. Antes de empezar, revisar este plan con el usuario.

## Objetivo
Primera prueba con hardware casero: reemplazar el simulador por sensores reales conectados a un ESP32,
sin cambiar el backend, y demostrar el flujo completo de la tesis con mediciones físicas.

## Material disponible
ESP32, Arduino Nano, dos pantallas OLED I2C (3.3–5 V; probablemente SSD1306 128×64, dirección 0x3C).
Ninguno mide nada: faltan los sensores.

## Lista de compra
Tienda: **EC Robotics** (https://ecrobotics.com.bo, Bolivia). Los sensores se confirmaron disponibles ahí; los
genéricos son de catálogo habitual pero no se verificaron uno por uno, y lo de ferretería va aparte. Precio estudiantil presentando el carnet. Precios vistos el 2026-11-26.

### Sensores (decididos)
| Cant. | Componente | Precio | Para qué | Notas |
| --- | --- | --- | --- | --- |
| 2 | Sensor DS18B20 Sumergible (funda de acero) | 25 Bs c/u | Temperatura del líquido | Digital 1-Wire, ±0.5 °C, 3.3 V. Uno de repuesto o para un segundo tanque |
| 1 | Sensor de presión MPX5999D | 180 Bs (estudiantil) | Presión del espacio de cabeza (CO₂) | 0–1000 kPa, salida 0.2–4.7 V, 5 V → va al Nano. Sin rosca ni pico: hay que adaptar el montaje. Error ±2.5 % FS (~±0.25 bar): se compensa con calibración en dos puntos. **Solo gas, nunca líquido** |
| 1 | Módulo MPU6050 | — | Solo F5 (hidrómetro → densidad → alcohol) | Opcional |
| 1 | Módulo RTC DS3231 (con pila CR2032) | — | Hora de respaldo | El ESP32 sincroniza por NTP; el DS3231 guarda la hora si arranca sin WiFi o se corta la luz, así las lecturas en buffer salen con `recorded_at` correcto. Comparte el bus I2C con la OLED (dirección 0x68, sin conflicto) |
| (1) | Módulo DS18B20 | 25 Bs | Adaptador | Solo si trae bornera para el sensor sumergible (incluye el pull-up). Si trae el sensor soldado, no hace falta |

Descartados: BMP280/BMP180/BME280 (presión del aire ambiente, no del tanque), DHT/SHT (aire),
LM35/TMP36/NTC (no sumergibles, analógicos), termocupla K/MAX6675 (para altas temperaturas, ±2 °C),
MLX90614 (infrarrojo, superficie), MQ-3 (vapor en el aire, no % del líquido), YF-S201 (caudal) y
sensores de fuerza. Alternativa preferible para presión si se puede importar: HK1100C (rosca G1/4,
0.5–4.5 V); el plan F2 sirve igual para ambos. El RTC DS3231 no es imprescindible (el ESP32 mantiene la hora
de NTP mientras no se reinicie), pero se incluye como respaldo porque está disponible.

### Componentes genéricos
| Cant. | Componente | Para qué |
| --- | --- | --- |
| 1 | Kit surtido de resistencias (incluye 4.7 kΩ y 10 kΩ) | Pull-up del DS18B20; divisor de tensión si falta el conversor de nivel |
| 1 | Protoboard de 830 puntos | Armado sin soldar |
| 1 | Juego de cables jumper macho-macho | Protoboard |
| 1 | Juego de cables jumper macho-hembra | Pines del ESP32, Nano y OLED a la protoboard |
| 1 | Conversor de nivel lógico 3.3 V ↔ 5 V bidireccional (4 canales) | Enlace serie Nano (5 V) ↔ ESP32 (3.3 V) |
| 1 c/u | Capacitores de 1 µF y de 470 pF | Desacople de la alimentación y filtro de la salida del MPX5999D (según el datasheet) |
| 1 | Cable USB con datos para el ESP32 (micro-USB o USB-C, según la placa) | Programar y alimentar |
| 1 | Cable mini-USB con datos para el Nano | Programar y alimentar |
| 1 | Fuente 5 V / 2 A (sirve un cargador de celular) | Funcionar sin la PC |
| 1 | Tira de pines macho (headers) | Por si el ESP32, el Nano o las OLED vienen sin soldar |
| 1 | Bornera de 3 vías o terminales | Conexión firme del DS18B20 si no hay módulo adaptador |
| 2–3 | Pulsadores (tact switch 6×6) | Cambiar de pantalla en la OLED; reinicio o calibración del cero de presión |
| 5 | LEDs (verde, rojo, amarillo) + resistencias de 220 Ω | Estado a la vista: WiFi/MQTT conectado, error, envío |
| 1 | Pila CR2032 | Para el DS3231, si no viene incluida |
| 1 | Soldador de estaño + estaño | Soldar pines y conexiones definitivas |
| 1 | Termocontraíble surtido y cinta aislante | Aislar las uniones del DS18B20 y la manguera |
| 1 | Precintos (cintillos) | Ordenar cables cerca del fermentador |

### Ferretería / montaje (presión)
| Cant. | Componente | Para qué |
| --- | --- | --- |
| 1 | Conector neumático o pico para manguera de 4–6 mm | Acople sobre el orificio del MPX5999D |
| 1 | Epoxi de dos componentes (Poxipol o similar) | Pegar y sellar el acople sin tapar el orificio |
| 1 m | Manguera de 4–6 mm (silicona o PU) | Del sensor a la parte superior del fermentador |
| 1 | Manómetro de referencia (de neumáticos o de compresor) | Segundo punto de calibración (1–2 bar) |
| — | Agua jabonosa | Probar estanqueidad |

### Opcional
- Caja plástica estanca (tipo IP65) para la electrónica cerca del fermentador.
- Multímetro, si no hay: calibración y diagnóstico.
- Solo F5 (hidrómetro): batería 18650, porta-pilas, módulo cargador TP4056 y un tubo PET estanco
  ("preforma") que flote.

## Contrato que debe cumplir el dispositivo (ya existe, el backend no cambia)
- Tópico MQTT `fermon/tanks/{tank_id}/readings`, QoS 1, con usuario = `tank_id` y su contraseña
  (README, «Broker MQTT»). El broker ya no acepta anónimos.
- Payload JSON `{"sensor_id", "measurement", "value", "unit", "recorded_at"}`.
- Unidades y rangos: `temperature`/`celsius` (−20..100), `pressure`/`bar` (0..10), `alcohol`/`percent_abv` (0..20).
- `recorded_at` en ISO 8601 UTC con zona: el ESP32 debe sincronizar hora por NTP antes de publicar.
- El tanque se registra solo con la primera lectura; luego se renombra desde la UI (admin).
- Alternativa HTTP: `POST /readings` con `X-Device-Key` (`DEVICE_API_KEYS`).
- Referencia exacta del formato: el simulador (`simulator/`).

## Rol de cada placa
- **ESP32**: nodo principal (WiFi). Lee el DS18B20, publica por MQTT, OLED con temperatura, presión,
  estado WiFi/MQTT y último envío.
- **Arduino Nano**: su ADC es de 5 V, así que lee el MPX5999D (0.2–4.7 V) directo; el ESP32 no tolera
  más de 3.3 V y su ADC es poco lineal. Envía el valor al ESP32 por UART: la línea TX del Nano (5 V)
  necesita divisor resistivo o level shifter antes del RX del ESP32. Segunda OLED con la presión local.
- **OLED**: si comparten el mismo bus I2C, una debe pasar a 0x3D (puente de soldadura). En placas
  separadas no hay conflicto.

## Fases
- [ ] F1 — Banco con temperatura (firmware escrito y compilado, 2026-12-01: `firmware/esp32-node/`;
  falta probarlo con el hardware): ESP32 + DS18B20 + OLED. WiFi, NTP, MQTT QoS 1 (ojo: `PubSubClient`
  solo publica QoS 0; usar `esp-mqtt`/`AsyncMqttClient`), reconexión y buffer en RAM si se cae la red.
  Firmware con PlatformIO en `firmware/esp32-node/`, credenciales en un archivo ignorado por git.
  Validación: la lectura aparece en el dashboard como un tanque nuevo (p. ej. `tank-esp32`).
- [ ] F2 — Presión (firmware de ambas placas escrito y compilado; falta el hardware): Nano + MPX5999D + OLED, enlace serie con el ESP32. Montaje con acople y manguera
  en la parte superior del fermentador (solo gas). Calibración en dos puntos: cero al aire libre y un
  punto de 1–2 bar contra el manómetro de referencia.
- [ ] F3 — Prueba de punta a punta: renombrar el tanque, lote con rango y perfil, calentar el sensor con
  agua tibia → alerta fuera de rango, desconectar → alerta de sensor callado, finalizar → reporte PDF.
- [ ] F4 — Hacia la cervecería: ~~usuario/contraseña MQTT por dispositivo con ACL por tópico~~ (hecho
  antes de F1, ver `mqtt-authentication.md`: el usuario del dispositivo es el id del tanque); falta TLS.
- [ ] F5 (opcional) — Densidad: hidrómetro flotante tipo iSpindel (ESP32 + acelerómetro) → densidad →
  ABV. Probablemente conviene agregar una medición `gravity` en el backend y calcular el ABV allí.

## Firmware (2026-12-01)
- `firmware/esp32-node/` (PlatformIO, Arduino, `espressif32@6.9.0`). Detalle de conexiones, uso y
  calibración en su `README.md`.
- Lógica sin Arduino en `lib/fermon_core` con 22 tests nativos (Unity, `pio test -e native`).
  RED: el enlazado fallaba (`undefined reference to fermon::isClockValid` y el resto); GREEN: 22/22.
- Compila sin advertencias propias con presión apagada y encendida (RAM 17 %, flash 64 %).
- MQTT con `espMqttClient` (QoS 1 con PUBACK); la lectura sale de la cola solo al confirmarse.
- No registra lecturas sin hora válida (misma regla que el servidor: posterior a 2025-01-01).
- Usuario MQTT = `TANK_ID`, como pide la ACL del broker.
- Protocolo Nano → ESP32: `ADC <cuentas>\n` a 9600 baudios.
- Sketch del Nano en `firmware/nano-pressure/` (2026-12-02): promedio de 64 lecturas por segundo, línea
  por serie por software (D3), OLED en modo texto U8x8 (sin buffer: el Nano tiene 2 KB de RAM). Lógica
  en `lib/nano_core` con 8 tests nativos; uno es de contrato y pasa las 10 231 líneas posibles por el
  `parsePressureLine` del ESP32. RED: enlazado fallido (`undefined reference to nano::averageTenths`);
  GREEN: 8/8 (un test tenía mal la suma esperada y se corrigió). Compila: RAM 39 %, flash 40 %.
- Se compila en Docker: servicio `firmware` (perfil `firmware`); el flasheo pasa el puerto USB con
  `--device`. Esto resuelve el pendiente de abajo.

## Pendientes del entorno
- Puerto 1883 (2026-12-02): el host no tiene firewall activo (ufw no instalado; firewalld y nftables
  inactivos). El puerto se publica solo en `MQTT_BIND_ADDRESS` (por defecto `127.0.0.1`); en la PC de
  desarrollo `.env` lo fija en la IP de la LAN, que conviene reservar en el router.
- ~~Decidir si `firmware/` se compila en Docker~~: sí, servicio `firmware` de Compose.

## Restricciones
Las mismas del proyecto (ver `AGENTS.md`): ODD, Strict TDD donde aplique (lógica de firmware testeable
en nativo con PlatformIO `native`), Conventional Commits, código en inglés y planificación en español.
