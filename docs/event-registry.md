# Registro de eventos — el contrato del bus

Cada evento que existe, qué lleva, quién lo emite y de quién es el nombre —
y, en una tabla aparte, los que **todavía no existen pero ya están
diseñados**, para que nadie construya contra un nombre creyendo que es real.

Esto es el **contrato entre equipos**. Es la razón de que los tracks puedan ir
en paralelo: el equipo de voz puede construir sobre `voice.*` mientras
firmware sigue con la API de configuración, siempre que ambos lados acuerden
los nombres. Mantén este archivo al día — un registro equivocado es peor que
ninguno.

Dueño: **firmware y arquitectura** (el contrato). Cada equipo es dueño de los
eventos dentro de su espacio de nombres — ver [Espacios](#espacios-de-nombres).

Vista interactiva de este archivo — con buscador y los archivos que
publican y escuchan cada evento: [event-registry.html](event-registry.html).

## Cómo funciona el bus

- `bus().publish(name, payload)` encola; la entrega ocurre en `pump()`,
  ejecutado por la tarea del bus. **Los handlers por tanto nunca corren en
  paralelo** y no necesitan locks propios.
- `bus().call(fn, espera)` ejecuta `fn` en la tarea del bus, entre dos tandas de
  eventos, y espera a que termine. Es para órdenes que necesitan respuesta, como
  guardar un cambio del pack desde la web. Solo en C++, y nunca desde un handler,
  que se esperaría a sí mismo.
- **La capa de reflejos se suscribe a `*`** y pasa todo a la VM de Berry salvo
  `system.reload`. Por eso un pack puede reaccionar a cualquier evento de esta
  página sin tocar el firmware — es la forma más concreta que tiene «el
  comportamiento es datos». Y por eso las columnas de suscriptores de abajo
  están incompletas por diseño: cuentan el firmware, no los packs.
- Lo que un reflejo **no** puede publicar: `system.*`, `config.*`, `boot.*`,
  `pack.*`, `timer.*`, `voice.*`, `touch.hold` y `touch.down`. Son de firmware, salvo `touch.hold`, que
  cierra el portal, y `touch.down`, que da por visto el recordatorio de la pantalla. La regla la aplica el código.
- `bus().subscribe(pattern, fn)` donde `pattern` es un nombre exacto, un
  comodín de prefijo (`touch.*`) o `*` para todo.
- `Event` es `{ std::string name; std::string payload; }` —
  [bus.h](../firmware/components/bus/include/bus.h). Un string. Los datos
  grandes nunca viajan en el bus; pasa una ruta o un id.
- Los reflejos Berry ven los mismos eventos vía `buddy.on(pattern, fn)`, con
  `ev['name']` y `ev['payload']`.

## Convenciones

1. **`espacio.cosa`**, minúsculas, separado por puntos. El espacio es el
   subsistema dueño, no el destinatario.
2. **Para entradas, nombra hechos, no órdenes.** `touch.pet` es algo que
   pasó. Las salidas pueden ser imperativas (`face.emotion`, `led.mood`)
   porque son peticiones a un subsistema.
3. **El payload es un string, sin esquema.** Texto plano donde se pueda; JSON
   solo donde la estructura sea inevitable (hoy: `brain.reply`). Qué lleva cada
   uno lo dice su fila. Ver [Por qué no hay esquema](#por-qué-el-payload-no-tiene-esquema).
4. **Nunca bloquees en un handler.** El pump es monohilo; un handler lento
   atasca a todos los demás suscriptores.
5. **Aditivo por defecto.** Añadir un evento es barato; renombrarlo rompe
   todos los packs que existan. Elige el nombre como si no pudieras
   cambiarlo.

### Por qué el payload no tiene esquema

Decidido el 2026-12-26 ([#6](https://github.com/HackLab-Oriente/desktop-buddy/issues/6)),
con tres payloads que llevan más de un dato: `brain.reply` (JSON),
`config.changed` (`"device,brain"`) y `face.look` (`"40,-80"`). El bus se queda
con un string, porque ningún error que hayamos tenido lo habría evitado un
esquema. Las reglas:

- **Un dato, texto plano.** Varios datos cortos, separados por coma y siempre en
  el mismo orden. JSON solo si ya viene así de fuera, como la respuesta del modelo.
  Antes de sumar un segundo dato a un evento, consúltalo con su dueño.
- **Quien publica, valida.** Quien escucha comprueba igual lo que use: un reflejo
  puede publicar casi cualquier evento.
- **Todo lo que pasa por el bus lo lee cualquier pack.** No hay eventos marcados
  como privados: lo que un pack no debe ver no se publica. Se publica que cambió
  (`config.changed` lleva nombres de sección) y quien puede saber el valor lo pide
  con una llamada, como `config_get()` o `access_pin()`.

Se vuelve a mirar si algo de fuera del firmware consume eventos, como una página
web que los reciba en vivo, o si un evento necesita datos dentro de otros datos.

## Eventos actuales

### Senses — cosas que pasaron

| evento | payload | lo emite | cuándo |
|---|---|---|---|
| `touch.down` | `"pad0"` | [touch_sense.cpp](../firmware/components/senses/touch_sense.cpp) | el dedo hace contacto |
| `touch.poke` | `"pad0"` | touch_sense | soltado en **< 400 ms** |
| `touch.pet` | `"pad0"` | touch_sense | soltado en **≥ 400 ms**, sin tope: también después de un `touch.hold` |
| `touch.hold` | `"pad0"` | touch_sense | el dedo lleva **10 s** puesto y sigue ahí. Una vez por contacto, y al soltar llega `touch.pet`. Con el portal abierto, lo cierra; por eso un reflejo puede escucharlo pero no publicarlo |
| `nfc.tag` | UID hex, 8 o 14 dígitos | rc522 | tarjeta presentada. **Distingue tarjetas, no autentica a nadie**: un UID se clona con cualquier móvil |
| `nfc.text` | texto NDEF decodificado (máx. 128) | rc522 | **solo si** la tarjeta lleva contenido legible y en UTF-8; una etiqueta en UTF-16 cuenta como sin contenido |
| `nfc.gone` | — | rc522 | la tarjeta salió del campo |
| `time.synced` | — | net | reloj puesto en hora por primera vez. Una vez por arranque, y puede llegar mucho después de `boot.ready` si el WiFi tarda |
| `timer.done` | cuánto duraba, en segundos (`"600"`) | timers | terminó una cuenta atrás. Se piden hablándole al buddy, de viva voz o desde la terminal web. El firmware ya lo dice, también en voz alta si la tiene, con la frase del pack si trae una ([`phrases`](pack-format.md#las-frases-del-firmware)), y la deja en la pantalla hasta que alguien toque el buddy o le hable, un minuto como máximo. Un reflejo puede sumar algo, no hace falta que avise |
| `timer.reminder` | — | reminders | llegó la hora de uno o varios recordatorios del dueño, o el buddy volvió después de esa hora. **No dice cuáles ni qué dicen.** El firmware ya los dice, con la frase del pack si trae una, y cada uno se queda en la pantalla, y guardado, hasta que alguien toque el buddy o le hable |
| `timer.idle` | — | timers | cinco minutos sin nadie: ni un toque, ni una tarjeta, ni nadie que le hable, ni una pregunta del dueño |
| `timer.active` | — | timers | volvió alguien. **Va en pareja con `timer.idle`** y sale una sola vez por cada uno |

Tres garantías de los eventos `nfc.*` que conviene tener por escrito, porque no
se pueden adivinar leyendo el código:

1. **`nfc.tag` siempre llega antes que `nfc.text`** en la misma presentación.
   Un reflejo que necesite el UID *y* el contenido guarda el primero al
   recibir `nfc.tag` y lo usa cuando llega el texto.
2. **Una tarjeta en blanco solo emite `nfc.tag`.** La ausencia de `nfc.text` es
   la señal; no hay caso especial de cadena vacía.
3. **Mantener la tarjeta puesta no repite eventos.** Se emite al llegar y
   `nfc.gone` al irse (con histéresis de ~600 ms, porque una lectura fallida
   suelta es ruido de RF, no una retirada). Eso convierte «dejar la tarjeta
   encima» en un gesto sostenido, no en un interruptor.

**El firmware no interpreta el contenido.** `nfc.text` lleva el string tal cual;
qué significa `mood:happy` lo decide un reflejo Berry del pack, no C++. Si la
gramática viviera en el firmware, cada verbo nuevo pediría reflashear — justo
lo contrario del compromiso «el comportamiento es datos». La gramática de
cartuchos la define el equipo de personalidad.

### Brain — el viaje de pensar

| evento | payload | lo emite | cuándo |
|---|---|---|---|
| `brain.ask` | texto del prompt | reflejos | algo quiere una respuesta. Se encola con hueco para 4; más allá se descarta con `brain.error "busy"` |
| `brain.owner` | — | brain | el dueño preguntó algo en persona, desde la web o por voz. **No dice qué**, y no hay que contestarle: la pregunta ya va en camino. Las suyas son las únicas que pueden hacer algo, como poner un temporizador; un `brain.ask` solo consigue palabras |
| `brain.thinking` | — | brain | empezó a procesar un `brain.ask` o una pregunta del dueño. **Intención, no mood**: el brain ya no publica `led.mood "thinking"`; el pack decide con qué mood se ve pensar (ver abajo) |
| `brain.reasoned` | — | brain | la respuesta trae la marca de que el modelo **razonó de verdad**. `brain.thinking` sale siempre al empezar; este, solo cuando el modelo decide razonar. Llega **con** la respuesta, no durante la espera: antes de `brain.reply`, o antes de `brain.idle` y `brain.error` si no hubo palabras. Que no salga no prueba que no razonó. Nadie lo escucha todavía |
| `brain.reply` | JSON `{"emotion": "...", "utterance": "..."}` | brain | el modelo contestó. `emotion` debería ser una de las expresiones del pack, pero puede llegar con otras mayúsculas o no servir: el nombre ya validado es el de `face.emotion`. Va primero para que al transmitir en streaming la cara la reciba antes que las palabras. A una pregunta del dueño sobre su casa, `utterance` puede ser lo que contestó [Home Assistant](config-api.md#home-assistant). Si el texto no trae nada que expresar, después llega `brain.error "bad_reply"` |
| `brain.error` | `offline` \| `no_key` \| `auth` \| `rate_limit` \| `timeout` \| `bad_reply` \| `busy` | brain, main | la pregunta no produjo respuesta. **Siempre se publica**: sin clave, sin red o con la cola llena, un `brain.ask` produce esto y no silencio |
| `brain.idle` | — | brain, main | terminó de pensar y **ninguna expresión fijó el mood**: una respuesta sin emoción usable, o un error. Una respuesta con emoción trae su propio mood vía `face.emotion` y no emite esto |

El cerebro recuerda hasta 6 preguntas del dueño con su respuesta, menos si son
largas, y las manda con la siguiente. Lo que pregunta un reflejo con `brain.ask` va
solo: ni se recuerda ni lleva lo que se habló. Así el texto de una tarjeta no llega a
una pregunta que puede hacer algo, y un pack no puede pedir con `brain.ask`
que le repitan la conversación. Olvida con `timer.idle`, con `pack.changed`, si cambia el carácter o la
clave de API, al olvidar una nota sobre su dueño o cambiarla desde la web, y al reiniciar. Hasta entonces, quien esté delante, o en la web si no
tiene protección, puede preguntarle de qué hablaron. Una pregunta que falló no se
recuerda, y una placa sin PSRAM no recuerda ninguna. Los números están en
[brain_talk.h](../firmware/components/brain/brain_talk.h).

`brain.reply` se parsea centralmente en [main.cpp](../firmware/main/main.cpp)
y se reparte en `face.emotion` + `speech.say`; los packs normalmente reaccionan
a esos dos, no a la respuesta cruda.

El mood de pensar es **decisión del pack**: el brain emite `brain.thinking` /
`brain.idle` (intención), y los reflejos los mapean a un mood concreto
(`packs/zero` lo hace en `reflexes/main.be`). El firmware solo trae un mapeo por
defecto (`thinking` / `calm`) cuando la placa arranca **sin reflejos**. Así un
pack que reemplaza la tabla de moods no convierte las señales del brain en
no-ops por no declarar `calm` o `thinking`.

### Voz — escuchar

Solo en un firmware compilado con `BUDDY_VOICE_ENABLED`.

| evento | payload | lo emite | cuándo |
|---|---|---|---|
| `voice.listening` | — | voice | el micro está abierto para alguien: mantiene el botón, dijo «Hey, Buddy» (`BUDDY_WAKE_WORD`), o el buddy acaba de responderle (`voice.follow_up` en los [ajustes](config-api.md)). Sin botón tiene 5 s para empezar a hablar. Tras una respuesta, medio segundo antes suena un tono que sube (`voice.cues`). «Hey, Buddy» puede ser una falsa alarma, por ejemplo de un televisor. Aun así, y también tras una respuesta, cuenta como que hay alguien. El aviso de un temporizador o de un recordatorio se aparta mientras escucha, y solo se va si entendió algo y llega `brain.owner`. Un toque de menos de 100 ms no publica nada |
| `voice.thinking` | — | voice | soltaste el botón, o callaste un segundo si no lo usaste, y empieza la espera. A la vez suenan dos notas cortas. Si se entendió algo, sigue `brain.owner` y desde ahí mandan los `brain.*` |
| `voice.idle` | — | voice | acabó **sin llegar a preguntar**. Detrás va `voice.error`, salvo si el micro se abrió sin botón y nadie habló, si lo que oyó tras una respuesta no tenía palabras, o si alguien pulsó el botón. En esos dos primeros casos, tras una respuesta, después suena un tono que baja (`voice.cues`). Si el micrófono no da sonido tras una respuesta, no se publica ni esto ni `voice.listening`, aunque suenen los dos tonos |
| `voice.error` | `offline` \| `no_key` \| `auth` \| `rate_limit` \| `plan` \| `timeout` \| `bad_reply` \| `unheard` | voice | por qué. `unheard`: todo funcionó y no había palabras. `plan`: no queda crédito, o el plan no incluye lo pedido |

`main` los escucha para poner la cara que el pack tiene para esos momentos y
quitarla al final.

El volumen de la voz no sale por el bus: serían treinta eventos por segundo. Va por
llamada de `voice` a la cara (`VoiceConfig::level`), que mueve con él el anillo de
la pantalla, o lo que tenga el reloj. La voz del buddy va igual: `VoiceConfig::voice_on`
dice cuándo hay una y `VoiceConfig::voice_level` lo fuerte que suena, que es lo que abre la
boca. Las palabras no van con ella: si un `face.say` cae mientras suena otra frase, se lee
a su ritmo y sigue ahí hasta que esa voz acabe.

Si alguien vuelve a pulsar antes de que salga la pregunta, llega otro `voice.listening` y
del turno anterior no se sabe más. Si la pregunta ya iba para el cerebro, su
respuesta llega igual: no se pronuncia si cae mientras le hablan, y sí si cae
después.

**Sin botón nada sale de la placa hasta que alguien habla**, y un turno así
dura 15 s como mucho. Eso, y cuándo termina, lo decide el volumen: la música o un televisor
más bajos que la voz no cuentan, pero si suenan igual de fuerte no los distingue. Tras diez
respuestas seguidas hace falta el botón o «Hey, Buddy». El botón sigue mandando: si se pulsa en medio, es él quien lo termina.
Mientras el buddy habla no oye la palabra, porque el micro y el parlante comparten el puerto,
y mientras entiende lo anterior no le hace caso. Lo que iba a decir espera a que nadie siga.

**Ni la grabación ni lo que se entendió salen por el bus**, que lo oyen todos los
packs. La respuesta sí sale, y un pack puede
pedir que repita lo que oyó. A quien habla se le trata como al dueño, así que puede pedir acciones,
como un temporizador, o que apunte algo para siempre. Con el botón es quien lo tiene en la mano; con «Hey, Buddy» o tras una respuesta puede ser
cualquiera que esté en el cuarto.

**Una frase que no se pudo pronunciar no publica nada**, solo lo dicen el log y la página
de ajustes. Ya está en la pantalla, y un pack contesta a `voice.error` con otra frase, que
fallaría igual, sin fin.

### Expressions — peticiones a subsistemas de salida

| evento | payload | lo consume | notas |
|---|---|---|---|
| `face.emotion` | nombre de expresión, **el que declare el pack** | round_face, led_ring, main | el anillo copia el color de la cara **y adopta el mood que esa expresión declare**, salvo que llegue un `led.mood` explícito después |
| `face.say` | texto | round_face | palabras **en pantalla**: por partes debajo de la cara, o en toda la pantalla si está el reloj o el QR. Duran lo que la voz, o lo que se tarda en leerlas si no hay. Con `voice.answers` en `voice`, las que vienen de `speech.say` solo se escriben si la voz falla. Es lo que publica `buddy.hint()` |
| `face.look` | `"x,y"`, de −100 a 100: `x` hacia la derecha, `y` hacia abajo | round_face | los ojos van ahí durante 1,5 s y vuelven a lo suyo. Lo publican los reflejos, con `buddy.face.look(x, y)` |
| `face.clock` | `"on"`, `"idle"` u `"off"` | round_face | la hora y la fecha en lugar de los ojos, hasta que alguien toque el buddy (si hay un aviso encima, ese toque quita solo el aviso). Con `"on"`, que es el reloj que pidió el dueño, sigue puesto durante una pregunta, con cinco barras que se mueven con la voz en lugar de la fecha mientras escucha y tres puntos mientras piensa, y vuelve después de las palabras. El que sale solo, `"idle"`, se va también con una tarjeta o una pregunta del dueño; una pregunta de un reflejo no lo quita. Un pack puede usarlo: con `"off"` en `timer.idle` se queda la cara, aunque el dueño hubiera pedido el reloj. Con dos temporizadores o más, la hora va en una sola línea, para dejar sitio a sus anillos. Los relojes técnicos (`clock.style` en los [ajustes](config-api.md)) muestran todo eso a su manera. Sin hora o sin zona horaria, sigue la cara |
| `led.mood` | nombre de mood, **abierto: lo define el pack** | led_ring | estilo de animación, no color. Ya **no** es una lista cerrada: un pack declara los suyos sobre primitivas cerradas del firmware (`breathe`, `spin`, `flow`, `pulse`, `solid`, `off`). Un nombre desconocido deja el mood actual y avisa |

### Habla

| evento | payload | lo consume | notas |
|---|---|---|---|
| `speech.say` | texto | main → `face.say`, voice, round_face | **estas palabras exactas salen**, por todos los canales que tenga el buddy: la pantalla y, si tiene voz con una clave puesta, el parlante. El dueño puede dejar solo uno con `voice.answers`, en los [ajustes](config-api.md), y vale también para lo que digan los reflejos. Si llega otra mientras una suena, espera; de las que esperan solo queda la última. Mientras alguien le habla no se pronuncia nada. Con OpenAI las lee un modelo que conversa, al que se le pide que no cambie nada. Es lo que publica `buddy.say()` |
| `speech.line` | nombre de expresión, o vacío para la cara que tenga puesta | main → `speech.say` | sale **una frase del pack** para esa expresión, escrita o recombinada con Markov. Funciona sin internet. Si la expresión no tiene frases usa las de `neutral`, o las que haya, y avisa en el log. Es lo que publica `buddy.line()` |

Por qué separado de `face.say`: son cosas distintas. Lo que el buddy *dice* no
es solo lo que *muestra*, y `face.*` es prefijo de Personalidad, no de Voz — así que sin esta
separación el equipo de voz tendría que suscribirse a un espacio ajeno, o cada
reflejo diría las cosas dos veces.

### Sistema

| evento | payload | lo emite | cuándo |
|---|---|---|---|
| `boot.status` | texto corto de estado | main | cada paso del arranque; mueve la línea del splash |
| `boot.ready` | — | main | arranque terminado; la cara sale del splash con glitch |
| `system.reload` | — | berry_host | hay un script subido por probar. Solo despierta a la tarea del bus: para reemplazar los reflejos se llama a `reflexes_replace()`, que contesta si cargaron |
| `config.changed` | secciones, separadas por coma (`"device,brain"`) | config | se guardaron ajustes y esas secciones cambiaron de verdad. **Nunca lleva valores**: los packs están suscritos al bus. `wifi` nunca aparece, porque cambiar la red reinicia |
| `config.setup` | SSID del AP (`"buddy-a3f2"`) | net | se abrió el portal, al arrancar o después; la cara enseña el QR. Cuándo se abre: [config-api.md](config-api.md). **Nunca lleva la clave del AP**: los packs están suscritos al bus, así que la cara se la pide a `net` con `wifi_portal_password()` |
| `config.closed` | — | net | el portal se cerró, con `touch.hold` o por tiempo, y el AP ya está apagado; la cara quita el QR. Al guardar una red desde el portal no suele salir, porque el buddy se reinicia; sí sale si alguien lo cierra antes |
| `pack.changed` | id del pack nuevo | pack | el pack terminó de cargarse: cara, luces, frases, carácter y reflejos. Antes sale `face.emotion` con `neutral`. **Es un hecho, no una orden**: el cambio se pide con `buddy.pack_load()`, un método, para que ningún reflejo pueda escuchar la orden y republicarla en bucle. No sale al editar el pack activo |
| `pack.failed` | id que se pidió | main | un `buddy.pack_load()` no se pudo cumplir, o el pack recién elegido reinició la placa y volvió el anterior (sale después de `boot.ready`). En el primer caso: el pack no existe, está mal escrito, sus reflejos no cargan o falló la memoria. Sigue el que estaba, y el log dice por qué. **No sale** si se pide en los 3 s que siguen a otro cambio, a propósito: un reflejo que lo escuchara y volviera a pedir no pararía nunca. Tampoco si el pack ya está en uso |

## Eventos propuestos

**Nada de esta tabla existe en código.** Están aquí porque ya estaban
escritos en otros documentos, y un evento prometido en un doc y ausente del
registro le cuesta una tarde a quien se lo cree. Al menos ahora están todos
en el mismo sitio, con dueño y con el estado dicho en voz alta.

Tres reglas para esta sección:

- **Un nombre de aquí no es un compromiso.** Puede cambiar o desaparecer
  mientras siga en esta tabla. Los nombres solo son para siempre cuando
  cruzan a «Eventos actuales».
- **Se sube a «Eventos actuales» en el mismo PR que lo implementa**, nunca
  antes. Ese PR es el que fija el nombre.
- Si algo lleva aquí mucho tiempo, la pregunta correcta no es «¿cuándo se
  implementa?» sino «¿esto lo sigue queriendo alguien?».

| evento | payload propuesto | dueño | especificado en | para qué |
|---|---|---|---|---|
| `sound.done` | ruta del sonido | Voz | [pack-format.md](pack-format.md) | terminó de sonar un `buddy.sound.play` |
| `sound.error` | razón | Voz | [pack-format.md](pack-format.md) | no se pudo reproducir |
| `storage.sd.gone` | — | Firmware | [pack-format.md](pack-format.md) | se quitó la tarjeta SD y los assets de `media/` dejan de resolver. Un evento, no un crash |
| `webhook.*` | — | Firmware | [architecture.md](architecture.md) | **solo hub, v2+.** No es un evento del buddy; se lista para que nadie lo confunda con uno |

## Espacios de nombres

Un equipo es dueño de los nombres bajo su prefijo. **Añadir un evento en tu
propio espacio no pide permiso** — un PR que cambia el código *y este archivo*
a la vez. Cambiar o quitar un evento del espacio de otro equipo necesita al
responsable de ese equipo.

| prefijo | dueño | estado |
|---|---|---|
| `touch.*`, `nfc.*`, `sense.*` | Electrónica | `touch.*` y `nfc.*` vivos; ningún `sense.*` propuesto |
| `voice.*`, `sound.*` | Voz | `voice.*` vivos; `sound.*` solo propuestos |
| `pack.*` | Firmware | vivos: `pack.changed` y `pack.failed` |
| `face.*`, `led.*` | Personalidad + Firmware | vivos |
| `speech.*` | Firmware | `speech.say` y `speech.line` vivos |
| `config.*` | Web UI | vivos: `config.changed`, `config.setup` y `config.closed`. Contrato en [config-api.md](config-api.md) |
| `time.*` | Firmware | `time.synced` vivo. Lo publica `net`, que es donde vive el SNTP |
| `brain.*`, `boot.*`, `system.*`, `timer.*`, `storage.*` | Firmware y arquitectura | `brain.*`, `boot.*`, `system.*` y `timer.*` vivos; `storage.*` solo propuesto. Un reflejo escucha `timer.*` pero no lo publica |

Por qué esta división: si firmware tiene que nombrar cada evento, los demás
tracks se bloquean esperando a una persona. Si cada uno inventa libremente,
la misma idea aparece tres veces con tres nombres. La propiedad por espacios
da autonomía dentro de un límite, que es la única versión que sobrevive a
cuatro tracks en paralelo.

## Agujeros conocidos

Inconsistencias reales, listadas para que nadie las redescubra.

*Los eventos prometidos en un doc y ausentes del código ya no son un agujero
suelto: viven arriba, en [Eventos propuestos](#eventos-propuestos), con dueño
y estado.*

1. ~~**El vocabulario de emociones está duplicado.**~~ **Cerrado** (#19,
   sesión 1). Ya no hay dos listas cerradas: el pack declara sus expresiones y
   sus moods, y el firmware solo aporta las primitivas de animación. Un
   `led.mood` desconocido deja el mood actual en vez de fallar.
2. ~~**`brain.error` no tiene suscriptor.**~~ **Cerrado.** Lo escuchan los
   reflejos del pack semilla, así que la garantía sobrevive. Y ahora se publica
   en todas las rutas, incluidas las dos que antes retornaban en silencio.

3. **`time.synced` no tiene suscriptor**, a propósito. Quien necesita la hora la
   pide con `clock_local()`, que dice si todavía no se sabe: un evento se puede
   perder.
4. **De `config.changed` no depende nada.** El cerebro pide la configuración en cada
   pregunta, a propósito: un evento se puede perder con la cola llena. Solo lo escucha
   `voice`, para hacer sonar una vez los tonos de `voice.cues` cuando cambian.

## Añadir un evento — checklist

1. ¿Es un **hecho** (un sense) o una **petición** (una salida)? Eso elige el
   espacio de nombres.
2. ¿El espacio es tuyo? Si no, habla antes con su responsable.
3. Añade la fila a **«Eventos actuales»** en el mismo PR que el código. Si
   aún lo estás diseñando y no hay código, la fila va a **«Eventos
   propuestos»** — un evento no cruza de una tabla a la otra sin
   implementación.
4. Payload: el string más pequeño que funcione. Una ruta o un id, nunca
   bytes.
5. Si un pack debería reaccionar a él, dilo también en
   [pack-format.md](pack-format.md) — los packs son API pública.
