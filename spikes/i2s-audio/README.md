# Spike: salida de audio I2S (MAX98357A)

Primer sonido del buddy. Proyecto aislado a propósito: si esto falla, solo
puede ser el cableado o la config de I2S. Metido en el firmware real, un fallo
sería ambiguo.

**Estado**: compila y corre en el S3 — `i2s up: bclk=15 ws=16 dout=18` sin
errores, y el bucle avanza. **Falta oírlo**: cuando esto se escribió el
amplificador aún no estaba cableado.

## Cableado

| Pin MAX98357A | A | Nota |
|---|---|---|
| Vin | **5V** | funciona a 3V3, pero suena bastante más flojo |
| GND | GND | compartido con el S3 |
| BCLK | GPIO **15** | |
| LRC | GPIO **16** | |
| DIN | GPIO **18** | |
| SD | GPIO **2** | el mute por firmware — la parte interesante |
| GAIN | al aire | 9 dB por defecto |
| + / − | altavoz | **ninguno de los dos va a GND** — ver abajo |

> ⚠️ La salida es **en puente (BTL)**: los dos terminales del altavoz están
> excitados, ninguno es masa. Poner a masa uno de los dos es cortocircuitar
> media etapa de salida. En un ampli normal el negativo es masa; aquí no.

El conector del altavoz **no hay que cortarlo**: un latiguillo JST-PH hembra
con cables sueltos vale, y así se pueden probar altavoces distintos.

## Qué hace

Reproduce en bucle **un chirp sintetizado y luego un WAV** embebido en el
binario, con una pausa entre medias.

Ese A/B es el diagnóstico: el chirp lo genera el chip con matemáticas puras;
el WAV viene de un portátil. Si el chirp suena limpio y el archivo áspero, el
problema es el archivo o su conversión. Si los dos suenan igual de ásperos, es
el hardware, y no hay reconversión que lo arregle.

### Por qué WAV y no MP3

El MP3 necesita un decodificador (un componente más y CPU para moverlo); un
WAV que ya es PCM necesita leer la cabecera y nada más. Lo único que aporta el
MP3 es tamaño, y el tamaño no es nuestro problema: 16 kHz mono 16 bits son
32 kB por segundo, y al buddy le sobran los sonidos cortos. Este de 2,4 s son
76 kB dentro de una partición de app de 3 MB.

Si algún día hace falta MP3 —el TTS de la nube suele devolverlo— ese será el
momento de añadir el decodificador. Y puede que ni entonces: varias APIs de
TTS devuelven PCM directamente si se lo pides, y eso ahorra el decodificador
entero.

### Poner audio en el buddy

Ningún `.wav` está en git: el audio generado no pinta nada en el repositorio, y
uno de los archivos de prueba era la voz de alguien. Los dos que el firmware
necesita (`sounds/a_raw.wav` y `sounds/b_hp.wav`) los produce un script.

**Voz real, con OpenAI TTS:**

```bash
export OPENAI_API_KEY=sk-...      # el script no lo guarda en ningún sitio
python3 tts.py "Hola, soy tu buddy. ¿Qué tal suena mi voz?"
idf.py build flash monitor
```

Pide **wav**, no mp3. Ese es el motivo entero de que el firmware no lleve
decodificador: PCM dentro de un contenedor RIFF es leer una cabecera y ya. Vale
la pena recordarlo cuando se construya el bucle de voz de verdad — el
decodificador que todo el mundo da por obligatorio se esquiva pidiendo el
formato adecuado.

Opciones: `--voice`, `--model` (si la API rechaza el modelo, imprime su propio
error y `--model tts-1` es el recambio), `--instructions "cálido, juguetón"`.

**Sonido sintético, sin cuenta ni red:** `python3 make_sample.py`.

**Un archivo tuyo:**

```bash
ffmpeg -i loquesea.mp3 -ac 1 -ar 16000 -sample_fmt s16 sounds/a_raw.wav
ffmpeg -i loquesea.mp3 -ac 1 -ar 16000 -sample_fmt s16 \
  -af "highpass=f=400:poles=2,highpass=f=400:poles=2" sounds/b_hp.wav
```

- `-ac 1` mono, `-ar 16000` 16 kHz, `-sample_fmt s16` 16 bits PCM.
- **16 kHz no es capricho**: es lo que espera el speech-to-text de la nube, así
  que el bucle de voz nunca tendrá que remuestrear.
- El reloj I2S **sigue al archivo**, así que un 44,1 kHz suena a su ritmo.

### Por qué dos archivos

El mismo audio en crudo y filtrado paso alto a 400 Hz, **igualados en nivel**.
Medido sobre este altavoz: por debajo de 500 Hz está 20–30 dB caído. Esos
graves no llegan a ser sonido — solo mueven el cono, y un cono al final de su
recorrido distorsiona todo lo demás que pasa por él. Quitar lo que no se puede
reproducir suele hacer que un altavoz pequeño suene **más limpio, no más
delgado**. Igualados en nivel a propósito: lo más bajo siempre suena peor, y
eso falsearía la comparación.

Si B gana a A, es un resultado para el proyecto: **el buddy debería filtrar
paso alto todo lo que reproduzca**, y no cuesta nada en tiempo de ejecución.

`make_sample.py` regenera el sonido de ejemplo: notas con seis armónicos y
caída rápida, no una senoidal. Un tono puro es la mejor prueba para problemas
de reloj y la peor para todo lo demás — tiene una sola frecuencia, así que la
distorsión casi no tiene dónde notarse.

## Probarlo

```bash
cd spikes/i2s-audio
idf.py set-target esp32s3
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

El volumen está bajo a propósito (`PEAK 7000` de 32767). Súbelo cuando
sepas que suena bien; a ganancia máxima y 5 V, estos módulos son ruidosos.

## Qué hay que apuntar aquí después de oírlo

- [ ] ¿El tono es limpio, sin zumbido ni raspado?
- [ ] ¿Se oye algún clic periódico? (no debería: la costura está medida)
- [ ] Con el mute recuperado, ¿es **silencio de verdad** o solo más bajo?
- [ ] ¿Sisea con ceros? ¿Cuánto?
- [ ] ¿Sirve el volumen a 5 V, o hace falta tocar `GAIN`?
- [ ] ¿Los pines 15/16/18/2 se quedan, o chocan con algo al integrar?

Las conclusiones (y solo las conclusiones) se llevan a
[hardware/buddy-s3-audio.md](../../hardware/buddy-s3-audio.md) y al firmware.
