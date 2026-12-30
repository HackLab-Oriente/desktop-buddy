# Formato de packs — propuesta borrador

Estado: **borrador para discusión** — se convierte en la spec `pack-format`
(`.kiro/specs/pack-format/`) cuando el equipo defina la dirección. Es una de
las cuatro piezas con contrato (dos tracks dependen de ella: el firmware carga
packs, la web los edita, los autores los escriben).

## Principios

1. **Convención antes que configuración.** Directorios reservados con
  significado fijo; lo demás que haya en el pack es asunto del autor.
2. **Las rutas son relativas al pack, siempre.** Los scripts nunca ven los
  montajes `/flash` o `/sd`; el resolvedor de assets del framework
   superpone ambos.
3. **Los bytes nunca entran a la VM de scripts.** Berry pasa rutas y
  decisiones; streaming, decodificación y buffers son trabajo de C++. Lo
   único que cruza a Berry son datos estructurados pequeños (`asset.json`,
   ≤ 4 KB).
4. **Los packs son compartibles por construcción**: sin secretos, sin estado
  específico del dispositivo, sin rutas absolutas. Comprime el directorio y
   ese es el cartucho.
5. **Media offline primero.** Todo lo que un pack necesita en *runtime* viaja
  en el pack; el LLM/TTS en vivo es para las partes sin guion.



## Estructura de directorios

```
<pack-id>/
  pack.json                 manifiesto obligatorio (esquema abajo)
  reflexes/
    main.be                 punto de entrada, opcional: sin él nada reacciona; otros .be se importan desde él
  faces/
    *.anim.json             definiciones de animación
    sprites/                sprite sheets (PNG o RGB565 .bin)
  lines/
    <expresion>.txt         banco de frases, una por línea — ver «De dónde salen las frases»
  sounds/                   audio pequeño (chirps, efectos) — residente en flash
  media/                    biblioteca opcional de contenido grande — residente en SD
```



### Niveles de almacenamiento

- `pack.json`, `reflexes/`, `faces/`, `sounds/` → **flash** (LittleFS,
`/flash/packs/<id>/`). Siempre presentes; el pack arranca sin SD.
- `media/` → **tarjeta SD** (FAT, `/sd/packs/<id>/media/`). Opcional; si no
hay SD, las llamadas `asset.*` bajo `media/` devuelven nil y los reflejos
deciden el plan B.
- Orden de resolución: flash primero, luego SD. La misma ruta relativa en
ambos, así el contenido puede migrar de nivel sin tocar scripts.



### El pack del firmware y el tuyo

`packs/zero` viaja dentro de la app, y el firmware lo deja en
`/flash/packs/zero/` en cada arranque, igual al suyo. Por eso no se modifica: el
primer cambio que el dueño guarda desde la web lo copia a `/flash/packs/mi-buddy/`,
con ese `id`, y ese queda activo (`pack.active`, en
[config-api.md](config-api.md)). Actualizar el firmware cambia `zero` y no toca
la copia. Si el pack activo falta o no carga, el buddy arranca con `zero`.



## Manifiesto (`pack.json`)

```json
{
  "id": "boardgame-buddy",
  "name": "Board game explainer",
  "version": "0.2.0",
  "api_level": 1,
  "author": "cafe-member",
  "language": "es",
  "brain": {
    "system_prompt": "You are the warm, funny game-night host of this café…",
    "guardrails": "Only discuss the café's board games."
  },
  "voice": { "elevenlabs": "AbCdEf0123456789wxYZ", "openai": "marin" },
  "expressions": { "map": "faces/expressions.json" },
  "senses": { "touch": { "pet_ms": 400 } }
}
```

- `id`: kebab-case, igual al nombre del directorio.
- `api_level`: la versión de la API de scripts del framework a la que apunta
el pack, hoy `1`. El loader rechaza packs del futuro.
- `language`: el idioma en que le hablan, con las dos letras de ISO 639-1 (`es`).
Se le dice a quien transcribe la voz: sin él, una palabra corta dicha en voz baja
puede volver vacía o en otro idioma. Si el proveedor no conoce el código, se
pregunta otra vez sin él. Quien le hable en otro idioma a ese pack
puede salir mal transcrito; para que lo adivine, quita el campo.
- `brain.system_prompt`: quién es el buddy y cómo habla, incluido el idioma en
que responde (`language` no lo decide). Va con cada pregunta, hasta 1024
bytes en UTF-8. El firmware le añade después cómo tiene que hablar. Si falta
o no sirve, usa un carácter mínimo propio y lo dice en el log.
- `brain.guardrails`: **todavía no se lee**, y el log lo avisa. Se concatenarán de forma no
negociable después del prompt — los packs tipo kiosco (de cara al público) viven
o mueren por este campo. Mientras tanto, esas reglas van en `system_prompt`.
- `voice`: con qué voz habla, una por proveedor: en `elevenlabs` el «voice ID», en
`openai` el nombre. Las dos son opcionales. El dueño elige el proveedor en Ajustes, y
el pack solo la voz. Sin ella, habla con la voz de Ajustes. También si el proveedor no
acepta la del pack: una voz de ElevenLabs puede no existir en otra cuenta, o no entrar
en su plan. En ese caso vuelve a intentar con la del pack a los diez minutos. Lo que diga se
cobra a la cuenta del dueño, sea cual sea la voz. Se cambia o se quita en la página
«Personalidad».
- `voice.mode`: **propuesto, todavía no se lee**. `"live"` (siempre TTS) o
`"cached-first"` (reproduce un archivo de media si el reflejo lo nombra, TTS si no). Manda
el dueño: con `voice.answers` en `text`, en sus [ajustes](config-api.md), no suena nada de esto.

Los tonos que dicen cuándo escucha tras una respuesta son del firmware, y cuáles suenan lo decide
el dueño (`voice.cues`). Un pack todavía no puede traer los suyos.



## Dos capas: expresión y presentación

**Decidido en la sesión 1 (2026-08-29):** hay dos capas, no tres. El
**registro** queda **pospuesto**, no descartado — ver más abajo.

| capa | quién la define | cuántas hay |
|---|---|---|
| **expresión** | quien escribe el pack | **abiertas** — inventa las que quiera |
| **presentación** | el pack, sobre primitivas del firmware | una por expresión |

Una **expresión** es un estado con nombre propio del pack: `huraño`, `festivo`,
`resacoso`. Trae consigo su banco de frases y su presentación — cara, color y
mood del anillo.

Si un pack declara `register`, el cargador lo ignora en silencio, que es lo que
hace con cualquier clave que no conoce.

