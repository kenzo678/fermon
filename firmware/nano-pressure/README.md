# Placa de presión: Arduino Nano + MPX5999D (F2 de `odd/tasks/esp32-homemade-sensors.md`)

El Nano lee el MPX5999D (su ADC de 5 V lee directo la salida de 0.2–4.7 V, que el ESP32 no tolera)
y cada segundo manda al nodo ESP32 una línea con el promedio de 64 lecturas:

```
ADC <cuentas>\r\n        cuentas 0..1023 con un decimal, p. ej. "ADC 133.1"
```

por serie por software en **D3**, a **9600 baudios**. Es el formato que lee `parsePressureLine` en
`../esp32-node/lib/fermon_core`; un test nativo pasa todas las líneas posibles por ese parser. La
misma línea sale por USB (115200) para depurar.

La OLED del Nano muestra la presión **sin calibrar**. El cero y la ganancia se aplican en el ESP32
(ver su README, «Presión»), que además pone la hora y publica la lectura.

- `lib/nano_core/`: promedio, formato de la línea, presión para la pantalla. Aritmética entera para
  el texto, porque el `printf` del AVR no imprime `float`.
- `src/main.cpp`: el sketch.

## Conexiones

| Componente | Pin del componente | Nano |
| --- | --- | --- |
| MPX5999D | 1 (Vout, el de la muesca) | **A0**, con **470 pF a GND** |
| MPX5999D | 2 (GND) | GND |
| MPX5999D | 3 (Vs) | **5V**, con **1 µF a GND** (cerca del sensor) |
| MPX5999D | 4–6 | sin conectar |
| OLED SSD1306 | VCC / GND / SDA / SCL | 5V / GND / **A4** / **A5** |
| Conversor de nivel | lado alto (HV) | 5V; canal HV1 ← **D3** |
| Conversor de nivel | lado bajo (LV) | 3V3 del ESP32; canal LV1 → **GPIO16** del ESP32 |
| — | GND | **GND común** con el ESP32 y ambos lados del conversor |

Sin conversor de nivel: divisor resistivo de D3 a GPIO16, 4.7 kΩ en serie y 10 kΩ de GPIO16 a GND
(~3.4 V). Revisar el pinout del sensor contra el datasheet antes de alimentarlo.

El sensor y la referencia del ADC tienen que ser **la misma alimentación de 5 V** (la del Nano): así
`cuentas / 1023 = Vout / Vs` aunque el USB entregue 4.8 V en lugar de 5 V.

**Solo gas**: la manguera va a la parte superior del fermentador, nunca al líquido.

## Compilar, probar y flashear (en Docker, desde la raíz del repositorio)

```sh
docker compose --profile firmware run --rm -w /firmware/nano-pressure firmware                  # tests nativos
docker compose --profile firmware run --rm -w /firmware/nano-pressure firmware pio run -e nano  # compilar
docker compose --profile firmware run --rm --device /dev/ttyUSB0 -w /firmware/nano-pressure firmware \
  pio run -e nano -t upload --upload-port /dev/ttyUSB0
docker compose --profile firmware run --rm --device /dev/ttyUSB0 -w /firmware/nano-pressure firmware \
  pio device monitor -p /dev/ttyUSB0 -b 115200
```

Si la subida falla con `not in sync`, la placa tiene el bootloader nuevo: cambiar
`board = nanoatmega328` por `nanoatmega328new` en `platformio.ini`. Si el ESP32 también está
conectado por USB, cada uno aparece en su propio `/dev/ttyUSB*`.

## Puesta en marcha

1. Solo el Nano y el sensor, con la manguera al aire: el monitor USB debe mostrar
   `ADC ~41` (0.2 V) y la OLED cerca de `0.00 bar`. `SENSOR?` = lectura pegada a 0 o a 1023:
   sensor desconectado, sin alimentación o en corto.
2. Soplar suave por la manguera: el valor sube.
3. Conectar al ESP32 (conversor de nivel y GND común), poner `PRESSURE_ENABLED 1` en
   `../esp32-node/include/config.h` y reflashear el ESP32. Su pantalla 3 muestra el `ratio` recibido.
4. Calibrar en el ESP32: cero con el botón B y ganancia contra el manómetro (README del ESP32).
5. Probar estanqueidad con agua jabonosa antes de conectarlo al fermentador.
