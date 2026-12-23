# Cómo contribuir

Guía corta y honesta. Casi todo aquí existe porque alguna vez nos costó una
tarde no tenerlo.

## Cómo se organiza el trabajo

Seis equipos, cada uno con una persona que lo lidera: firmware y arquitectura,
voz, web UI, electrónica, CAD y carcasa, personalidad y contenido. Liderar
significa saber cómo va tu parte y traer las decisiones al grupo — no hacer
todo el trabajo ni decidir en solitario. Nadie está casado con un equipo.

Las decisiones de producto se discuten en las sesiones; lo que se propone en
este repo es un punto de partida, no un decreto.

| Equipo | Lidera | Etiqueta |
|---|---|---|
| Firmware y arquitectura | Daniel Pérez ([@dapanas](https://github.com/dapanas)) | `area:firmware` |
| Voz | Elkin Botero ([@cybux](https://github.com/cybux)) | `area:voice` |
| Web UI / PWA | Juan Esteban Londoño ([@jelondoca](https://github.com/jelondoca)) | `area:web` |
| Electrónica | Diego Isaza ([@Dsaoro](https://github.com/Dsaoro)) | `area:electronics` |
| CAD y carcasa | Juan Sebastián Carrasquilla ([@Juansess](https://github.com/Juansess)) | `area:cad` |
| Personalidad y contenido | Luis Palacios ([@LuisGuillemoPalaciosGiraldo](https://github.com/LuisGuillemoPalaciosGiraldo)) | `area:personality` |

### Dónde está el trabajo

Todo vive en el tablero
**[Desktop Buddy](https://github.com/orgs/HackLab-Oriente/projects/1)**, que no
es más que una vista sobre las issues:

- **`area:*`** dice de qué equipo es. Filtra por la tuya y ya.
- **Milestone** dice a qué resultado acerca la issue, no para qué fecha es. Van
  en orden hacia la v1 (los hitos M0–M4 de
  [docs/architecture.md](docs/architecture.md#8-hitos)):
  - **B: Nunca un ladrillo** — el portal WiFi no deja la placa atascada y el
    tacto es fiable (M0).
  - **C: Llevarse la placa a casa** — WiFi, API key y modelo se configuran
    desde la web, sin recompilar.
  - **D: Personalidad completa** — el pack define cara, moods, frases y prompt,
    y se gestiona desde la web (M1 y M2).
  - **E: Escucha (PTT)** — mantener para hablar, y el buddy responde con voz
    (M3).
  - **F: Es tuyo** — prototipo soldado, con carcasa, pack pulido y demo (M4).

  Sin milestone: queda para después de la v1, como cambiar de pack sin
  reiniciar.
- **`needs-decision`** no es una tarea: es un punto abierto que decide el
  grupo. Se discute en el hilo y se cierra escribiendo la decisión, para que
  dentro de tres meses nadie tenga que reconstruir por qué se hizo así.
- **Estado**: por hacer → en curso → en revisión → hecho. *Hecho* significa
  verificado, no escrito.

Coge lo que quieras y asígnatelo. Si no hay issue, ábrela — hay una plantilla
para tareas y otra para decisiones. Y el fichero
[`.github/CODEOWNERS`](.github/CODEOWNERS) hace que un PR avise solo a quien
lidera esa zona; no hace falta que sepas a quién etiquetar.

## Ramas y spikes

- `main` siempre compila (target `esp32s3`) y sus docs cuentan la verdad.
- Trabajo normal: rama corta → PR → merge. Sin ceremonias.
- **Experimentos: rama `spike/<nombre>` con proyecto propio en `spikes/`.**
  Un spike es desechable por diseño; lo único que se mergea a `main` son sus
  *conclusiones*, como documento. Ejemplo vivo: `spike/tinylm-s3` (el modelo
  de IA local) — su README registra números medidos, y el código se queda en
  la rama.

## Commits

- El mensaje explica el **porqué**, no solo el qué. Si mediste algo, los
  números van en el mensaje ("31.4 → 56.8 tok/s"); si algo falló por el
  camino, también — el siguiente que pase por ahí se ahorra tu tarde.
- **Nunca se commitea salida de build.** `build/`, `sdkconfig`,
  `managed_components/` y `*.bin` están en `.gitignore` porque una vez
  entraron 1.556 artefactos de build en un commit y hubo que reescribir la
  historia. Un `git status` antes de commitear es gratis.
- Los binarios grandes (pesos de modelos, media) se descargan, no se
  vendorizan.

## Idiomas

- **Documentación: español.** Markdown y HTML.
- **Código y comentarios en el código: inglés.** También los mensajes de
  commit y los nombres de eventos del bus.
- `CLAUDE.md` y `.kiro/` son configuración de las herramientas de IA y se
  quedan en inglés.
- **En los packs, la clave es código y el valor es contenido.** Las claves del
  esquema (`mood`, `register`, `anim`, `colors`) son API: inglés, como los
  nombres de eventos. Los valores los escribe quien hace el pack, en el idioma
  que declare su `pack.json` (`"language": "es"`) — `"register": "cálido"`.
  Mezclar los dos lados es lo que produce cosas como `"registro"` junto a
  `"colors"`.
- **El español del proyecto es neutro, de Colombia.** Pretérito simple y no
  compuesto (*no entendí*, no *no he entendido*), y cuidado con los falsos
  amigos peninsulares: **«coger» no se usa**, «vale» es «listo», «anda» es
  «dale».

## Añadir un evento al bus

El bus es el contrato entre equipos, y tiene registro:
[docs/event-registry.md](docs/event-registry.md) (con vista interactiva en
[docs/event-registry.html](docs/event-registry.html)).

La regla: **cada equipo es dueño de su prefijo** (`voice.*` es de voz,
`config.*` de web UI…). Crear un evento en tu espacio no pide permiso — un PR
que cambia el código **y el registro a la vez**. Cambiar o borrar el de otro
equipo necesita a su responsable. Los nombres son para siempre: añadir es
barato, renombrar rompe todos los packs existentes.

Al escribir un handler: nunca bloquees (la entrega es monohilo — un handler
lento retrasa a todos), y el payload es un string pequeño — una ruta o un id,
nunca bytes.

## Firmware: reglas de la casa

- **ESP-IDF v6.1.** La v5 no está soportada; no pierdas el día intentándolo.
- Antes de un PR que toque `firmware/`, compila (en un clon nuevo, genera antes
  las tablas de Berry: [firmware/README.md](firmware/README.md#setup)):

```bash
cd firmware && idf.py set-target esp32s3 && idf.py build
```

- Los tests de host del bus corren sin placa: `firmware/host_test/`.
- El monitor viene callado a propósito (`CONFIG_BUDDY_DEBUG=n`). Para
  desarrollar, añade `sdkconfig.defaults.dev` — receta en `firmware/README.md`.
- Pines: se cambian en `menuconfig` (Kconfig), nunca hardcodeados. Ojo con
  las minas del S3: 33–37 (PSRAM), 19/20 (USB), 26–32 (flash), 0/3/45/46
  (strapping).
- Si el build se queja de que el entorno "is not consistent": tienes dos
  Pythons cruzados. `idf.py fullclean` una vez y a seguir.

## Docs

- El [sitio](https://hacklaboriente.org/desktop-buddy/) se construye desde los
  `.md` del repositorio en cada fusión a `main`. Edita el `.md`; no hay copias
  que mantener. Un documento nuevo se agrega a `site/paginas.mjs`, con su
  sección y su estado (vigente, propuesta o histórico).
- Si cambias la API de los reflejos, un evento o un límite, actualiza también
  [packs/crear-con-ia.md](packs/crear-con-ia.md): es lo que lee una IA para
  escribir packs, y lo que falte ahí se lo inventa. Si es un evento, revisa
  también los bloques: `firmware/components/webui/www/blockdefs.js`.
- Para verlo antes de abrir el PR, con Node 22:
  `cd site && npm ci && npm run dev`. El buscador solo funciona con
  `npm run build && npx astro preview`.
- Los documentos HTML de `docs/` son autocontenidos a propósito (CSS y JS
  inline, sin CDNs): tienen que funcionar en el hackerspace sin internet.
- Si un doc describe algo que el código aún no hace, que lo diga — un doc que
  promete eventos inexistentes le cuesta una tarde a alguien (nos pasó; está
  en la lista de agujeros del registro).

## PRs de Dependabot

Dependabot vigila dos cosas: las actions del CI (semanal, agrupadas en un solo
PR) y los submódulos Berry y LovyanGFX (mensual, uno por PR).

Los de actions se mergean con el CI en verde y ya está.

Los de submódulos **no**. Llevan la etiqueta `needs-hardware-check` por un
motivo concreto: Dependabot sigue la rama por defecto del submódulo, no sus
releases — así que el PR cambia un pin deliberado (LovyanGFX está parado en el
tag 1.2.26) por lo que haya hoy en master, sin changelog. Y el CI compila,
pero **el CI no ve la pantalla**. LovyanGFX es la capa
gráfica; ya nos mordió una vez con el endianness de los sprites de 16 bpp, que
compila perfecto y pinta franjas arcoíris. Verde significa "compila", no "la
cara está bien". Flashea una placa antes de mergear.

Lo que Dependabot **no** cubre: los componentes de ESP-IDF
(`idf_component.yml` — littlefs, cJSON, led_strip), la versión de ESP-IDF del
CI y Blockly, que está copiado en `firmware/components/webui/www/blockly/`. Esos se suben a mano y a conciencia. El razonamiento completo está
comentado en [`.github/dependabot.yml`](.github/dependabot.yml).

Por eso los rangos de `idf_component.yml` están **acotados** (`^1.22.3`,
`~1.7.19`, `^3.0.0`) y no abiertos (`*`, `>=1.14.0`). No los aflojes: como
`dependencies.lock` está en el `.gitignore` — guarda el target y la versión de
ESP-IDF, así que commitearlo enfrentaría a la mitad del equipo con S3 contra la
mitad con clásico — esos rangos son lo único que impide que un clon limpio se
traiga un major nuevo sin avisar.

## Hardware

- El RC522 muere a 5 V. La pantalla va a 3V3. El anillo LED va a 5 V con el
  brillo capado en firmware — no le quites el cap sin leer la sección de
  alimentación de [docs/hardware.md](docs/hardware.md).
- Regla de potencia: las cargas nunca pasan por el devkit.