Las claves del esquema van en inglés porque **son código**
([CONTRIBUTING](../CONTRIBUTING.md#idiomas)); los **valores** los escribe quien
hace el pack, en su idioma.

```json
{
  "huraño":  { "mood": "fuego" ,  "eye": { "width": 28, "openness": 55 } },
  "festivo": { "mood": "excited", "eye": { "width": 30, "lift": 14 } }
}
```

Esto es lo que deshace el vocabulario duplicado de
[#19](https://github.com/HackLab-Oriente/desktop-buddy/issues/19), y por una vía
más simple que la que se había propuesto: en vez de un vocabulario cerrado del
que todo deriva, **no queda ningún vocabulario cerrado**. Los moods los define
el pack a partir de primitivas de animación, y la presentación también. El
firmware deja de tener opinión sobre cómo se llaman las cosas.

### Los campos de una cara

Todos son opcionales, y se editan desde la página «Personalidad» del buddy. Un
número fuera de rango se lleva al límite más cercano, y una palabra desconocida
deja el valor de fábrica.

| campo | valores | qué es |
|---|---|---|
| `mood` | un nombre de `moods` | las luces que acompañan a la cara |
| `color` | `"#rrggbb"` | color de los ojos, la boca y el anillo |
| `fill` | `shade`, `two`, `rainbow` | un color con sombra, dos colores (con `color2`) o arcoíris |
| `flow` | `true` o `false` | el arcoíris se mueve |
| `blink_ms` | 200 a 60000 | cada cuánto parpadea |
| `mouth` | `none`, `smile`, `sad`, `flat`, `open`, `cat`, `teeth` | la boca |
| `cheeks` | `true` o `false` | mejillas |
| `pupil`, `pupil_size` | `none`, `round`, `slit`, `shine`; 10 a 90 | la pupila y cuánto del ojo ocupa, en % |
| `gesture` | `none`, `hop`, `shake`, `sink`, `jump`, `lean`, `doze`, `sweep`, `away`, `roll`, `stare`, `beat`, `drop`, `waddle` | lo que hace al llegar: abajo están todos |
| `eye.shape` | `round`, `heart`, `star`, `cross`, `arc` | la forma |
| `eye.count` | 1 o 2 | uno es un cíclope |
| `eye.width`, `eye.height` | 1 a 120 | ancho y alto. Cada unidad son 2,6 píxeles: 26 es un ojo de 68 |
| `eye.corner` | 0 a 50 | qué tan redondas son las esquinas: 0 es un rectángulo y 50 un óvalo |
| `eye.gap`, `eye.y` | 0 a 90; −60 a 60 | distancia de cada ojo al centro, y cuánto bajan |
| `eye.tilt` | −45 a 45 | grados: inclina los dos ojos en espejo, y con un número positivo suben las puntas de adentro |
| `eye.second` | 20 a 200 | tamaño del segundo ojo, en % del primero |
| `eye.openness` | 1 a 100 | qué tan abierto está el párpado de arriba, en % |
| `eye.lift` | 0 a 60 | cuánto sube el párpado de abajo |
| `eye.brow` | −1, 0 o 1 | ceño: triste, ninguno o enojado |

De fábrica: dos ojos `round` de 26 × 30 con `corner` 42 y `gap` 42, abiertos del
todo, color `#00beff`, un parpadeo cada 3800 ms, y sin boca, mejillas ni pupila.
`color2` es negro si falta.

De fábrica no hay gesto: lo pide cada cara, con `"gesture": "roll"`. Los que hay:

| gesto | qué hace | en `packs/zero` |
|---|---|---|
| `hop` | da dos saltos | `happy` |
| `shake` | tiembla de rabia | `angry` |
| `sink` | se hunde despacio y mira abajo | `sad` |
| `jump` | crece de golpe, del susto | `surprised` |
| `lean` | ladea la cabeza | `curious` |
| `doze` | cabecea y se despierta | `sleepy` |
| `sweep` | mira a un lado y al otro | `suspicious` |
| `away` | mira a otra parte | `huraño` |
| `roll` | pone los ojos en blanco | |
| `stare` | entrecierra los ojos | |
| `beat` | late como un corazón | |
| `drop` | se cae y queda torcida | |
| `waddle` | se balancea | |

Mientras escucha no hay gestos, y si se pone a pensar el gesto tiene un segundo para
acabar. Al hablar en voz alta la boca sigue la voz, y una cara sin boca saca una
mientras tanto.

La pupila sigue la mirada. `cross` y `arc` son trazos: no llevan párpados ni
pupila.

### El borde de la pantalla

Cada temporizador es un anillo en el borde que se va consumiendo, con el que
termina antes por fuera. Se ven los tres que terminan antes, aunque haya más. Los relojes
técnicos (`clock.style` en los [ajustes](config-api.md)) los muestran a su manera.
Tapan la cara: la pantalla tiene 120 píxeles de radio y quedan libres 113 con un
temporizador, 108 con dos y 103 con tres. Mientras el buddy escucha, su anillo
deja 103, 98, 93 y 88, según haya ninguno, uno, dos o tres. Una cara más ancha,
o que mira muy a un lado, pierde ahí el borde.

Los colores de los temporizadores son del firmware y no del pack: solo sirven
para distinguirlos.

### Los momentos: qué cara pone mientras escucha y piensa

Entre que sueltas el dedo y el buddy contesta pasan de 1,5 a 3 segundos. Sin una
cara que lo cuente, parece colgado. `moments`, en `pack.json`, dice cuál de las
expresiones del pack usar ([#74](https://github.com/HackLab-Oriente/desktop-buddy/issues/74)):

```json
"moments": { "listening": "surprised", "thinking": "curious", "timer": "happy" }
```

- `timer`: cuando termina un temporizador (`timer.done`) o toca un recordatorio (`timer.reminder`). Se queda puesta, como la
  de una respuesta.
- `listening`: mientras escucha (`voice.listening`), también si sigue escuchando después
  de responder. Si el buddy atiende a «Hey,
  Buddy», es lo que dice que la oyó. Un anillo en el borde de la
  pantalla, con el color de esta expresión, crece con la voz y tapa lo que llegue
  hasta ahí. Si corre algún temporizador, queda por dentro [de los suyos](#el-borde-de-la-pantalla). Con el reloj
  puesto, en su lugar hay cinco barras, o lo que dibuje el reloj técnico que haya.
- `thinking`: desde que terminas de hablar hasta que responde (`voice.thinking`).
- Es opcional. Si falta uno, o nombra una expresión que no existe, se usa
  `neutral`, y lo segundo sale en el log.
- La cara de la respuesta la reemplaza. Si no llega ninguna, el buddy vuelve a la
  que tenía antes.
- **Un reflejo manda más**: el que escuche el mismo evento y cambie la cara, gana.

Mientras piensa, sea de quien sea la pregunta, mira arriba y a los lados; un
`face.look` manda sobre eso el rato que dura.

`listening` y `thinking` valen solo para lo que se le dice al buddy de viva voz. Cuando la pregunta sale de
un reflejo, la cara la pone el reflejo, como hasta ahora. Hace falta un
buddy con micrófono.

### Las frases del firmware

Unas pocas cosas las tiene que decir el buddy aunque no haya internet ni reflejos.
De fábrica salen en español. `phrases`, en `pack.json`, las cambia por las del
personaje, o por las de otro idioma:

```json
"phrases": {
  "timer": "¡Tiempo! {time}",
  "cannot": "Eso no lo puedo hacer.",
  "timers_full": "No puedo contar más tiempos a la vez.",
  "no_clock": "No sé qué hora es.",
  "not_noted": "Eso no lo pude apuntar.",
  "reminder": "Recuerda: {text}",
  "reminder_late": "Aviso atrasado, {time}: {text}",
  "reminders_full": "No me caben más recordatorios.",
  "home_silent": "Home Assistant no me contesta.",
  "home_key": "Home Assistant no acepta mi clave.",
  "home_partly": "En la casa no todo hizo caso: {text}",
  "home_guarded": "Puertas, garajes y alarmas, mejor tú.",
  "rest_done": "Lo demás quedó hecho.",
  "rest_partly": "De lo demás, hice solo una parte.",
  "rest_undone": "Lo demás no lo hice."
}
```

- `timer`: terminó un temporizador. `{time}` es lo que duraba, como `10:00`.
- `cannot`: el dueño pidió algo que no se pudo hacer. `timers_full`: ya hay ocho
  temporizadores. `no_clock`: no sabe la hora, o el dueño eligió no mostrarla.
  `not_noted`: no pudo guardar algo sobre su dueño. `reminders_full`: ya hay veinte
  recordatorios.
- `reminder`: toca un recordatorio. `{text}` es lo que hay que recordar; si la frase no lo
  lleva, va detrás. `reminder_late`: su hora pasó hace más de cinco minutos, porque el buddy
  estaba apagado. `{time}` es esa hora, `8:00`, con la fecha si fue otro día. Las dos
  aceptan los dos huecos. En la pantalla caben 127 bytes: si no cabe todo, ahí va solo el texto, y la voz lo dice entero.
- `home_silent`: Home Assistant no contestó, y pudo haber hecho la orden. `home_key`: no acepta
  la clave. `home_partly`: algo no hizo caso, y `{text}` son sus nombres. `home_guarded`: le
  pidieron abrir o desarmar algo. Lo demás lo dice Home Assistant con sus palabras.
- `rest_done`, `rest_partly` y `rest_undone` van detrás cuando se pidieron varias cosas y una falló, o la
  casa contestó: el resto se hizo, se hizo a medias o no se hizo.
- Todas son opcionales, de 120 bytes como máximo.

Los días, los meses y las palabras de los relojes son texto del sistema y salen en español.

### El registro: por qué se pospone

El registro —una *manera de hablar*: seco, cálido, urgente— tenía un solo
trabajo real: **ser el parámetro del modelo local.** Se le alimenta `seco: ` y
completa en ese tono.

El proyecto arranca con **banco de frases y Markov**, y ninguno de los dos lo
necesita: los dos van por expresión. Definir hoy un vocabulario cerrado sería
comprar un compromiso caro de cambiar para resolver un problema aplazado.

**La condición que lo reabre:** cuando se entrene el modelo, hará falta un eje
por el que organizar el corpus, y ahí el registro vuelve con toda su fuerza. El
juego propuesto y el método de rejilla siguen escritos más abajo, intactos,
para esa sesión. Lo que no hay es un vocabulario que el firmware o los packs
tengan que respetar hoy.

Lo único que el firmware exige de una tabla de expresiones es que **exista
`neutral`**. Ese es todo el contrato.

El cerebro elige entre todas las expresiones de la tabla y solo ve su nombre, así
que conviene uno que diga cuándo usarla. Entre todos los nombres caben unos 250
bytes; las que no quepan siguen sirviendo desde los reflejos. Los nombres van en
UTF-8 y sin repetir: si dos son iguales, vale el primero.

Un detalle de vocabulario, porque muerde: en este proyecto **«registro»
significa ya dos cosas** — esta capa lingüística y el *registro de eventos*
(`event-registry.md`). Son cosas distintas; el segundo sigue muy vivo.

## De dónde salen las frases

**Decidido: todas las fuentes son añadidos sobre el banco, y se eligen por
expresión.** ([#17](https://github.com/HackLab-Oriente/desktop-buddy/issues/17))

- El **banco** vive en `lines/<expresión>.txt`, una frase por línea. Siempre.
- **`use_markov: true`** recombina ese mismo banco. Activo desde la v1.
- **`use_model: true`** añade el modelo local. **Pospuesto junto con el
  registro**: la sección sigue especificada porque no cambia, pero no hay nada
  que implementar hasta que exista el modelo entrenado.

### `use_model` es un añadido, no una alternativa

`use_model: true` **no exime de tener `lines/<expresión>.txt`.** Si no hay
modelo, si falla o si tarda de más, se cae al banco. Es la única lectura
compatible con «nunca un ladrillo»: una expresión sin frase deja al bicho mudo.

Por eso es un booleano y no un `source: "bank" | "model"`. Un enum diría que la
fuente *es* el modelo, y sería mentira — el banco sigue ahí y sigue haciendo
falta. Un booleano dice lo que de verdad pasa: «además, prueba el modelo». Y
como el valor por defecto es `false`, la expresión normal no escribe nada.

**Pero el nombre no es la defensa: la defensa es el validador.** El validador
de packs mira que esté `lines/<expresión>.txt` para **toda** expresión, use modelo
o no: es un error si la expresión pide `use_markov`, y un aviso si no. Un pack sin banco está roto de una forma que no se nota hasta que falla el
modelo, que es el peor momento para enterarse.

### El modelo es *el* del dispositivo. No hay opciones

`use_model` no lleva parámetro y no lo va a llevar: **hay un solo modelo, el
que está flasheado en la partición `model` del chip**, y un pack lo
**referencia**, nunca lo trae. Un pack pesa kilobytes; un modelo, megas.

No es un hueco por rellenar, es una decisión: **no se soportan varios
modelos.** Si algún día se soportaran, aparecería un campo entonces — no ahora,
y no «por si acaso». Si no hay modelo flasheado, `use_model: true` es
silenciosamente equivalente a `false`, que es justo lo que la caída al banco
garantiza.

### Nombres de archivo con acentos

El nombre del archivo sigue a **la expresión**, que la inventa quien escribe el
pack. `huraño` → `lines/hurano.txt`. Con #16 pospuesta y #19 resuelta, **el
nombre del banco no depende de ninguna decisión pendiente**: se escribe ya.

**Pero el nombre del archivo no los lleva.** El mismo acento se puede guardar de
dos formas distintas, y LittleFS las ve como dos archivos (ver abajo, lo del
Mac). `pack_image.py`, que mete `packs/zero` en el firmware, rechaza un nombre
con acentos.

Por eso **el nombre de la expresión puede llevar acentos y ñ, y el de su archivo
va sin ellos**: `huraño` → `lines/hurano.txt`, `tímida` → `lines/timida.txt`. Lo
resuelve el firmware al cargar el pack. Una expresión con un carácter que no
tiene letra simple equivalente (`ß`, un emoji, otro alfabeto) no puede tener
archivo propio. Si dos expresiones acaban en el mismo archivo, las dos lo usan.
En los dos casos sale un aviso en el arranque.

Lo demás que hay que saber:

- **La ñ de un Mac no es problema.** macOS puede guardar `ñ` como dos caracteres
  (NFD) y LittleFS compara bytes, así que `huraño.txt` podía «no existir» sin
  ningún error. Al ir el archivo sin acentos, se encuentra igual. Dentro del JSON
  y en los reflejos el nombre sí tiene que estar escrito siempre de la misma forma.
- **Para mostrarlo en pantalla, Latin-1 y ya**: la fuente cubre `U+0000`–`U+00FF`
  (acentos, ñ, ¿, ¡). Un nombre de expresión en japonés o con emoji se
  imprimiría vacío.

## Los registros — material para cuando se entrene el modelo

**Pospuesto, no descartado** (#16, sesión 1). Nada de esta sección aplica hoy:
ni el firmware ni los packs conocen los registros. Se conserva entera porque es
el punto de partida de la sesión de entrenamiento, y porque el método de
rejilla de más abajo es la parte que de verdad cuesta descubrir.

Siete, porque serían el vocabulario cerrado y deben caber en la cabeza.

| registro | la manera | `led.mood` sugerido |
|---|---|---|
| `cálido` | cercano, sin prisa | `calm` |
| `juguetón` | pica, se burla, no va en serio | `excited` |
| `curioso` | pregunta, se fija, no da nada por hecho | `thinking` |
| `urgente` | corto, reclama atención ya | `excited` |
| `seco` | mínimo, retiene, no colabora | `calm` |
| `somnoliento` | se apaga, se le va la frase | `off` |
| `llano` | informa y punto — el neutro | `calm` |

### Qué es escribir «en registro» y no «en situación»

Es la parte que se atraganta, así que aquí está la regla: **el registro es el
*cómo*, la expresión es el *cuándo*.** Los tres ejemplos de cada registro
contestan a propósito a situaciones distintas —un saludo, una reacción, una
negativa— para que lo único constante sea la manera.

**La prueba**: intercambia dos frases de registros distintos. Si el significado
sobrevive pero cambia la personalidad, has escrito registros. Si el significado
se rompe, has escrito expresiones.

**`cálido`**
> Ahí estás.
> Tómate tu tiempo, que no me voy a ningún lado.
> Te extrañé, aunque no lo diga.

**`juguetón`**
> ¿Otra vez tú? Qué pesado.
> Hazlo otra vez, a ver si te sale.
> Yo no vi nada. Yo no estaba.

**`curioso`**
> ¿Y eso qué es?
> Espera… ¿eso siempre estuvo ahí?
> Cuéntame más, que me da curiosidad.

**`urgente`**
> Eh. EH.
> Ahora, en serio.
> No, no, no — mira esto.

**`seco`**
> Ya.
> Si tú lo dices.
> HMPH.

**`somnoliento`**
> Mmm… ¿qué?
> Cinco minutos más.
> Sigo aquí… más o menos.

**`llano`**
> Listo.
> Conectado a la red.
> No encuentro esa tarjeta.

### Para qué sirven exactamente estos ejemplos

**No son bancos de frases.** Los bancos van por expresión (`lines/hurano.txt`) y
pueden ser todo lo específicos que quieran. Estos ejemplos definen **a qué suena
cada registro**, y sirven para dos cosas: escribir el prompt que condiciona al
modelo, y tener contra qué juzgar lo que el modelo devuelve.

Dicho de otro modo: nadie tiene que escribir un banco por registro. El registro
solo es el parámetro con el que se le pide al modelo.

### Frases cortas, y no por estilo

Tres razones medidas: la pantalla es redonda y de 240 px; el TTS se cobra por
carácter; y el buddy es **half-duplex**, así que mientras habla está sordo — una
frase larga es un rato largo sin poder escucharte.

## Los moods también son del pack

**Implementado.** Hasta ahora `led.mood` aceptaba cuatro valores fijos en C++
(`calm|excited|thinking|off`), que es una segunda lista cerrada compitiendo con
las ocho emociones — la mitad del problema de #19. Si los moods pasan a ser
datos del pack, esa lista deja de existir como vocabulario rival y se convierte
en un espacio de nombres abierto que cada pack llena.

```json
"moods": {
  "fuego":  { "anim": "pulse",   "colors": ["#ff3300", "#ff8800"], "period_ms": 1800 },
  "chispa": { "anim": "spin",    "colors": ["#ffcc00"], "period_ms": 600, "dir": "cw" },
  "duerme": { "anim": "pulse",   "colors": ["#101030"], "period_ms": 5000 }
}
```

El nombre de un mood es contenido del pack, no parte del esquema: se escribe en
el idioma del pack, como en el ejemplo anterior. `packs/zero` los
declara en inglés por ser el pack de referencia del repositorio, donde conviven
con los cuatro nombres que el firmware trae de suelo; es una convención de este
pack y no una exigencia del formato.

Y la cadena completa queda, sin ningún vocabulario cerrado en medio:

**expresión** (nombre, del pack) → **mood** (nombre, del pack) → **animación** (primitiva del firmware + parámetros del pack)

### Primitivas cerradas, no un lenguaje

`anim` sale de una lista corta y fija: **`solid`, `breathe`, `spin`, `pulse`,
`flow`, `off`**. `flow` reparte los colores por el anillo y los hace girar. Un `anim` que no esté en la lista cae a `breathe` — algo visible y
lento, nunca algo rápido ni a oscuras. La expresividad la ponen los parámetros —colores, periodo, sentido,
brillo—, no la gramática.

Es deliberado. Son **12 LEDs** actualizándose junto a una cara que renderiza a
30,4 ms/frame; un mini-lenguaje de animación aquí es una madriguera con muy
poco premio. Si alguien necesita algo que las primitivas no dan, ese es el
momento de añadir **una** primitiva más, no un intérprete.

Los parámetros: hasta ocho `colors`, `period_ms` (desde 80), `floor` (el brillo
mínimo, de 0 a 1), `dir` (`cw` o `ccw`) y `spread`, que con `true` enseña todos
los colores a la vez repartidos por el anillo. Sin `colors`, el anillo sigue a
los ojos, también con dos colores o arcoíris.

Cuando la página le da a una cara luces solo suyas, las guarda como un mood más,
`face:<expresión>`.

### El contrato del bus no cambia

`led.mood` sigue siendo el mismo evento con el mismo payload: un nombre. Lo
único que cambia es **de dónde se resuelve ese nombre** — de un enum compilado
a datos del pack. Ningún cambio en [event-registry.md](event-registry.md), y
los reflejos existentes siguen valiendo tal cual.

### Y otra vez el suelo

- Un pack **sin** `moods` se queda con los cuatro de siempre. `packs/zero`
  sigue funcionando sin tocar nada.
- Un mood que se nombre y no exista **deja el que estuviera puesto** y lo
  avisa por log, en vez de apagar el anillo. Mismo principio que la caída al
  banco: lo peor que puede pasar no es quedarse a oscuras sin explicación.

### Y una cosa que el `mood` de cada expresión sí cambia

Una expresión puede nombrar su mood (`"angry": { "mood": "intense" }`). Al llegar
`face.emotion` se aplica **como valor por defecto**: un `led.mood` publicado
después sigue ganando. Por eso los reflejos que ya existen —que publican los
dos— se comportan exactamente igual que antes, y los nuevos pueden publicar
solo `face.emotion` y dejar de repetirse.

### El cerebro pide un mood, no lo fija

El cerebro ya no publica `led.mood "thinking"` ni `led.mood "calm"`: publica
**intención**. `brain.thinking` cuando empieza a procesar, y `brain.idle` cuando
termina sin que una expresión fije el mood (un error, o una respuesta sin
emoción usable). Con qué mood se ve «pensando» y «en reposo» lo decides tú,
mapeando esos dos eventos en `reflexes/main.be`:

    buddy.on("brain.thinking", def (ev) buddy.led.mood("thinking") end)
    buddy.on("brain.idle",     def (ev) buddy.led.mood("calm")     end)

Un pack **con reflejos** que quiera indicador de «pensando» tiene que mapearlos:
si no lo hace, no hay indicador — es tu decisión, no un fallo. El firmware solo
trae un mapeo por defecto (`thinking`/`calm`) cuando la placa arranca **sin
reflejos**. Así, reemplazar la tabla de moods sin declarar `calm` o `thinking`
ya no convierte las señales del cerebro en no-ops.

`brain.reasoned` es opcional y no pide ningún mood: dice que el modelo razonó de
verdad. Llega con la respuesta, cuando la espera ya terminó. Un mood o un
`buddy.say()` puestos ahí se pisan con los de la respuesta; lo que funciona es
anotarlo y usarlo después:

    var reasoned = false
    buddy.on("brain.thinking", def (ev) reasoned = false end)
    buddy.on("brain.reasoned", def (ev) reasoned = true  end)
    buddy.on("brain.error", def (ev)
      if reasoned buddy.say("Lo pensé mucho y no me salió.") end
    end)

## Markov como segunda fuente de frases

**Implementado** (`components/lines` y `pack_lines.h`). Un reflejo pide una frase
con `buddy.line("happy")`: sale una del banco o una recombinada, según `mix`.
`buddy.say()` sigue diciendo el texto exacto que recibe.

El banco ya estaba decidido (#17), y con el modelo pospuesto **Markov es la
única fuente generativa de la v1**. Encaja como iba a encajar el modelo, no
como un sistema aparte: un booleano por expresión, que *añade* sobre el banco y
nunca lo sustituye.

```json
{
  "huraño":  { "use_markov": true, "markov": { "order": 1, "pool": "ariscas" } },
  "festivo": { "use_markov": true },
  "alerta":  { "use_markov": true, "markov": { "max_words": 8 } }
}
```

**No trae corpus propio.** Markov recombina `lines/<expresión>.txt`, el banco
que la expresión ya está obligada a tener. Sin banco no hay cadena, igual que
sin banco no hay nada.

### Mandos, con sus valores por defecto en `pack.json`

```json
"markov": { "order": 2, "mix": 0.5, "max_words": 18, "no_repeat_last": 12 },
"pools":  { "ariscas": ["huraño", "alerta"] }
```

| campo | por defecto | qué hace |
|---|---|---|
| `order` | `2` | palabras de contexto. **El mando de riesgo**: 2 conserva la concordancia casi siempre; 1 inventa mucho más y la rompe |
| `mix` | `0.5` | probabilidad de usar una frase generada en vez de una escrita. `0.0` = nunca generar |
| `max_words` | `20` | de 1 a 40. Una frase generada más larga se descarta entera, no se corta |
| `no_repeat_last` | `0` | de 0 a 32. No repetir las últimas N frases dichas. Mucha variedad percibida por muy poca memoria |
| `pool` | *(ninguno)* | nombre de un grupo declarado en `pools`. Sin él, recombina solo el banco de su propia expresión |
| `speak` | hereda de `voice.mode` | *(propuesto, llega con la voz)* si la frase generada va también al TTS; se puede apagar por expresión. El `voice.answers` del dueño manda |

Cualquiera de ellos puede sobrescribirse por expresión, como el `order: 1` del
ejemplo.

### Por qué `pool` y por qué `order` por expresión

Los dos salen de la misma medida. Con orden 2, en el corpus de prueba, las
expresiones de tono tierno o juguetón recombinaron bien —comparten trozos como
«yo te»—, pero las secas y las dramáticas produjeron **cero** frases nuevas:
sus frases son cortas y muy distintas entre sí, así que no hay ningún par de
palabras donde empalmar. Míralo en unas frases secas típicas —«Ya.», «Si tú lo
dices.», «HMPH.»— y se ve por qué: no comparten nada.

De ahí los dos mandos. `order: 1` deja generar a una expresión seca, aceptando
más frases raras. Y **`pool` junta los bancos de varias expresiones**, que es
la otra forma de tener material suficiente: más frases = más puntos de empalme.
Un `order` único global obligaría a elegir mal para alguien.

**Los grupos los declara el pack, no el proyecto** (decidido en la sesión 1).
En la propuesta anterior el pool era el registro, con la lista cerrada que eso
traía. Al posponerse el registro se conserva el mecanismo y se tira el
vocabulario: en `pools` el autor agrupa las expresiones que quiera y les pone
el nombre que quiera. Es lo mismo que ya se hizo con los moods — quien escribe
el pack nombra sus propias cosas.

Y es un mando que **importa más de lo que parece con pools pequeños**: la
variedad medida fue de 12,8 % de frases nuevas con 60 líneas de corpus y 44,7 %
con 920. Una expresión sola, con quince frases, vive en la peor parte de esa
curva.

### Lo que esto deliberadamente NO hace

- **No reintroduce sus frases en el banco.** Medido: el bucle se agota **en una
  sola vuelta**. La cadena solo recorre caminos que el banco ya tenía, así que
  devolver su salida no añade ni un estado ni una frase alcanzable — solo
  refuerza los caminos trillados y baja la variedad. Si alguien quiere más
  frases nuevas, se escriben a mano; es la única fuente de material nuevo.
- **No elige expresión.** Eso lo decide el reflejo o el cerebro, no la cadena.

### Qué pasa cuando algo está mal

**Una frase mal puesta nunca tumba el pack**: se corrige o se salta, y sale un
aviso en el registro de arranque. Las pruebas automáticas exigen que `packs/zero`
no tenga ninguno.

- Un número fuera de rango (`order` 1–3, `mix` 0–1) se lleva al límite más
  cercano.
- **Nunca mudo.** Si la generación no da nada, repite o pasa de `max_words`, sale
  una frase escrita.
- Una expresión sin `lines/<expresión>.txt` usa las frases de `neutral`; si tampoco
  las hay, las de cualquier otra.
- Un `pool` que no existe equivale a no poner ninguno.
- Una frase de más de 120 bytes no cabe en la pantalla y se salta. Cada banco
  puede tener hasta 64 KB, y entre todos caben 128 KB contando 4 bytes más por
  frase.

## Los sentidos: umbrales en el pack, decisiones en los reflejos

**Propuesta.** El bus lleva eventos discretos; los sensores dan valores
continuos. Alguien tiene que decidir que 0,4 g «es que me levantaron», y hoy ese
número estaría compilado en el firmware — el mismo error que tenía
`kEmotions`.

Ya está pasando: [`touch_sense.cpp`](../firmware/components/senses/touch_sense.cpp)
parte `touch.poke` de `touch.pet` en `< 400` ms. **Un buddy al que hay que
acariciar un segundo entero para que cuente como caricia es otro bicho.** Eso
es personalidad viviendo en un número mágico.

El reparto:

> **El pack pone los umbrales que convierten lecturas en eventos. Los reflejos
> deciden qué significan esos eventos.**

Lo que *no* se propone es un sistema de condiciones declarativas en el pack
(«cuando lleve rato solo, ponte somnoliento»). Eso ya lo hacen los reflejos, en
caliente y con toda la potencia de un lenguaje; una segunda capa de
comportamiento en JSON sería la duplicación de #19 otra vez, ahora en el
comportamiento. Y las condiciones crecen: «cuando lleve rato solo» acaba siendo
«cuando lleve rato solo Y nadie me toque hace 30 s Y sean más de las diez», que es
un lenguaje de scripting — y ya tenemos uno mejor.

```json
"senses": {
  "touch":    { "pet_ms": 400 },
  "idle":     { "after_s": 300 },
  "motion":   { "shake_g": 1.8, "pickup_g": 0.4 },
  "presence": { "arrive_after_s": 2, "leave_after_s": 30 }
}
```

### Valores por defecto

Como con las expresiones y los moods: **el pack sobrescribe, lo ausente usa el
built-in.** Un pack sin `senses` se comporta igual que hoy, y un pack puede
tocar un solo umbral sin declarar los demás.

| umbral | por defecto | de dónde sale |
|---|---|---|
| `touch.pet_ms` | **400** | el valor que ya está compilado; así nada cambia al adoptarlo |
| `idle.after_s` | **300** | los 5 min de `timer.idle`, que hoy son fijos |
| `motion.shake_g` | **1,8** | **provisional** — la capa de gestos necesita play-testing |
| `motion.pickup_g` | **0,4** | **provisional**, ídem |
| `presence.arrive_after_s` | **2** | el radar ve el movimiento antes de que te sientes |
| `presence.leave_after_s` | **30** | irse cuesta más que llegar, a propósito |

**Los umbrales van en pares, y ese hueco *es* la histéresis.** Un umbral único
tartamudea en la frontera: en el umbral exacto emitiría el evento y su
contrario en bucle. Por eso los umbrales van en pareja, con tierra de nadie en
medio.

Y una razón práctica que ya está escrita en
[hardware.md](hardware.md): la capa de gestos del MPU6050 «necesita
play-testing humano para ajustar umbrales — presupuesta una hora divertida».
Con los umbrales compilados, esa hora es un bucle de recompilar y reflashear.
Con los umbrales en el pack, es editar y recargar. Es la diferencia entre una
hora divertida y una hora miserable.

### Leer sensores desde Berry

```berry
buddy.sense(name)                 # un valor, o nil si no hay sensor / la lectura está vieja
buddy.sense([n1, n2, n3])         # varios de golpe -> map; una sola llamada nativa
```

**Sí, y con una regla que no es negociable: `buddy.sense()` lee una caché,
nunca el dispositivo.** Los sensores los sondea su propia tarea a su propio
ritmo y dejan el resultado en una instantánea; `buddy.sense()` lee memoria, en
microsegundos.

El motivo es el de siempre en este bus: **la entrega de eventos es monohilo y
un handler no puede bloquear.** Una lectura I2C del AHT20 tarda ~80 ms; hacerla
dentro de un handler congelaría la entrega de eventos para todo el mundo.

No es mecanismo nuevo: [hardware.md](hardware.md) ya dice que todos los
sensores alimentan el `sensor_snapshot` del Brain. Esto es un segundo
consumidor de algo que ya estaba diseñado.

**Por qué hace falta, y no basta con los eventos.** Los eventos dicen *cuándo
cambió algo*; la instantánea dice *cómo están las cosas ahora*. Un reflejo que
reacciona a `touch.pet` puede querer saber si hace calor — y eso no es un
evento, es estado ambiental. Sin API de lectura, cada pack acaba reconstruyendo
ese estado a mano guardando cada evento en variables globales… **y esa
reconstrucción está mal hasta que llega el primer evento.** Un buddy que
arranca sin que nadie lo toque no sabría nada de su entorno hasta que
algo cruce un umbral.

**Pide varios de una vez cuando los necesites juntos.** Un handler que quiere
luz, temperatura y presencia hace *una* llamada nativa y recibe un map con
exactamente esos tres, en lugar de tres llamadas:

```berry
var s = buddy.sense(["temp", "motion", "presence"])
if s["temp"] != nil && s["temp"] > 28 ... end
```

Esto es a propósito **lo contrario** de meter la instantánea entera en el
evento. La lista se paga solo cuando alguien la pide y solo por lo que pide;
la instantánea en el evento se pagaría en cada evento, la use alguien o no —
y el coste crecería con cada sensor que se añada, que es justo la dirección en
la que va el proyecto. La mayoría de los handlers (`touch.pet`, `nfc.tag` del
pack `zero`) no miran ningún sensor.

**`nil` cuando no hay dato, y esto importa.** Si el sensor no está montado, o
murió, o la lectura es vieja, `buddy.sense("temp")` devuelve `nil` — no el
último valor para siempre, y no cero. Un cero silencioso se lee como un dato
válido, que es exactamente la clase de fallo que nadie depura.

**Unidades reales, las mismas que los umbrales**: °C, g, segundos. Así un pack
razona a la vez sobre `shake_g: 1.8` y sobre lo que devuelve
`buddy.sense("motion")`, sin conversiones mentales.

```berry
buddy.on("touch.pet", def (ev)
  var t = buddy.sense("temp")
  if t != nil && t > 28
    buddy.face.emotion("sleepy")  # con calor, menos energía
  else
    buddy.face.emotion("happy")
  end
end)
```

### Una nota de privacidad que conviene no descubrir tarde

El radar mmWave sabe **cuándo estás en tu escritorio**, y a través de la
carcasa. Un pack puede leer eso y metérselo a `buddy.ask`, que lo manda a la
nube. No es un canal nuevo —un pack ya puede mandar texto arbitrario al
cerebro— pero el dato es bastante más personal que la mayoría. Va en la misma
conversación que la seguridad de instalar packs (#21, #24), no en esta.

## Animaciones de entrada y salida (propuesta)

**Idea de la sesión 1.** Cada pack trae una animación de **salida** y una de
**entrada**, y el cambio de pack se cuenta con ellas. Nace como una cuestión de
presentación: tapar el tiempo que tarda la carga.

### El orden importa, y es lo que hace que funcione

```
salida (pack viejo)  →  logo del HackLab (firmware)  →  entrada (pack nuevo)
                              ↑
                        aquí ocurre pack_load()
```

La clave es **qué se está dibujando durante el intercambio**. Si la transición
se pinta con datos del firmware —el logo, compilado dentro— entonces mientras
dura, la tarea de render **no lee ni una tabla del pack**, y no se ve una mezcla
de los dos. Por seguridad ya no hace falta: las tablas se cambian enteras y quien
las esté leyendo conserva la anterior.

De ahí el reparto:

1. **Salida** — la pone el pack viejo, que en ese momento sigue siendo válido
   por completo.
2. **Logo** — firmware puro. Es la ventana segura, y es donde ocurre el
   `pack_load()`. El logo del HackLab es el valor por defecto, no un relleno.
3. **Entrada** — la pone el pack nuevo, ya cargado.

El requisito de presentación y el de seguridad resultan ser el mismo requisito.

### Reglas

- **Salida del fallo.** Si el pack nuevo no carga, la entrada nunca llega: se
  vuelve a la cara del pack viejo y se dice que algo pasó. Sin esto el logo se
  queda en pantalla para siempre.
- **Tope de duración.** Un pack no puede secuestrar la pantalla con una salida
  de treinta segundos. El firmware corta.
- **Ambas son opcionales.** Sin ellas se ve solo el logo, que es exactamente el
  comportamiento correcto.
- Reutiliza la máquina del splash de arranque, que ya existe con su glitch.

### Formato: recomendación sin medir

**No está medido en nuestra placa, y conviene decirlo antes que la
recomendación.** Lo que se descarta con confianza:

- **Lottie**: vectorial, necesita un rasterizador en tiempo real. Dependencia
  cara para lo que da en un ESP32.
- **Canvas HTML**: en el dispositivo no hay navegador. Sirve como herramienta
  de autoría, no como formato.

Lo que se pelea de verdad:

| | autoría | coste en la placa |
|---|---|---|
| **Secuencia de frames** (RGB565 crudo) | exportar desde cualquier cosa | **115 KB por frame** a 240×240. 30 frames = 3,4 MB. Solo viable en una zona pequeña o con muy pocos frames |
| **GIF** | **cualquiera puede hacer uno** — el móvil, ffmpeg, herramientas de diseño | paleta + compresión; hay decodificadores pequeños y probados para ESP32 |

La recomendación es **GIF**, y el criterio no es cuál se dibuja mejor: es
**cuál puede crear alguien del lab que no programa**. Un solo archivo,
exportable desde cualquier herramienta, y la compresión por paleta va bien con
arte tipo logo.

Es una afirmación sin medir con la forma exacta de un spike: *¿cuánto cuesta
decodificar un GIF de 240×240 en el S3, y a cuántos fps?* Una pregunta, un
número, desechable.

## Superficie de la API de scripts (Berry)

**Lo marcado ✅ existe hoy; el resto está especificado y sin implementar.**
No hace falta `import buddy` — el prelude lo deja como global, y un `import`
falla porque los globales no se resuelven por ahí.

**Límites.** Un script admite unos 12 niveles de anidamiento, y cada handler
tiene 500 ms, igual que el código de `main.be` que corre al cargar. Si al
cargar se pasa de alguno, se conservan los reflejos anteriores.

**`bytes` y `open` no están disponibles**: daban acceso a toda la memoria del
buddy, incluidas la clave de API y la contraseña del WiFi. Aun así, Berry no es
una barrera de seguridad: instala solo packs de gente en la que confíes.

```berry
buddy.on(event, handler)          # ✅ "nfc.tag", "touch.pet", "timer.*", …
buddy.emit(event, payload)        # ✅ eventos propios entre reflejos
buddy.log(msg)                    # ✅ al log serie

buddy.asset.json(rel)             # small JSON → Berry map (≤4 KB), nil if missing
buddy.asset.exists(rel)           # cheap existence probe

buddy.face.emotion(name)          # ✅ la expresión que declare el pack
buddy.face.look(x, y)             # ✅ los ojos miran ahí 1,5 s; de -100 a 100, x a la derecha, y abajo
buddy.face.play(anim)             # by name from faces/
buddy.screen.show(rel)            # image from pack, C++ decodes/blits
buddy.sound.play(rel, done_cb)    # streamed by C++; callback on sound.done
buddy.led.mood(name)              # ✅ el mood que declare el pack
buddy.say(text)                   # ✅ publica speech.say: estas palabras exactas
                                  #    salen por la voz y la pantalla, o por
                                  #    la que elija el dueño (voice.answers)
buddy.line(name)                  # ✅ una frase del pack para esa expresión
                                  #    (sin nombre: la de la cara que tenga puesta)
buddy.ask(prompt)                 # ✅ le preguntas al Brain; ÉL decide qué dice el buddy.
                                  #    Va sola: sin lo hablado con el dueño, y no se recuerda
buddy.hint(text)                  # ✅ publica face.say: solo pantalla, nunca se pronuncia

buddy.sense(name)                 # lectura cacheada de un sensor; nil si falta o está vieja
buddy.sense([n1, n2])             # varios de golpe -> map, una sola llamada
buddy.lang                        # active language code, from pack
buddy.pack.meta                   # own manifest as a map
buddy.pack_load(id)               # ✅ pide cambiar de pack; ocurre DESPUÉS del dispatch
```

**`buddy.pack_load` es un método y no un evento, a propósito** (sesión 1). Dos
razones, y la segunda es la que decide:

- Nadie puede suscribirse a una llamada de función. Si fuera un evento del bus,
  un reflejo podría escucharlo y volver a publicarlo: bucle de recarga.
- **La bandera colapsa duplicados gratis.** Si tres handlers del mismo evento
  piden cargar, la bandera se sobrescribe y se carga una vez. Una cola de
  eventos habría encolado tres cargas.

Encaja con la distinción que ya hace el registro de eventos: **el bus lleva
hechos, no órdenes.** Cargar un pack es una orden, así que es un método. Que el
pack cambió es un hecho, así que sale como evento `pack.changed` cuando el
nuevo ya está en pie — y ahí es donde los reflejos del pack nuevo pueden
reaccionar.

Tres reglas que hacen que esto no muerda:

1. **Se difiere hasta que terminan todos los handlers de Berry de ese evento,
   no solo el que lo pide.** Los del firmware que se suscribieron después lo
   reciben ya con las tablas nuevas. Si no se difiriera,
   los demás handlers del mismo evento seguirían corriendo contra las tablas
   del pack nuevo. Los eventos que ya estaban en cola los recibe el pack
   nuevo: también llevan hechos del hardware y respuestas del cerebro, y el
   bus no sabe de cuál de los dos eran.
2. **Fallo = no pasa nada.** Si el pack no existe o está malformado, se queda el
   actual y sale `pack.failed`. Es «nunca un ladrillo»: un cartucho mal
   grabado no puede dejar el bicho tieso.
3. **Guarda contra el bucle.** El pack A carga el B, cuyo reflejo de arranque
   carga el A. Es un error que un autor bien intencionado escribe sin querer, y
   desde fuera se ve como un cuelgue. Un cambio por dispatch, y ninguno en los
   3 s que siguen al anterior. Tampoco vale mientras `main.be` se carga: solo
   dentro de un handler.

**Si el pack nuevo reinicia la placa** en los 10 s que siguen al cambio, el
siguiente arranque vuelve al que había antes, con sus reflejos, y sale
`pack.failed`. Vale también para los que se eligen desde la web. Hasta que
alguien elija un pack en «Personalidad», donde ese sale marcado, o se reinicie
otra vez, `buddy.pack_load()` no carga ninguno: dos packs malos se turnarían
para reiniciar la placa sin parar. Si lo que reinicia la
placa son unos reflejos que se acaban de subir, el pack se queda y arranca sin
ellos, para poder corregirlos.

Por qué hace falta diferir, y no es estilo: `dispatch()` ejecuta el handler
**dentro** de la VM, así que recargar el pack desde el reflejo sería liberar el
intérprete que está corriendo.

Ejemplo — el flujo central completo del explicador de juegos de mesa:

```berry
buddy.on("nfc.tag", def (ev)
  # ev es un MAPA: ev['payload'], no ev.payload.
  var t = ev['payload']
  if !t || size(t) < 6 || t[0..4] != "game:" return end
  var game = t[5..]
  var meta = buddy.asset.json(f"media/games/{game}/meta.json")
  if meta == nil
    buddy.face.play("confused")
    buddy.say("Hmm, I don't know that one yet!")
    return
  end
  buddy.face.play("storyteller")
  buddy.screen.show(f"media/games/{game}/cover.png")
  buddy.sound.play(f"media/games/{game}/narration_{buddy.lang}.mp3", def ()
    buddy.face.play("idle_happy")
    buddy.hint("Ask me anything about " + meta["title"])
  end)
end)
```



### Reflejos hechos con bloques

El editor web también escribe `main.be` con bloques. Los bloques solo generan
Berry: el buddy no sabe que existen, y un `main.be` escrito a mano no se puede
abrir con ellos. El programa viaja en la última línea del archivo, como un
comentario:

```
# blocks:<versión>:<huella>:<programa>
```

- **versión**: hoy `1`. Una página que no la conoce muestra el código, conserva
  la línea y no abre los bloques.
- **huella**: FNV-1a de 32 bits, en 8 dígitos hexadecimales, de todo lo que hay
  antes de la línea, con su último salto. Se calcula sobre las unidades UTF-16
  del texto, no sobre sus bytes. Si no coincide, alguien editó el código a mano
  y la línea se ignora.
- **programa**: el JSON que guarda Blockly, sin los `id` de los bloques.

La huella no prueba de dónde viene un archivo: cualquiera puede calcularla. Por
eso la página solo muestra los bloques si al generar de nuevo sale exactamente
el código que los acompaña. Si no, enseña el código.

Los tipos, campos y entradas de los bloques son parte del formato: cambiar uno
rompe los programas guardados. `firmware/host_test/test_blocks.mjs` lo vigila.

La línea pesa unas tres veces lo que el código que describe, y cuenta para los
32 KB de `main.be`: caben unos 250 bloques.

## Responsabilidades del framework (C++)

- **Resolvedor de assets**: búsqueda superpuesta (flash → SD), acotada al
pack, sin escapes de ruta (`..` rechazado).
- **Audio**: `sound.play` publica una acción al bus; la tarea de audio
(core 1) abre el archivo, decodifica (WAV/MP3 vía helix) y streamea a I2S
en trozos de ~8 KB bajo el mutex del bus SPI compartido (los flushes de
pantalla se intercalan). Emite `sound.done` / `sound.error`. Falta que
mueva la boca, como ya hace el TTS en vivo con el volumen de cada trozo
(`face_voice_level()`).
- **Imágenes**: `screen.show` decodifica PNG al canvas; las imágenes grandes
se encajan con bandas negras en el canvas lógico de 240×240.
- **Higiene de SD**: montada solo-lectura en operación normal; se remonta rw
solo durante subidas desde la web. La ausencia de tarjeta es un evento
(`storage.sd.gone`), no un crash.



## Mapeo NFC: toda la gramática vive en el pack

**Decidido en la sesión 1 (#24): el firmware no define ninguna gramática.** No
hay verbos reservados, ni prefijos con significado, ni lista de usos
permitidos. El firmware entrega tres hechos y se aparta:

| evento | qué trae |
|---|---|
| `nfc.tag` | el UID, siempre |
| `nfc.text` | el texto NDEF, tal cual, **solo si** la etiqueta lleva alguno |
| `nfc.gone` | la etiqueta salió del campo |

Qué significa `game:catan` o `pack:pirata` lo decide un reflejo del pack. Si la
gramática viviera en C++, cada verbo nuevo pediría reflashear — justo lo
contrario del compromiso «el comportamiento es datos».

Cuatro usos que el punto de partida contemplaba, y que ahora son simplemente
cosas que un pack *puede* hacer, no una lista cerrada: identidad por UID, una
frase que el buddy dice, cambiar de pack, y un estado sostenido mientras la
etiqueta esté encima.

Tres cosas que hay que saber al escribir esos reflejos:

- **`nfc.tag` llega antes que `nfc.text`** en la misma presentación. Si
  necesitas identidad *y* contenido, guarda el UID al recibir el primero.
- **Una etiqueta en blanco solo emite `nfc.tag`.** La ausencia de `nfc.text` es
  la señal; no hay caso especial de cadena vacía.
- **Dejarla puesta no repite eventos** — uno al llegar, `nfc.gone` al irse. Eso
  convierte «dejar la etiqueta encima» en un gesto sostenido, no en un
  interruptor. Y un gesto sostenido **no sobrevive a un cambio de pack**: el
  `nfc.gone` le llegaría al pack nuevo, que nunca vio la llegada.

Reglas de seguridad (reiteradas del doc de hardware): una etiqueta **nunca
autentica** y su texto **nunca va crudo al Brain**. Que la gramática sea del
pack no cambia esto — son límites del firmware, no del vocabulario.

## Validación y autoría

- **El validador** dice qué está mal en un pack antes de usarlo: campos que no
existen, números fuera de rango, caras sin frases, luces, momentos o reflejos que
nombran algo que el pack no tiene, y archivos que el buddy no usa. La página
«Personalidad» lo pasa al subir un `.zip`, y a cualquier pack con el botón
**Revisar**. En una terminal, desde un clon del repositorio y con Node 22:

  ```bash
  node tools/validar-pack.mjs mi-gata/ otro.zip
  ```

  Un **error** es algo por lo que el buddy rechaza el pack o pierde una parte
entera: con uno, la página no lo sube y la terminal sale con 1. Un **aviso** no
impide usarlo. Si `main.be` está bien escrito lo dice el buddy, al elegir el pack.
CI lo pasa a todo `packs/`. Cuando existan `asset.*` y `sound.play`, le toca
comprobar que cada archivo que nombran esté en el pack.
- **Flujo de autoría de narraciones** (packs de contenido): escribir/editar
el guion → una llamada TTS por archivo al crear (voz buena, revisada por
humanos) → soltar en `media/`. La web puede poner cara a esto ("generar
narración de este texto") para que el dueño del café nunca toque una
terminal.



### La regla del banco

**Toda expresión necesita su `lines/<expresión>.txt`**, use modelo o no. El
firmware avisa en el arranque de cada una que falte, y el validador también. El nombre del archivo va sin
acentos: ver «Nombres de archivo con acentos».

## Preguntas abiertas para la spec

- Formato de sprites: PNG (coste de decodificación) vs RGB565 pre-convertido
(coste de tooling).
- Esquema de definición de animaciones (`*.anim.json`) — paramétrico (estilo
m5stack-avatar) vs sprite-sheet, o ambos.
- Semántica del cambio de pack: hoy se pierden las variables de los reflejos y
la cara vuelve a `neutral`; los ajustes del buddy se quedan. Falta decidir qué
pasa con lo que aún no existe, como el volumen. El idioma en que le hablan ya cambia con el pack.
- Formato de las animaciones de entrada/salida: GIF es la recomendación, sin
medir. Pendiente del spike de decodificación en el S3.
- Multi-pack: una personalidad activa + "packs de contenido" pasivos, ¿o
estrictamente un pack a la vez? (El buddy del café sugiere que la división
personalidad + contenido puede valer la pena.)
