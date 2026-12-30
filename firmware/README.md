# Firmware — Desktop Buddy

El núcleo del framework: bus de eventos, host de Berry, drivers de Senses y
Expressions, el adaptador de cerebro cloud y la web de recarga en caliente.

## Un target

| | `esp32s3` (referencia) |
|---|---|
| Bus, Berry, web UI, cerebro cloud, tacto, NFC | ✓ |
| Cara GC9A01 a color | ✓ frame completo + caché PSRAM, **33 fps medidos** |
| Voz: pulsar para hablar | probada en hardware con OpenAI; con ElevenLabs, solo desde una computadora. Se activa con `BUDDY_VOICE_ENABLED` |
| Voz: «Hey, Buddy», sin tocarlo | probada en hardware, con OpenAI. Se activa con `sdkconfig.defaults.wake` |
| Modelo local | probado en un spike, no integrado |
| Verificado | en hardware, completo |

## La capa gráfica

Los ojos los dibuja **nuestro** renderer de campos de distancia (SDF), porque
la ceja y el guiño de felicidad se recortan de la forma como *cobertura* —
ninguna primitiva de librería expresa eso. Todo lo demás (driver del panel,
sprites, blitting) es **LovyanGFX**.

**La fuente también es nuestra**, y no por gusto: *todas* las que trae
LovyanGFX se paran en 0x7E/0x7F — `Font2` calcula literalmente
`(uniCode - 0x20) < 0x60`, 96 glifos. Es decir, `á` salía como un cuadrado.
Las únicas fuentes Unicode de la librería son las efont, y son 17–32 MB de
CJK. Así que `tools/make_font.py` genera `face_font.h`: Fredoka (licencia OFL) en
tres tamaños, 0x20–0xFF, y los dígitos del reloj en dos, con bordes suavizados.
Son unos **100 KB**. También genera `mono_font.h`, con Share Tech Mono (OFL), para los relojes técnicos: unos 24 KB. `face_text.h` escribe cada mensaje en el tamaño más grande en
el que cabe entero; si no cabe ni en el más pequeño, se pierde el final. Se regenera a mano y se commitea; el build no lo ejecuta.

Lo que va más allá de 0x00FF —las comillas curvas y las rayas que un LLM
adora— lo pliega `latin1.h` a ASCII antes de dibujar, porque un glifo que no
existe se dibuja como nada y `don’t` perdería el apóstrofo.

Los ojos se dibujan en cada cuadro, y a la pantalla va solo su recuadro: enviar
los 240×240 son 23 ms de SPI. Preguntar la distancia al borde en cada píxel era
lento, y por eso antes se guardaban tres aperturas ya dibujadas en PSRAM; ahora
solo la pregunta el borde y el interior se rellena de corrido, con los mismos
píxeles, y un parpadeo puede tener todos sus pasos. El método se midió primero en
[../spikes/lovyangfx-gc9a01/](../spikes/lovyangfx-gc9a01/README.md), que
registra las trampas — la principal: **LovyanGFX guarda los sprites de 16 bpp
en big-endian**; escribir little-endian nativo en `getBuffer()` convierte los
degradados en franjas arcoíris.

## El arranque

`face_start()` corre primero en `app_main`, así el splash está en pantalla
mientras lo lento pasa por detrás. La retroiluminación no se enciende hasta
después del init del panel — el arranque se lee como oscuro → estática → logo.
El logo del HackLab «sintoniza» como una tele estropeada (~1,6 s) y la línea
de estado la publican los pasos reales de `app_main` vía `boot.status`.
`boot.ready` hace glitch del splash a la cara. En un arranque típico la línea
se queda ~4 s en "conectando wifi": ese es el cuello de botella honesto. Si la
red no responde, espera 15 s y la criatura despierta igual; el WiFi se sigue
reintentando por detrás.

**El botón BOOT**: mantenerlo 3 s abre el portal WiFi (aparece el QR: ya se puede
soltar) y 10 s borra toda la configuración y lo que sabe de su dueño. El detalle está en
[docs/config-api.md](../docs/config-api.md).

## Setup

