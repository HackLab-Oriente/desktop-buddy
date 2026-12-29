# Servicios de terceros: qué necesitamos y recomendaciones

Precios verificados el 2026-07-13; los de Anthropic y los de voz, el 2026-12-26. El contrato de Brain mantiene todo esto
intercambiable — son valores por defecto, no compromisos. Las claves
nunca van en packs. La de Anthropic vive en la NVS y se pone en la página de ajustes del buddy.
Si además se compila como valor de fábrica, **el binario la contiene**.

## Servicios que necesita el buddy

| Servicio | Para qué | Cuándo | ¿Cuenta? |
|---|---|---|---|
| **LLM** (el Brain) | Personalidad, conversación, elección de emoción | v1 (M2) | Sí |
| **STT** (voz a texto) | Entrada de voz push-to-talk | v1 (M3) | Sí |
| **TTS** (texto a voz) | Respuestas habladas | v1 (M3) | Sí |
| Hora NTP | Reloj, timers, comportamientos de reposo | v1 | No (time.cloudflare.com, gratis) |
| Calendario/feeds por polling | Senses opcionales (ICS, RSS) | v2 | No (URLs públicas o con token) |
| Relay de webhooks / túnel | Eventos entrantes sin IP pública | v2 (era del hub) | Capas gratuitas (Cloudflare Tunnel, Tailscale) |

## LLM — el Brain

| Proveedor / modelo | Precio (in/out por MTok) | Por qué sí / por qué no |
|---|---|---|
| **Anthropic Claude Haiku 5.5** ⭐ | $0.10 / $0.50 | Rápido, barato y con carácter — para un compañero, la calidad de la personalidad ES el producto. Streaming. **El prompt caching no aplica todavía** — ver abajo. |
| OpenAI clase gpt-4o-mini | ~$0.60 / $2.40 | Ya no es más barato; su atractivo real es la comodidad de una sola cuenta (ver stacks abajo). |
| Anthropic Claude Sonnet 5.6 | $2 / $10 | 20 veces más caro que Haiku y razona siempre antes de contestar. Sobredimensionado para charla ligera; interesante después para Skills/herramientas en el hub. |

Una pregunta suelta son unos 300 tokens de entrada y 150 de salida → **~$0.0001 con
Haiku** (estimado). La salida incluye lo que el modelo razona, y Haiku 5.5 razona
cuando le parece: en 12 consultas en la placa la más larga gastó 244 tokens. El techo de 1024 (`max_tokens`) cuenta las dos cosas.

El buddy manda además lo último que se habló, hasta 2 KB de texto: unos 500 tokens
más, otros $0.00005 por pregunta como mucho (estimado). Y con cada pregunta del dueño van las
reglas de sus acciones y lo que sabe de él: entre 500 y 1.100 tokens, hasta $0.0001 más
(estimado).

**El prompt caching no recorta nada en una pregunta suelta.** El prefijo mínimo
cacheable de Claude Haiku 5.5 son **512 tokens** y el system prompt de
personalidad ronda los 200, así que un `cache_control` se ignoraría en silencio. Las
preguntas del dueño sí pasan de ese mínimo; nadie ha medido si compensa.

## Voz: ElevenLabs de fábrica, OpenAI como alternativa

**Decidido el 2026-12-26.** Escuchar y hablar se eligen aparte en los ajustes del
buddy, cada proveedor con su clave ([config-api.md](config-api.md)). El código de
cada uno está en `firmware/components/voice`.

| | ElevenLabs ⭐ | OpenAI |
|---|---|---|
| Voz a texto | `scribe_v3`, $0,20 por hora | `gpt-transcribe`, $0,0045 por minuto ($0,27 por hora) |
| Desde que sueltas el botón hasta el texto* | **0,22 a 0,28 s** | 1,1 a 1,3 s |
| Texto a voz | `eleven_v4_turbo`, $0,04 por 1.000 caracteres | `gpt-realtime-2.1-mini`, ~$0,0027 por respuesta |
| Primer sonido, conexión incluida* | **~0,35 s** | ~1,5 s |
| Cómo habla | un POST que devuelve PCM | WebSocket: es un modelo que conversa, con la orden de leer el texto |
| Cuota | plan Starter, 6 dólares al mes, para usar voces por API | ninguna |

\* Medido desde una computadora con una frase corta. En el ESP32 hay que sumar la conexión.

**Por qué ElevenLabs:** contesta antes, tiene más voces con carácter, y con las dos
mitades en el mismo host basta una conexión TLS además de la del cerebro.

