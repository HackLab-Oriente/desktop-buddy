# Packs de personalidad

Un pack es lo que hace que un buddy sea *tu* buddy: reflejos, caras, frases y
assets en un directorio. Se edita desde la web del dispositivo y se recarga en
caliente — sin recompilar, sin reflashear. Comprimido, es un «cartucho» que se
puede compartir.

- **Formato y contrato**: [../docs/pack-format.md](../docs/pack-format.md)
  (borrador — se convierte en spec cuando el grupo lo bendiga).
- **`zero/`** — el pack semilla de Desktop Buddy. Su
  [`reflexes/main.be`](zero/reflexes/main.be) es la demo del framework:
  unas pocas líneas de Berry que definen cómo reacciona a caricias, toques y tarjetas
  NFC. Empieza leyéndolo — se entiende sin saber Berry.

- **[Crear un pack con ayuda de una IA](crear-con-ia.md)**: qué pegarle a tu IA, y
  lo que un pack puede usar hoy.

- **Revisar un pack**: con el botón «Revisar» de la página «Personalidad», o con
  `node tools/validar-pack.mjs packs/mi-pack`. Dice qué campo está mal escrito, a
  qué cara le faltan frases y qué nombra un reflejo que el pack no tiene.

Para escribir frases o diseñar caras no hace falta saber programar: el equipo
de personalidad y contenido es la puerta de entrada más fácil al proyecto.