```bash
# 1. ESP-IDF v6.x (la v5 NO está soportada). El instalador EIM deja el script
#    de activación en ~/.espressif/tools/activate_idf_v6.1.sh — haz source.
# 2. Submódulos: Berry (VM de reflejos) y LovyanGFX (capa gráfica).
git submodule update --init
cd firmware/components/berry_host/berry
mkdir -p generate && python3 tools/coc/coc -o generate src default -c ../port/berry_conf.h
#    (Sin el submódulo/codegen el build compila igual, pero el buddy se queda
#     sin reflejos: el fallback en C se borró en #71 por ser una segunda copia
#     del comportamiento semilla que se desincronizaba en silencio.)

cd ../../..            # de vuelta a firmware/
idf.py set-target esp32s3    # el único target
idf.py menuconfig            # menú "Desktop Buddy": pines; WiFi y API key de fábrica (opcional)
idf.py build flash monitor
```

`set-target` regenera `sdkconfig` desde `sdkconfig.defaults` +
`sdkconfig.defaults.esp32s3`, con la tabla de particiones de 16 MB e imagen
de modelo local.

### Build de desarrollo

`CONFIG_BUDDY_DEBUG` viene en `n`, así que un `monitor` recién clonado sale
callado: no traza los eventos del bus, ni los cuerpos HTTP del cerebro, ni las
lecturas del táctil. Está en `n` por una razón medida —el tracer bloquea el bus
15-20 ms por gesto a 115200 baudios— que solo importa en un buddy terminado.
Mientras desarrollas, pide `sdkconfig.defaults.dev`. También quita la protección
de la página web, así que no es el que se le deja a un buddy que se va a casa de
alguien:

```bash
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32s3;sdkconfig.defaults.dev" set-target esp32s3
```

Los ficheros van explícitos a propósito: `-DSDKCONFIG_DEFAULTS` sustituye la
lista entera, y olvidar el del target deja el S3 sin PSRAM y por tanto sin
caché de ojos. El fichero es tuyo para crecer: lo que quieras en tu mesa y no
en el buddy de nadie más.

### Tus credenciales, y por qué no van en `sdkconfig`

`idf.py set-target` **regenera `sdkconfig` desde cero**, así que todo lo que
solo viviera ahí —tu SSID, tu contraseña, tu clave de API— desaparece. Duele
cada vez que se cambia de target o de versión de ESP-IDF.

Copia `sdkconfig.defaults.local.example` a `sdkconfig.defaults.local`, que
está gitignorado, y añádelo **al final** de la lista, que es la posición que
gana:

```bash
idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32s3;sdkconfig.defaults.dev;sdkconfig.defaults.local" \
       set-target esp32s3
```

Con eso, regenerar es gratis: `fullclean`, `set-target`, y sigues teniendo tu
red y tu clave.

Una clave que el código que compilas todavía no conoce sale entera en la salida
de la compilación, como `unknown kconfig symbol`. Pasa al volver a una rama vieja:
comenta esa línea antes, y no pegues esa salida en ningún sitio.

La clave de API no necesita estar ahí: se pone en `http://<ip>/settings`, se
guarda en NVS y manda sobre la compilada. Si la compilas de todas formas, **el
binario es una credencial**: `strings
build/buddy.bin` la encuentra. No lo pases por un taller ni lo cuelgues de
una release.

## Cableado

Los pines viven en `menuconfig`, nunca hardcodeados.

| Periférico | ESP32-S3 |
|---|---|
| GC9A01 (SPI, **3V3**) | SCL 12 · SDA 11 · CS 10 · DC 9 · RST 8 · BL 7 |
| Almohadilla táctil | GPIO 4 |
| Botón BOOT (el de la placa) | GPIO 0 |
| Anillo WS2812 (**5V**) | DIN 21 |
| RC522 (opcional, **3V3**) | SCK 39 · MISO 40 · MOSI 41 · SDA/CS 42 · RST 38 |

En el RC522 no hay ningún pin marcado «CS»: el módulo serigrafía **`SDA`**, que
en SPI es el chip select. El `IRQ` va sin conectar — el driver hace polling.

Guía paso a paso con checklist de primer arranque:
[../hardware/buddy-s3-display.md](../hardware/buddy-s3-display.md).

