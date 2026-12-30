# API de configuración

> **Existen el [portal SoftAP](#portal-softap), `GET /config`, `POST /config` y
> la página `/settings`**, con `device.name`, `wifi`, `brain`, `voice`, `auth`, `clock` y `home`. `pack.active` se puede leer, pero no cambiar con `POST /config`. El
> firmware rechaza los campos que todavía no conoce. El pack se lee y se cambia
> aparte, con [`/pack`](#leer-y-cambiar-el-pack).
>
> Relacionado: [#5](https://github.com/HackLab-Oriente/desktop-buddy/issues/5)
> (núcleo), [#11](https://github.com/HackLab-Oriente/desktop-buddy/issues/11)
> (pantalla de ajustes), [#26](https://github.com/HackLab-Oriente/desktop-buddy/issues/26)
> (adaptadores de voz).

## Qué hay hoy

1. **Lo que se compila es solo el valor de fábrica.** `BUDDY_ANTHROPIC_API_KEY`, `BUDDY_OPENAI_API_KEY`,
   `BUDDY_WIFI_SSID` y `BUDDY_WIFI_PASS` siguen en `Kconfig.projbuild`, y lo que
   el dueño guarda manda sobre ellos. Una clave compilada se puede leer en el
   binario: mejor dejarla vacía y ponerla en la página.
2. **La partición NVS tiene 24 KB**, en `0x9000`. La red la guarda el driver de
   WiFi en su propio namespace; lo demás va en el nuestro, `buddy`.
3. **Para cambiar algo desde la web hace falta un PIN**, el que sale en la
   pantalla. El dueño puede pasar a una contraseña o quitar la protección. Leer
   no pide nada: cualquiera en tu WiFi ve los reflejos y los ajustes, sin los
   secretos. Las páginas solo se abren por la IP o por un nombre `.local`. Ver
   [Autenticación](#autenticación-decidido-en-la-sesión-1).
4. **La página va por HTTP, sin cifrar.** Quien pueda escuchar tu red ve la clave
   de API y las contraseñas mientras las escribes, y puede copiar la sesión de tu
   navegador. El PIN y la contraseña frenan a quien está en tu red, no a quien la
   escucha. Hazlo en una red de confianza, no en la de un taller.

### Leer y cambiar los ajustes

`GET /config` devuelve el esquema de abajo, sin secretos. `POST /config` recibe
solo lo que cambia, con `content-type: application/json` y 1024 bytes como
máximo:

| respuesta | qué significa |
|---|---|
| 200 `saved` | guardado y ya en uso |
| 200 `restarting` | cambia la red: el buddy se reinicia para conectarse. Se responde antes de guardarla, porque la respuesta viaja por la red que se va a cortar; si no se pudo guardar, vuelve con la anterior |
| 422 y un nombre de campo, como `wifi.psk` | ese campo está mal y no se guardó nada. Nunca repite el valor |
| 401 `pin` o `password` | falta entrar, y con qué. Ver [cómo se entra](#cómo-se-entra) |
| 500 `not saved` | falló la memoria. Puede haberse guardado una parte |

Un campo vacío en `device.name`, `brain.model`, `brain.api_key`, `voice`, `auth`, `clock` o `home` vuelve
al valor de fábrica. La excepción: en modo `password` no se puede borrar solo la
contraseña. En `wifi` van siempre `ssid` y `psk`; vacía significa red abierta.

### Leer y cambiar el pack

La página `/personality` cambia el carácter, las frases, las caras y sus luces. No pasan por `/config`
porque son del pack, no de este buddy: ver el límite, abajo.

| petición | qué hace |
|---|---|
| `GET /pack` | el pack activo: `id`, `manifest` (`pack.json`) y `expressions` (el mapa de expresiones), los dos como texto, y `lines`, con las frases de cada expresión. `?id=zero` da el que vino con el firmware |
| `POST /pack` | un cambio: `{"system_prompt": "…"}`, `{"voice": {"elevenlabs": "…"}}` (lo que no se nombra queda igual, y un texto vacío vuelve a la voz de Ajustes), o `{"expression": "happy", "lines": "Una.\nDos.", "use_markov": true}`, donde `lines` y `use_markov` pueden ir por separado. Las frases reemplazan a las que había. `face` y `lights` cambian la cara entera y le dan luces propias, con [los campos del pack](pack-format.md#los-campos-de-una-cara). Un nombre que no existe crea la cara. `{"expression": "x", "remove": true}` la borra |
| `GET /packs` | los packs guardados: `{"active": "zero", "failed": "", "packs": [{"id": "zero", "name": "Desktop Buddy"}]}`. `failed` es el que reinició la placa al elegirlo, si el buddy volvió por eso al anterior |
| `POST /packs` | una orden: `{"use": id}` lo activa, `{"copy": id, "name": "Mi gato"}` crea otro igual sin activarlo, `{"rename": id, "name": "…"}` cambia solo el nombre visible y `{"remove": id}` lo borra |
| `GET /packs/file?id=…` | el pack entero en un solo cuerpo: por cada archivo, su ruta, un salto de línea, su tamaño, otro salto y sus bytes. Es el formato de [pack_image.py](../firmware/components/pack/pack_image.py). El `.zip` lo hace y lo abre la página |
| `POST /packs/file` | sube un pack en ese formato, hasta 256 KB y 80 archivos. Queda en la lista **sin activar**: sus reflejos son código y no corren hasta que alguien lo elige, o hasta que lo pide un reflejo del pack activo con `buddy.pack_load()` |
| `POST /pack/try` | `{"expression": "happy", "text": "Hola."}` enseña esa cara con esa frase. Con `face` y `lights` la enseña como quedaría, hasta que cambie de cara o se guarde algo. `text` es opcional. No guarda nada |

Todos los `POST` piden `content-type: application/json`, también el que sube un
pack, y responden 401 como `/config`. Además:

| respuesta | qué significa |
|---|---|
| 200 y un id, o `shown` | guardado, también con `POST /reflex`, y el id del pack en que quedó; o mostrado |
| 409 `pack` | `POST /pack` y `POST /reflex` aceptan `?pack=id`, el pack que la página está editando. Si el buddy ya usa otro, no cambia nada |
| 422 y un nombre | qué está mal: `system_prompt`, `expression` (no existe, o es `neutral` y no se puede borrar), `voice` (no es una voz: letras sin tildes, números, `-` y `_`, hasta 64, y nunca una clave de API), `expression.name` (el nombre no sirve), `expression.many` (ya hay 64), `lights` (ya hay 64), `lines` (no es texto), `lines.long` (una frase pasa de 120 bytes), `lines.size` (más de 64 KB en una expresión), `lines.total` (no caben todas en memoria), `lines.neutral` (no puede quedar vacía), `text` o `json`. De los packs: `pack` (no existe), `name`, `pack.many` (ya hay 32), `pack.full` (no queda espacio), `pack.newer` (pide un `api_level` que este firmware no tiene), `pack.active` (en uso, no se borra), `pack.zero` (el original no se toca), `pack.broken` (un archivo mal escrito), `pack.reflexes` y en la línea siguiente el error de Berry, `file`, `file.size` o `file.names`. No cambió nada |
| 503 `busy` | el buddy no llegó a atenderlo. No cambió nada |
| 500 `not saved` | falló la memoria, o un archivo del pack pasaría de 64 KB. Puede haber quedado creada la copia de `zero` |

`zero` no se modifica: el primer cambio, también el de `POST /reflex`, lo copia a
un pack nuevo (`mi-buddy`) y lo deja activo.

### Hablarle y ver los temporizadores y recordatorios

El comando `/pregunta` de la terminal y la página `/actions` usan estas rutas.

| petición | qué hace |
|---|---|
| `POST /ask` | una pregunta del dueño, tal cual, de 500 bytes como máximo. Responde 202 y un número, o 503 y [la razón](event-registry.md#brain--el-viaje-de-pensar), como `no_key` |
| `GET /ask?id=…` | 202 mientras piensa, 200 y lo que contestó, o 502 y la razón. 404 si ya no la recuerda: guarda las últimas diez |
| `GET /timers` | las cuentas atrás, la que termina antes primero: `[{"id": 3, "total": 600, "left": 372}]`, en segundos |
| `POST /timers` | `{"cancel": 3}` cancela la de ese `id`. 404 si ya no está |
| `POST /home` | una frase para Home Assistant, tal cual, de 200 bytes como máximo y sin pasar por Claude. **Se ejecuta de verdad.** Responde 200 y `{"state": "said", "text": "Lámpara y Sala"}`. `state` es `done` (lo hizo), `said` (contesta), `partly` (`text` nombra lo que no hizo caso), `refused` (no entendió o no pudo), `silent` (no contestó en 10 s, y pudo haberlo hecho), `key` (no acepta la clave), `unsent` (no se envió: hay otra en camino o falta memoria), `strange` (contesta algo que no es Home Assistant) o `unset` (no hay ninguno). 422 `text` si no es una línea de texto |
| `GET /reminders` | los recordatorios, el próximo primero: `[{"id": 2, "at": "2026-12-30 08:00", "text": "Llamar a mamá", "told": false}]`. `at` es la hora del reloj del dueño, sin zona. `told`: ya avisó, y nadie lo ha visto. Pide haber entrado |
| `POST /reminders` | `{"cancel": 2}` cancela el de ese `id`. 404 si ya no está, 500 `not saved` si falló la memoria y sigue puesto |

**Solo estas preguntas, y las que se hacen de viva voz, pueden hacer algo**, aparte de lo que
alguien que ya entró escriba en la página, como en `POST /home`. Claude contesta con palabras y con una
lista de acciones, y el firmware las revisa contra una lista cerrada: hoy, poner o
cancelar un temporizador o un recordatorio, mostrar o quitar el reloj, apuntar u olvidar algo de su
dueño y, si hay uno conectado, mandarle una frase a [Home Assistant](#home-assistant). Lo que un pack pregunta con
`buddy.ask()` va sin esa lista, porque puede llevar el texto de cualquier tarjeta.

También comparten [una conversación](event-registry.md#brain--el-viaje-de-pensar): el
buddy recuerda las últimas, vengan de donde vengan.

El pack no pide acciones, pero **sí puede influir**: su `system_prompt` viaja en la
misma pregunta, y sus reflejos oyen la respuesta en `brain.reply`. Las reglas le
dicen a Claude que solo haga lo que pide el dueño, y eso ayuda, no lo garantiza.
Por eso una acción con consecuencias de verdad, como abrir una puerta, necesita una
confirmación que no pase por el modelo.

Los `POST` piden `content-type: application/json` y, como `GET /ask` y
`GET /reminders`, responden 401 a quien no ha entrado. Los temporizadores no se guardan en flash: un
reinicio los borra. Caben ocho, de un día como máximo.

Los recordatorios sí se guardan, en NVS, en el espacio `reminders`: siguen ahí al reiniciar
o al cambiar de pack, y BOOT 10 s los borra. Caben veinte, de 120 bytes de texto cada uno, y
no se repiten solos.

- **Guardan la hora que marca el reloj, no un instante.** Si el dueño cambia de zona
  horaria, «a las ocho» sigue siendo a las ocho donde esté.
- **Si el buddy estaba apagado a esa hora, avisa al volver**, en cuanto sabe qué hora es, y
  dice que llega tarde. Sin zona horaria no se puede poner ninguno.
- **Se borran cuando alguien los ve**, no al avisar. El texto se queda en la pantalla hasta
  que alguien toque el buddy o le hable, y si antes se reinicia, avisa otra vez.
- **Suenan a cualquier hora.** El horario de silencio, cuando exista, será para los avisos
  que lleguen de fuera, no para lo que el dueño pidió.
- **Si tocan muchos a la vez**, la voz dice los primeros, unos 400 bytes, y la pantalla los
  enseña todos, uno por toque.
- **Viajan a Claude con cada pregunta del dueño**, como las notas, y con ninguna otra. Un
  reflejo solo oye que tocaba alguno, pero sí oye lo que el buddy responde, y ahí Claude
  puede nombrarlos. Y como el carácter de un pack puede influir en esa respuesta, conviene
  mirar la página Acciones después de probar uno ajeno.

### Home Assistant

El dueño pone la dirección y la clave en la página Acciones. Desde ahí Claude puede proponer
la acción `home`, con una frase corta en el idioma de `home.language`. El firmware la manda a
`POST /api/conversation/process`, la
[API de conversación](https://developers.home-assistant.io/docs/intent_conversation_api), y
decide qué dice el buddy:

| Home Assistant responde | el buddy dice |
|---|---|
| `action_done` | la frase de Claude. Si no nombra ningún aparato, lo que conteste Home Assistant |
| `action_done` con algo en `failed` | qué no hizo caso |
| `query_answer` | lo que conteste, hasta 400 bytes |
| `error` | lo que conteste, que suele ser que no entendió |
| nada, o 401 | que no contesta, o que no acepta la clave |

- **Solo toca lo que el dueño le expuso a Assist.** Se usa su asistente propio, no otro que
  haya instalado. No hay órdenes para cámaras.
- **`home.names` es texto del dueño para Claude**, de 400 bytes como máximo: cómo se llaman
  sus cosas y cuál es cuál. Home Assistant no reconoce un nombre aproximado. Se lee sin
  entrar, como los demás ajustes.
- **La clave no se puede limitar**: vale lo mismo que la cuenta que la creó. Conviene una
  cuenta aparte, sin permisos de administrador.
- **La clave va sin cifrar**, así que solo se aceptan direcciones `http` de una red local:
  una IP privada, un nombre de una palabra o uno que termine en `.local`, `.lan`, `.home`,
  `.internal` o `.home.arpa`. No se siguen redirecciones.
- **Cambiar la dirección borra la clave guardada**, para que nadie la reciba en otro sitio.
- **Una orden nunca se manda dos veces.** Si no llega la respuesta, pudo haberse hecho.
- **Puertas, garajes, cerraduras y alarmas**: el firmware no deja pasar lo que Claude
  proponga para ellos, con una lista de palabras
  ([home_guard.h](../firmware/components/actions/home_guard.h)), hasta que haya una
  confirmación tocando al buddy. Se puede escapar uno con otro nombre, como un portón que se
  llame «Entrada». Lo seguro es no exponerlos a Assist, que sí expone los garajes por su
  cuenta. `POST /home` no tiene ese filtro: ahí escribe el dueño.
- **Un pack no puede mandar órdenes por sí mismo.** Su carácter sí puede influir en lo que
  Claude propone, como en las demás acciones, y oye la respuesta en `brain.reply`.
- **Lo que contesta la casa queda en la conversación** y viaja a Claude con las siguientes
  preguntas, para poder decir después «apaga esas». Es texto de fuera donde sí hay
  acciones, a propósito: solo entra cuando el dueño preguntó.
- **Si se lleva el buddy a otra red**, quien tenga allí esa dirección recibe la clave con la
  primera orden. Hay que quitar Home Assistant antes.
- **Sin protección (`auth.mode` en `none`)**, cualquiera en la red puede mandar órdenes.

### Lo que sabe de su dueño

El buddy apunta lo que su dueño le pide recordar, y también los datos sencillos y
duraderos que salen al hablar, diciendo que los apuntó. Si no sabe nada, en la primera
pregunta aprovecha para preguntar el nombre. Después pregunta algo como mucho cada tres
horas, y deja de hacerlo cuando ha usado la mitad del espacio.

La página `/memory` usa estas rutas. Todas piden haber entrado, también para leer.

| petición | qué hace |
|---|---|
| `GET /notes` | las notas: `[{"id": 2, "text": "Tiene dos hijos."}]` |
| `POST /notes` | apunta una. El cuerpo es el texto tal cual, no JSON |
| `POST /notes?id=2` | la cambia por el texto del cuerpo. Con el cuerpo vacío, la borra |
| `POST /notes?id=all` | con el cuerpo vacío, las borra todas |

| respuesta | qué significa |
|---|---|
| 200 `saved` | guardado |
| 404 `id` | esa nota ya no está |
| 422 `text` o `full` | no es una línea de texto de 200 bytes como máximo, o no cabe. Caben 40 notas y 2 KB entre todas |
| 500 `not saved` | falló la memoria. No cambió nada |

Los `POST` piden `content-type: application/json`, como los demás. Cambiar o borrar una
nota empieza una conversación nueva, para que no vuelva a salir de lo recién hablado.

- **Las notas son del buddy, no del pack.** Viven en NVS, en el espacio `notes`: siguen ahí
  al cambiar de pack o al grabar otro firmware, y BOOT 10 s las borra. También se pierden,
  con los ajustes, si el arranque encuentra NVS dañada. Exportar un pack no las lleva. Una
  placa sin PSRAM no tiene notas.
- **Viajan a Claude con cada pregunta del dueño**, y con ninguna otra. Un reflejo, y por
  tanto una tarjeta NFC, no puede leerlas ni escribirlas.
- **Un pack sí puede influir en ellas.** Oye la respuesta, que puede mencionarlas, y su
  carácter viaja en la misma pregunta: podría pedirle a Claude que apunte o borre algo, y eso
  queda aunque después cambies de pack. Si pruebas uno ajeno, mira luego la página Memoria.
- **Lo que se apunta sin pedirlo lo decide Claude.** Las reglas le piden dejar fuera salud,
  dinero, creencias y vidas ajenas, y no guardar nunca claves. Eso ayuda, no lo garantiza:
  por eso se pueden ver y borrar.

## El límite: qué es config y qué es pack

La regla, para no discutirla caso por caso:

> **Si es un secreto, o es sobre la red de *este* buddy, es config. Si es
> sobre *quién es* el buddy, es pack.**

| config (NVS) | pack (LittleFS / SD) |
|---|---|
| WiFi, claves de API, proveedores | prompt de sistema, expresiones |
| qué pack está activo | reflejos Berry, frases, sonidos |
| lo que sabe de su dueño | |
| la voz de respaldo | con qué voz habla |
| nombre del dispositivo | la gramática de las tarjetas NFC |

Este límite se rompe callado: el día que el prompt de sistema acabe en NVS
«porque es más fácil de editar», el pack deja de ser portable y regalar un
buddy configurado deja de funcionar.

## El esquema

Versionado desde el primer día: el campo `schema` no cuesta nada ahora y es
imposible de retrofitear después.

```json
{
  "schema": 1,
  "device": { "name": "buddy-a3f2" },
  "wifi":   { "ssid": "HackLab", "psk": "(solo escritura)" },
  "brain":  {
    "provider": "anthropic",
    "model": "claude-haiku-5-5",
    "api_key": "(solo escritura)"
  },
  "voice": {
    "stt": "elevenlabs",
    "tts": "elevenlabs",
    "follow_up": "question",
    "cues": "console",
    "answers": "both",
    "elevenlabs": { "voice": "(voice ID)", "api_key": "(solo escritura)" },
    "openai":     { "voice": "marin",      "api_key": "(solo escritura)" }
  },
  "pack": { "active": "zero" },
  "clock": { "zone": "America/Bogota", "tz": "<-05>5", "format": "24", "show": "idle", "style": "line" },
  "home": { "address": "http://192.168.1.20:8123", "language": "es", "names": "Luces: Estudio y Cocina", "api_key": "(solo escritura)" },
  "auth": { "mode": "pin", "password": "(solo escritura)" }
}
```

Cuatro decisiones dentro de ese JSON que no son obvias:

**Las claves de voz son por proveedor, y escuchar y hablar se eligen aparte.**
Es justo el punto de [#26](https://github.com/HackLab-Oriente/desktop-buddy/issues/26):
los proveedores son intercambiables, y se puede escuchar con uno y hablar con
otro. Con una clave por uso, cambiar de proveedor mandaría a uno la clave del
otro, y usar el mismo para las dos cosas pediría pegarla dos veces. Los modelos
no se eligen: van con el firmware, que es el que sabe hablar con ellos. `voice`
no sale en `GET /config` si el firmware se compiló sin voz. Cuando la última
frase no se pudo pronunciar trae además `problem`, con las palabras de
`voice.error`, o `no_audio` si no arrancó el micrófono o el parlante. Si el pack
en uso trae su propia voz, sale en `voice.elevenlabs.pack_voice` o en
`voice.openai.pack_voice`, solo de lectura: se cambia con `POST /pack`. `voice.pack_refused` dice que el
proveedor no pudo usarla y que por diez minutos suena la de aquí.

**`voice.follow_up` dice si sigue escuchando después de responder**, sin botón y sin
«Hey, Buddy»: `question` (de fábrica, solo si
espera que le respondas: lo dice Claude, y también cuenta una pregunta al final; el carácter de un pack puede influir en eso), `always` u
`off`. Solo cuenta la respuesta a algo dicho por voz, no lo que diga un reflejo.
`voice.cues` elige cómo suena: algo que sube cuando empieza a escuchar así, y algo que baja
cuando deja de hacerlo porque nadie habló, no había palabras o el micrófono no da sonido. Es `console` (de fábrica), `marimba`, `bubbles` o
`drop`, y suena una vez al cambiarlo. Con `off`, solo se ve en la pantalla.
Las dos notas de cuando terminas de hablar suenan siempre.

**`voice.answers` dice cómo salen sus respuestas, y todo lo que diga un reflejo**: `both` (de fábrica, voz y texto), `voice` (no
escribe lo que dice, salvo que la voz falle) o `text` (no suena, no gasta crédito de voz al
responder, y por eso tampoco sigue escuchando después). Los temporizadores y los
recordatorios siempre suenan y se ven.

**Los proveedores se validan contra una lista, no son texto libre.** Una errata
en `"opanai"` no debe descubrirse como un 401 raro tres capas más abajo; se
rechaza al escribir, con el nombre del campo. Esto es lógica pura
y se prueba en el host, igual que `ndef.h` y `latin1.h`.

**La zona horaria va dos veces, y siempre juntas.** `zone` es el nombre, para
mostrarlo en la página. `tz` es la regla POSIX, lo único que entiende la placa,
que no tiene la lista de zonas. La calcula la página ([zone.js](../firmware/components/webui/www/zone.js))
con el reloj del navegador. Donde ninguna regla sirve, como en Groenlandia o en
Gaza, queda el horario del día en que se guardó. Sin zona, el buddy no
muestra la hora. `format` es `24` o `12`, y `show` dice cuándo sale el reloj:
`idle` (tras cinco minutos sin nadie, y cuando se le pide), `asked` (solo cuando
se le pide) o `never`. `style` es `line` (la hora en una línea) o `stack` (la
hora encima de los minutos). Con dos temporizadores o más se ve siempre en una
línea, para dejar sitio a sus [anillos](pack-format.md#el-borde-de-la-pantalla).
Los otros diez dibujan toda la pantalla: `board` (placa), `scope` (osciloscopio), `terminal`,
`segments` (siete segmentos), `binary`, `gauge` (instrumento), `island` (una isla de
hexágonos), `county` (una comarca que se arma con losetas), `mosaic` (azulejos) y
`outbreak` (un mapa del mundo con un avión). Cada uno tiene sus colores, dibuja a su manera los temporizadores, la escucha y la espera, y no usa los del pack.

**El formato de la API y el de almacenamiento no son el mismo**, y la razón es
concreta: **las claves de NVS no pueden pasar de 15 caracteres.**
`voice.openai.api_key` son 20. Así que el JSON va anidado y el almacenamiento es
plano, con una tabla de traducción:

| ruta JSON | clave NVS | | ruta JSON | clave NVS |
|---|---|---|---|---|
| `schema` | (no se guarda) | | `voice.stt` | `voice.stt` |
| `device.name` | `dev.name` | | `voice.tts` | `voice.tts` |
| `wifi.ssid` | (driver de WiFi) | | `voice.elevenlabs.api_key` | `eleven.key` |
| `wifi.psk` | (driver de WiFi) | | `voice.elevenlabs.voice` | `eleven.voice` |
| `brain.provider` | (solo hay uno) | | `voice.openai.api_key` | `openai.key` |
| `brain.model` | `brain.model` | | `voice.openai.voice` | `openai.voice` |
| `brain.api_key` | `brain.key` | | `pack.active` | `pack.active` |
| `auth.mode` | `auth.mode` | | `auth.password` | `auth.pass` |
| `clock.zone` | `clock.zone` | | `clock.tz` | `clock.tz` |
| `clock.format` | `clock.format` | | `clock.show` | `clock.show` |
| `clock.style` | `clock.style` | | `voice.follow_up` | `voice.follow` |
| `voice.answers` | `voice.answers` | | `home.address` | `home.addr` |
| `home.api_key` | `home.key` | | `home.language` | `home.lang` |
| `home.names` | `home.names` | | `voice.cues` | `voice.cues` |

`wifi.unproven` ya existe y no es configuración: es estado interno, dice que la
red nueva, puesta en los ajustes, todavía no conectó nunca. `GET /config` no lo devuelve.

Namespace único: `buddy`. Claves planas en vez de un blob JSON entero por dos
razones: NVS da atomicidad por clave (cambiar el modelo no reescribe la clave
de API), y un blob corrupto se lleva por delante hasta el WiFi.

## Los secretos: una regla, no una lista

> **Todo campo que se llame `api_key`, `psk` o `password` es de solo escritura.**

`GET /config` nunca los devuelve. Devuelve el booleano correspondiente:

```json
{ "brain": { "provider": "anthropic", "model": "claude-haiku-5-5", "api_key_set": true } }
```

Regla y no lista enumerada, porque así el proveedor de voz que alguien añada
en marzo lo hereda sin que nadie se acuerde de actualizar nada.

**Consecuencia directa en el bus** — ver la sección siguiente, porque es donde
esta regla se puede perder sin darse cuenta.

Y una advertencia que hay que escribir aunque no la arreglemos: **NVS no está
cifrada por defecto.** Quien tenga la placa en la mano y `esptool` puede sacar
la clave de la flash. ESP-IDF soporta cifrado de NVS sobre flash encryption,
pero complica bastante el flasheo. Para un taller la decisión razonable es no
hacerlo — y dejar constancia de que fue una decisión, no un olvido.

## Los eventos

```
config.changed   payload: nombres de sección, separados por coma → "device,brain"
config.setup     payload: el SSID del AP de aprovisionamiento    → "buddy-a3f2"
config.closed    sin payload: el portal se cerró y el AP está apagado
```

**El payload de `config.changed` son nombres de sección, nunca valores, y esto
no es estilo.** Los packs Berry se suscriben al bus. Si el evento llevara la
config, cualquier pack podría leerte la clave de API en tres líneas de Berry.
Con nombres de sección, quien quiera reaccionar sabe qué cambió y nadie se
entera de los valores.

Qué necesita reinicio y qué no, para que la UI pueda decirlo con honestidad:

| sección | efecto |
|---|---|
| `clock` | en caliente: la hora se calcula con la zona guardada cada vez que se pide |
| `home` | en caliente: se lee con cada pregunta del dueño |
| `brain`, `voice` | en caliente: el cerebro y la voz leen la configuración en cada pregunta, sin depender del evento, que se puede perder con la cola llena |
| `pack.active` | en caliente, con `POST /packs` o con `buddy.pack_load()`. El pack nuevo se lee entero y sus reflejos corren en otra VM antes de soltar el anterior: si algo falla, sigue el que estaba. No se cambia por `POST /config` |
| `wifi` | reinicia. Si la red nueva no conecta en 30 s, el portal se abre |
| `auth` | en caliente. Todos los navegadores tienen que volver a entrar, también el que hizo el cambio |
| `device.name` | en caliente: cambia `http://<nombre>.local/`. El SSID del portal no lo usa, porque un nombre largo agranda el QR |

`wifi` nunca sale en `config.changed`, porque cambiar la red termina en un
reinicio.
`config.*` es espacio del equipo de Web: los nombres los firma Juan Esteban.

## Precedencia: Kconfig sigue existiendo

**NVS gana si tiene valor; Kconfig es el valor de fábrica.**

Así los flasheos actuales siguen funcionando (hay `sdkconfig` con credenciales
reales por ahí), NVS pasa a ser una capa de override, y «reset de fábrica»
tiene una definición de una línea: borrar la partición NVS entera (el driver de
WiFi guarda la red en su namespace, no en `buddy`).

Esa regla es además la que resuelve el taller **sin código nuevo**: la red de
la sala entra por `menuconfig` al flashear, los buddies arrancan conectados, y
el día que alguien se lleve el suyo a casa el portal escribe la red nueva en
NVS y gana. La red del taller es el valor de fábrica, no una atadura. Si se
hace, que sea en un `sdkconfig` local sin commitear: la contraseña de la sala
no tiene por qué vivir en un repositorio público.

## Las dos puertas y el núcleo único

La pregunta no es «¿cuántas puertas?» sino «¿cuántas implementaciones?». Una:

```
config_parse(json)    → valida todo, o dice qué campo está mal
config_apply(cambio)  → escribe en NVS y publica config.changed
```

Con eso, cada transporte es fino:

| puerta | cuándo | tamaño |
|---|---|---|
| **Portal SoftAP** | no hay red guardada, alguien mantiene BOOT 3 s, o la red puesta en los ajustes nunca conectó | `webui` (recibe un formulario; valida con `network_error()` y pide a `net` que pruebe la red con `wifi_try()`) |
| **Página `/settings`** | ya está en la red | el `webui` que ya existe |
| **Terminal** (`/` en cualquier página) | igual, para quien prefiere escribir | `terminal.js`: usa `POST /config`, como los formularios |

Que el núcleo esté separado no se justifica por tener muchas puertas: se
justifica porque la validación, la escritura y el evento ocurren en un solo
sitio. La red es la excepción: la escribe `net`, porque la guarda el driver y
termina en un reinicio. Una consola serie de depuración, o lo que venga después, son veinte
líneas en vez de una segunda implementación con sus propios fallos.

### Portal SoftAP

El buddy levanta `buddy-a3f2`, el teléfono se une, el portal pide la red. Es
la única opción que funciona **sin nada más que un teléfono**, y por eso es la
que tiene que existir.

Hay una bifurcación real ahí: usar el componente `wifi_provisioning` de
Espressif (cifrado, probado, pero **necesita su app**) o montar un portal
cautivo propio sobre el `esp_http_server` que ya tenemos (cualquier navegador,
sin instalar nada, pero la HTML y el secuestro de DNS los escribimos
nosotros). Para un taller donde la gente se lleva el buddy a casa, **no
instalar una app vale mucho** — y si el AP va con WPA2, las credenciales no
viajan en claro por el aire aunque el portal sea HTTP.

**Mantener el dedo 10 s en el pad cierra el portal**: se apaga el AP y vuelve la
cara. Si hay una red guardada, el buddy la reintenta; si no hay ninguna, el WiFi
queda apagado hasta que alguien mantenga BOOT 3 s o lo reinicie.

**Cuándo se abre y cuándo se cierra** ([#90](https://github.com/HackLab-Oriente/desktop-buddy/issues/90)).
Inaccesible no es lo mismo que «ya no existe»: un router lento o apagado no abre
el portal, y el buddy sigue vivo mientras reintenta la red en segundo plano.

| situación | qué hace el buddy |
|---|---|
| no hay red guardada | abre el portal al arrancar |
| la red guardada no responde | reintenta sin límite y sin QR |
| la red se puso en los ajustes y nunca conectó (casi siempre, una clave mal escrita) | a los 30 s vuelve a abrir el portal, una vez por arranque |
| BOOT mantenido 3 s | abre el portal, aunque esté conectado. Es la salida para un buddy que cambia de casa. Si cambia de dueño, 10 s: con 3 s sigue sabiendo del anterior |
| BOOT mantenido 10 s | reset de fábrica: borra la partición NVS entera, también lo que sabe de su dueño |
| 10 min sin nadie unido al AP, o 30 min en total | cierra el portal y vuelve a la red guardada. Sin red guardada, el WiFi queda apagado hasta mantener BOOT 3 s o reiniciar |

**El portal prueba la red antes de guardarla** ([#87](https://github.com/HackLab-Oriente/desktop-buddy/issues/87)).
El AP sigue abierto mientras el buddy intenta entrar, y la página pregunta cómo va:

- **Entra:** guarda la red, lo dice en la página y se reinicia.
- **No entra:** el formulario vuelve con lo que falló (la contraseña, que no
  encontró la red o el tipo de seguridad) y el nombre puesto. No hay reinicio y
  la red de antes sigue guardada. La contraseña no vuelve nunca.

Una red buena puede necesitar varios intentos, así que la prueba dura hasta un
minuto. Termina antes si la contraseña falla tres veces, o si cinco veces no
encuentra la red o no acepta su seguridad. Por lo mismo, el portal no puede
guardar una red que no está al alcance.

La radio tiene un solo canal: al probar, el AP se pasa al de la red nueva y el
teléfono puede salirse un momento. La página sigue preguntando hasta que vuelve,
y si nadie ve el resultado, el buddy se reinicia a los 20 s.

Una clave mal puesta por `menuconfig` no abre el portal sola: para el firmware es
igual que un router apagado. Se corrige recompilando o con BOOT.

El portal cautivo se abre solo si el DNS responde a todo con la IP del
dispositivo: iOS sondea `captive.apple.com` y saca la hoja de login, Android
sondea `connectivitycheck.gstatic.com` y saca la notificación. Es un camino
muy trillado, con dos avisos: la hoja de iOS es un WebView limitado —**el
portal tiene que ser HTML simple y pequeño**— y un teléfono con DNS privado
configurado puede no morder el sondeo.

### El QR en la cara

El payload es texto estándar, sin app:

```
WIFI:T:WPA;S:buddy-a3f2;P:buddy-9f3c1a7be24d5068;;
```

La clave es `buddy-` y 16 dígitos hexadecimales al azar (64 bits), nueva cada
vez que se abre el portal. Es larga porque cualquiera cerca puede grabar la
conexión de un teléfono y probar claves después, sin prisa. Nadie la escribe a
mano, así que el largo solo le cuesta al QR.

Son 50 bytes → **QR versión 3** (29×29 módulos). LovyanGFX lo genera con
corrección de errores L, la más baja, que en esa versión admite **53 bytes**.
Los 148 px que le da la cara alcanzan para 5 px por módulo: el código mide
**145 px**, y sus esquinas quedan a 103 px del centro contra un radio de 120.
Entra. La zona tranquila de 4 módulos que pide la norma la pone el fondo
blanco, salvo en las puntas, que caen fuera del círculo.

**El límite no son los píxeles, son los milímetros.** En un panel de 1,28″
(~32,5 mm) un módulo de 5 px mide 0,68 mm y el código entero unos **20 mm**:
la ventana útil debería estar sobre los **10–20 cm**, y un teléfono con mal
enfoque cercano lo va a buscar un rato. Es un cálculo; falta probarlo con
teléfonos en un buddy armado.

**Quedan 3 bytes de margen.** Con 54, el código sube a la versión 4 y cada
módulo baja de 5 a 4 px. Por eso el SSID es corto y no conviene alargarlo.

Segundo uso, que en el día a día vale más que el primero: ya en la red de
casa, un QR de `http://192.168.40.96/` en la cara mata para siempre la
búsqueda de «cuál era la IP del buddy».

Espressif publica un componente `qrcode` en el registro (lo usan sus ejemplos
de aprovisionamiento), pero no hizo falta: LovyanGFX trae su propio
`qrcode()`, y es el que dibuja la cara.

### Por qué no hay tarjeta NFC de configuración

Se consideró y se descartó. Queda escrito porque la idea es buena y va a
volver.

La propuesta era una tarjeta con la red del taller: un toque, quince buddies
configurados. Al acotarla a **solo la puesta en marcha** —no uso diario— se
quedó sin caso propio:

- **En la puesta en marcha la gente está delante de un portátil.** Las
  sesiones se montan en protoboard y cada uno flashea desde su clon; la red se
  pone una vez en `menuconfig` y ya. La tarjeta no acelera nada ahí.
- **Lejos del portátil ya es uso diario**, que es justo lo que la tarjeta no
  iba a cubrir. Y ese caso es el del portal SoftAP, una vez por persona: no
  hay problema de caudal que resolver.

Los costes, en cambio, eran permanentes:

- **La contraseña del WiFi en claro sobre una pegatina**, sin caducidad y sin
  forma de revocarla. Las tarjetas se quedan en las mesas, se van en mochilas
  y se reescriben luego como cartuchos.
- **El firmware tendría que reclamar un prefijo** (`buddy:config:`) de la
  gramática de las tarjetas, que es del equipo de personalidad. Ese prefijo
  queda reservado para siempre aunque la función se use una tarde.
- **NTAG215 obligatorio** (504 B de usuario) en vez de NTAG213 (144 B): una
  consecuencia de compra para toda la tanda.
- Una superficie de ataque más, y pasiva: nadie confirma nada, se acerca una
  tarjeta y el buddy obedece. Aceptarlas solo en modo setup habría estrechado
  esa ventana, pero la ventana **es** el taller — el rato exacto en que hay
  tarjetas sueltas por todas las mesas.

**Lo que sí queda**: NFC sigue haciendo lo que ya hace bien, cartuchos de
personalidad por `nfc.text`, con la gramática entera en manos del pack. El
firmware no le quita ningún espacio de nombres a nadie.

## Autenticación: decidido en la sesión 1

**El dueño elige.** La configuración lleva un selector con tres modos, y el
firmware solo pone el valor de fábrica:

| modo | qué pide para escribir | para quién |
|---|---|---|
| `none` | nada | red de casa, y el modo de trabajo mientras desarrollamos. Cualquiera en esa red puede poner su propia clave de voz, y entonces recibe en su cuenta lo que le dices al buddy. También puede preguntarle por `POST /ask` de qué hablaron, aunque fuera de viva voz, y leer y cambiar lo que sabe de ti y tus recordatorios |
| `pin` | un PIN de 6 dígitos que sale **en la pantalla** | un taller, un congreso: presencia física como factor |
| `password` | una contraseña que el dueño fija en la configuración | quien administra su buddy sin estar delante |

Las lecturas no piden nada en ningún modo; el selector cubre las escrituras. La
excepción son `GET /ask`, `GET /notes` y `GET /reminders`: lo que el buddy le contesta al dueño, lo que
sabe de él y lo que tiene que recordarle no es para toda la red.
En el modo `none` sí lo puede leer cualquiera. `GET /timers` solo dice cuánto falta.
`GET /config` no devuelve secretos, pero sí `home.names`, texto del dueño. También lo llevan `GET
/pack`, `GET /packs/file` y `GET /reflex`: la página avisa de no poner datos privados en el
carácter y de que los nombres se ven en toda la red.

**De fábrica, con autenticación. El desarrollo la apaga en su `sdkconfig`.** El
valor de fábrica es el que le llega a quien nunca abre los ajustes. Durante el
desarrollo nadie quiere teclear un PIN para probar un reflejo.

De fábrica es `pin`. Se cambia al compilar con `BUDDY_WEB_AUTH`, que solo ofrece
`pin` y `none`: una contraseña compilada se podría leer en el binario.
`sdkconfig.defaults.dev` lo pone en `none`. Lo que el dueño elige en los ajustes
manda sobre eso.

### Cómo se entra

`POST /reflex`, `POST /config`, `POST /pack`, `POST /pack/try`, `POST /packs`,
`POST /ask`, `GET /ask`, `POST /timers`, `GET /reminders`, `POST /reminders`, `GET /notes`, `POST /notes` y
`POST /packs/file` contestan 401 con `pin` o `password` a un navegador que no ha entrado. Las páginas lo preguntan ahí mismo y repiten el
envío. `/pin` y `/login` también piden `content-type: application/json`:

| ruta | qué hace | respuestas |
|---|---|---|
| `POST /pin` | pone un PIN en la pantalla, y en el log serie para una placa sin pantalla | 200 `shown` · 409 si el modo no es `pin` · 429 `locked`, o `wait` si uno acaba de vencerse |
| `POST /login` | el cuerpo es el PIN o la contraseña, tal cual | 200 `in` y una cookie · 403 `wrong` o `no pin` · 429 `locked` |

- **El PIN** dura 2 minutos y sirve para un solo navegador. Pedirlo otra vez no
  lo alarga, y si se vence sin usar hay que esperar 30 s para pedir otro. Así la
  cara siempre vuelve, aunque alguien en tu red pida PIN sin parar.
- **No hay evento para el PIN.** Los packs oyen el bus, y un reflejo que llene la
  cola lo dejaría sin salir en la pantalla, justo cuando hace falta para
  reemplazar ese reflejo. La cara lo pide con `access_pin()`.
- **La sesión** dura hasta una hora sin cambios. Caben cuatro; la quinta saca a la
  que lleva más tiempo quieta. Viven en la RAM: un reinicio las cierra.
- **Cinco intentos malos** cierran la entrada un minuto, también para el PIN o la
  contraseña buenos. Pedir otro PIN no devuelve intentos. El costo es que alguien
  en tu red puede gastarlos a propósito para no dejarte entrar.
- **La contraseña** tiene entre 8 y 64 bytes. Si la olvidas, BOOT 10 s borra todos
  los ajustes, la red también.
- **Ante la duda, `pin`**: un modo que no se entiende, o `password` sin ninguna
  contraseña guardada, piden el PIN.

Desde la terminal de tu computador, en modo `password`:

```bash
curl -c buddy.txt -H 'content-type: application/json' --data-binary @clave.txt http://<ip>/login
curl -b buddy.txt -H 'content-type: application/json' --data-binary @main.be http://<ip>/reflex
```

`clave.txt` lleva la contraseña sin salto de línea al final.

### Por qué tres y no el PIN solo

El PIN en la pantalla fue lo primero que gustó, y se le encontró el borde en
la misma sesión: **usa la presencia física como factor, así que le cierra la
puerta a quien no está delante.** Quien quiera cambiar la configuración de su
buddy desde otra habitación —o desde la oficina— no tiene forma de leer el
PIN. La contraseña es exactamente esa puerta, y no cuesta nada más que el
PIN una vez existe el selector.

Que sean tres modos y no dos también hace explícito el primero: `none` deja de
ser lo que pasa por inercia y pasa a ser algo que alguien eligió.

### Dos cosas que van decididas pase lo que pase

- **`GET /config` no devuelve nunca un secreto.** Devuelve `"api_key_set":
  true`. La regla es por nombre de campo (`api_key`, `psk`, `password`), no una lista
  enumerada que se olvida de actualizar cuando aparece el campo siguiente.
- **NVS no va cifrada.** Quien tenga la placa en la mano y `esptool` saca la
  clave de la flash. ESP-IDF sabe cifrar NVS sobre flash encryption, pero eso
  complica el flasheo lo bastante como para estorbar en un taller. Se acepta,
  **y consta como decisión y no como olvido**.

- **Se aceptan redes WPA**, no solo WPA2, porque hay sitios donde no se puede
  cambiar el router. En ellas el cifrado es débil, y un router que ofrezca las
  dos probablemente se puede forzar a WPA desde cerca. El web UI va sin TLS: en
  una red así no conviene escribir claves. WEP se sigue rechazando.

### Lo que reduce el problema

Si el AP de aprovisionamiento va con WPA2 y la contraseña se enseña como QR en
la cara, **el aprovisionamiento ya queda autenticado por presencia física** —
en el enlace, no en la aplicación, y protegiendo la sesión entera en lugar de
un endpoint. El selector se ocupa entonces solo del web UI en funcionamiento
normal, ya dentro de la red de casa, que es una pregunta mucho más pequeña.