**El plan gratuito de ElevenLabs no alcanza para hablar.** Por API solo deja usar las
voces por defecto, y todas se retiran el 2026-12-31. Con una de la biblioteca
contesta `402 paid_plan_required`. Escuchar sí funciona gratis.

**Por qué OpenAI habla por WebSocket:** sus modelos para un POST normal
(`gpt-4o-mini-tts`, `tts-1`) se apagan el 2027-01-06, y no hay reemplazo que use esa
misma llamada.

### Cómo se gana tiempo

- **La grabación se envía mientras hablas.** El POST se abre al pulsar, con el
  cuerpo en trozos, así que la conexión y la subida ya están hechas cuando sueltas.
  Soltar el botón es el fin de la frase. Con «Hey, Buddy» lo es un segundo de silencio,
  y ese segundo se suma a la espera.
- **La conexión se queda abierta** entre un turno y el siguiente.
- **Empieza a sonar con 0,2 s de audio**, mientras llega el resto.

> **Mira siempre el mínimo de facturación antes que la tarifa.** Un buddy habla a
> ráfagas de una frase. Cualquier proveedor nuevo se evalúa con el coste de *una
> respuesta nuestra*, no con el precio por hora o por millón.

## ¿Y hacer todo el flujo con un solo proveedor?

**Con Anthropic no se puede: no tiene STT ni TTS.** Su API es texto e imagen de
entrada, texto de salida. Claude puede ser el cerebro; nunca los oídos ni la
boca.

**Y el cerebro no se mueve a OpenAI solo por fontanería.** El argumento del host
TLS que ganó para el STT pierde aquí: transcribir y hablar son commodities
—cambiar de proveedor cambia una cifra en la factura— mientras que **el cerebro
es la única pieza cuya elección se *oye* como personalidad**, que es lo que este
proyecto dice estar vendiendo. Por precio tampoco conviene: con
Haiku 5.5 el cerebro sale más barato. Y mantener la opción abierta ya está pagado: el contrato de cerebro es
un adaptador con backends intercambiables.

## Coste por interacción (el número que importa)

Un intercambio ≈ 8 s de voz del usuario + respuesta hablada de unos 90 caracteres,
que es lo que el firmware le pide al cerebro:

| Pieza | Con ElevenLabs | Con OpenAI |
|---|---|---|
| Voz a texto | ~$0,0004 | ~$0,0006 |
| LLM (Haiku 5.5) | ~$0,00015 | ~$0,00015 |
| Texto a voz | ~$0,0036 | ~$0,0027 |
| **Total** | **~$0,004** | **~$0,003** |

Con 50 al día son unos 4 a 6 dólares al mes por buddy. Las interacciones que no pasan por
la nube no cuestan nada. **Cada `buddy.say()` también se pronuncia y se paga**; para
algo que solo deba verse está `buddy.hint()`.

## Stacks recomendados

- **De fábrica:** Claude Haiku 5.5 (cerebro) + ElevenLabs para la voz entera. Dos
  cuentas y dos hosts TLS.
- **Sin cuota mensual:** Claude Haiku 5.5 + OpenAI para la voz entera.

## Notas de implementación

- **El streaming de la respuesta del LLM importa más que el del STT.**
  Streamea la respuesta de Haiku para que la cara/emoción reaccione según
  llega el texto, y el TTS pueda empezar con la primera frase — ahí se gana
  la latencia percibida.
- **Prompt caching:** mantén el system prompt de personalidad estable byte a
  byte. Hoy no se usa (ver «LLM — el Brain»).
- Todos los proveedores de aquí son TLS + token bearer sobre HTTPS/WebSocket
  — todo amigable para el ESP32; no hace falta baile OAuth en v1 (las
  integraciones OAuth-osas son exactamente para lo que existe el hub de v2).

### Fuentes

- [Precios de la API de ElevenLabs](https://elevenlabs.io/pricing/api) · [Voces por defecto y su retirada](https://elevenlabs.io/docs/help-center/product/voices/my-voices/what-are-default-voices)
- [gpt-transcribe](https://developers.openai.com/api/docs/models/gpt-transcribe) · [Retiradas de OpenAI](https://developers.openai.com/api/docs/deprecations)
- [Precios de modelos Anthropic](https://platform.claude.com/docs/en/about-claude/pricing) (Haiku 5.5 $0.10/$0.50, Sonnet 5.6 $2/$10 por MTok)