Minas del S3: 33–37 PSRAM octal, 19/20 USB, 26–32 flash, 0/3/45/46 strapping.

## La escalera de PoCs

1. **Latido** — flashea, mira el log serie, toca el jumper: `touch.pet` → el
   anillo respira. El bus funciona.
2. **Proto-cara** — la pantalla muestra dos ojos paramétricos: parpadeos,
   sacadas, emociones. Payloads de `face.emotion`: neutral, happy, curious,
   sleepy, surprised, angry, sad, suspicious.
3. **Cartuchos** — acerca un llavero RFID: `nfc.tag` + UID en el log. Pon tus
   UIDs en los reflejos, desde la web, y repite.
4. **Cerebro** — con WiFi + API key: acaricia el cable, el buddy pregunta a
   Claude y la emoción de la respuesta mueve la cara.
5. **Recarga en caliente** — abre `http://<ip-del-buddy>/`, edita reflejos en
   el navegador, sube — el comportamiento cambia sin reflashear. Si pide un PIN, sale en la
   pantalla y en el log serie. La tesis
   entera del framework en un botón.

## Estructura

```
components/bus/          bus de eventos (testeable en host — ver host_test/)
components/senses/       tacto, RC522 → eventos
components/expressions/  cara a color, anillo WS2812 ← acciones
components/pack/         los packs en flash: carga el activo (caras, moods, frases y carácter) y guarda los cambios
components/lines/        las frases del pack: escritas y recombinadas
components/markov/       el generador que las recombina (librería C)
components/brain/        contrato de cerebro: adaptador cloud (Claude)
components/actions/      lo que el buddy hace cuando se lo pide su dueño: una lista cerrada
components/notes/        lo que sabe de su dueño: en NVS, suyo y no del pack
components/home/         la casa: una frase a Home Assistant y lo que contesta
components/reminders/    recordatorios con fecha y hora: en NVS, como las notas
components/voice/        micrófono, parlante y los servicios que oyen y hablan (opcional)
components/timers/       cuentas atrás, y si hay alguien cerca
components/clock/        la hora local
components/config/       ajustes del dueño (validación y NVS) y quién puede cambiarlos (contrato en docs/config-api.md)
components/net/          WiFi, portal (AP y DNS) y hora por SNTP
components/webui/        servidor web: editor de reflejos (código o bloques), personalidad y ajustes. Las páginas, en www/
components/berry_host/   VM Berry, API buddy.*, despacho de eventos
main/                    arranque + el único reflejo del framework (brain.reply)
../packs/zero/           los reflejos Berry del pack semilla
```

El contrato de eventos completo (con dueños por prefijo y agujeros conocidos):
[../docs/event-registry.md](../docs/event-registry.md).

## Tests de host

```bash
cd host_test
c++ -std=c++17 -Wall -I../components/bus/include test_bus.cpp ../components/bus/bus.cpp -o test_bus
./test_bus    # se espera: "bus: all tests passed"

# El decodificador NDEF lee bytes de una pegatina que cualquiera puede dejar
# en tu mesa, así que se prueba con sanitizers puestos.
c++ -std=c++17 -Wall -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I../components/senses test_ndef.cpp -o test_ndef
./test_ndef   # se espera: "ndef: all tests passed"

# El normalizador de texto recorre UTF-8 del LLM hacia un buffer fijo: mismo
# tipo de código, mismos sanitizers.
c++ -std=c++17 -Wall -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I../components/expressions test_latin1.cpp -o test_latin1
./test_latin1 # se espera: "latin1: all tests passed"
```

Estos tres son un ejemplo. La lista completa, con el comando exacto de cada uno,
está en [build.yml](../.github/workflows/build.yml).

## Estado

- **Verificado**: compila en ESP-IDF v6.1; el bus pasa sus tests de host; el
  S3 completo funciona en hardware (cara, anillo, tacto, WiFi, cerebro
  Claude). Render medido: **30,3 ms/frame (33,0 fps)**.
- **Sin cablear todavía**: audio (INMP441/MAX98357A), tarjeta SD, sensores
  I2C.
