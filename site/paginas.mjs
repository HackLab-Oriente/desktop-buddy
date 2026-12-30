// El mapa del sitio. Cada página sale de un .md del repositorio, que sigue
// siendo la única fuente: aquí solo se decide dónde va, cómo se llama y en qué
// estado está. `h2` toma solo esas secciones del archivo.
//
// estado: vigente | propuesta | historico
// equivale: en una página interactiva, la página de la misma sección que dice lo
// mismo en texto. Es la que se le ofrece a una IA.
export const secciones = [
  {
    id: 'empezar', titulo: 'Empezar',
    paginas: [
      { slug: 'que-es', titulo: 'Qué es Desktop Buddy', fuente: 'README.md', h2: ['Qué es', 'Conceptos'], desc: 'La idea, los dos compromisos de diseño y las cuatro piezas con las que se extiende.' },
      { slug: 'arranque', titulo: 'Arranque en 5 minutos', fuente: 'README.md', h2: ['Arranque en 5 minutos'], desc: 'De un clon del repositorio a un buddy encendido.' },
      { slug: 'editor', titulo: 'Preparar el editor', fuente: 'README.md', h2: ['Preparar el editor'], desc: 'VS Code, CLion o solo la terminal.' },
      { slug: 'contribuir', titulo: 'Cómo contribuir', fuente: 'CONTRIBUTING.md', desc: 'Equipos, milestones, ramas, idiomas y reglas de la casa.' },
    ],
  },
  {
    id: 'usar', titulo: 'Usar tu buddy',
    paginas: [
      { slug: 'wifi', titulo: 'Conectarlo al WiFi', fuente: 'site/paginas/usar/wifi.md', desc: 'El código QR, el portal y qué hacer si cambias de casa.' },
      { slug: 'gestos', titulo: 'Gestos y botones', fuente: 'site/paginas/usar/gestos.md', desc: 'Qué entiende cuando lo tocas y qué hace el botón BOOT.' },
      { slug: 'memoria', titulo: 'Lo que sabe de ti', fuente: 'site/paginas/usar/memoria.md', desc: 'Qué apunta tu buddy, dónde lo guarda y cómo hacer que olvide.' },
      { slug: 'casa', titulo: 'Tu casa con Home Assistant', fuente: 'site/paginas/usar/casa.md', desc: 'Cómo conectarlo y qué le puedes pedir.' },
      { slug: 'problemas', titulo: 'Cuando algo no va', fuente: 'site/paginas/usar/problemas.md', desc: 'De lo que ves en la pantalla a lo que puedes hacer.' },
    ],
  },
  {
    id: 'packs', titulo: 'Crear packs',
    paginas: [
      { slug: 'introduccion', titulo: 'Qué es un pack', fuente: 'packs/README.md', desc: 'Lo que hace que un buddy sea tu buddy.' },
      { slug: 'con-ia', titulo: 'Crear un pack con IA', fuente: 'packs/crear-con-ia.md', desc: 'Qué pegarle a tu IA, todo lo que un pack puede usar hoy y un ejemplo que funciona.' },
      { slug: 'formato', titulo: 'Formato de packs', fuente: 'docs/pack-format.md', estado: 'propuesta', desc: 'El contrato completo. Lo que ya existe en la API está marcado.' },
      { slug: 'eventos', titulo: 'Registro de eventos', fuente: 'docs/event-registry.md', desc: 'Todo lo que un reflejo puede escuchar.' },
      { slug: 'explorar-eventos', titulo: 'Explorar los eventos', html: 'docs/event-registry.html', equivale: 'eventos', desc: 'La misma lista, con buscador.' },
      { slug: 'markov', titulo: 'Cadenas de Markov', html: 'docs/markov.html', desc: 'De dónde salen las frases sin internet, con un laboratorio para probar tu texto.' },
    ],
  },
  {
    id: 'construir', titulo: 'Construir y desarrollar',
    grupos: [
      { titulo: 'Hardware', paginas: [
        { slug: 'componentes', titulo: 'Componentes y BOM', fuente: 'docs/hardware.md', desc: 'Qué comprar, alimentación, carcasa y pines.', aviso: 'nfc' },
        { slug: 'pantalla', titulo: 'Montaje en el ESP32-S3', fuente: 'hardware/buddy-s3-display.md', desc: 'Paso a paso, con lista de primer arranque.', aviso: 'nfc' },
        { slug: 'audio', titulo: 'Cableado de audio', fuente: 'hardware/buddy-s3-audio.md', estado: 'propuesta', desc: 'Micrófono, amplificador y tarjeta SD.' },
        { slug: 'esquema-audio', titulo: 'Esquema de audio', html: 'docs/audio-wiring.html', estado: 'propuesta', equivale: 'audio', desc: 'El diagrama del bus I2S.' },
      ] },
      { titulo: 'Firmware', paginas: [
        { slug: 'firmware', titulo: 'Guía del firmware', fuente: 'firmware/README.md', desc: 'Compilar, configurar, probar.', aviso: 'nfc' },
        { slug: 'firmware-por-dentro', titulo: 'El firmware por dentro', html: 'docs/firmware-architecture.html', desc: 'El bus en marcha, las tareas y las emociones dibujándose.' },
        { slug: 'configuracion', titulo: 'API de configuración', fuente: 'docs/config-api.md', estado: 'propuesta', desc: 'Contrato entre firmware y web.' },
      ] },
      { titulo: 'Diseño', paginas: [
        { slug: 'arquitectura', titulo: 'Producto y arquitectura', fuente: 'docs/architecture.md', desc: 'El documento fundacional, con los hitos M0 a M4.' },
        { slug: 'arquitectura-visual', titulo: 'Arquitectura, visual', html: 'docs/arquitectura.html', equivale: 'arquitectura', desc: 'La misma arquitectura, para explorar.' },
        { slug: 'servicios', titulo: 'Servicios externos', fuente: 'docs/services.md', desc: 'LLM, voz a texto y texto a voz: opciones y costos.' },
      ] },
    ],
  },
  {
    id: 'historia', titulo: 'Historia y decisiones', cerrada: true,
    paginas: [
      { slug: 'talleres', titulo: 'Plan de talleres', fuente: 'docs/workshops.md', estado: 'historico', desc: 'Las cuatro sesiones de agosto y septiembre de 2026.' },
      { slug: 'reunion', titulo: 'Reunión de equipos', html: 'docs/reunion-equipos.html', estado: 'historico', desc: 'Frases, emociones, equipos y líderes.' },
      { slug: 'ideas', titulo: 'Registro de ideas', html: 'docs/ideas-exploration.html', estado: 'historico', desc: 'Qué se exploró, qué se descartó y por qué.' },
      { slug: 'brief', titulo: 'Brief de presentación', fuente: 'docs/brief-presentacion.md', estado: 'historico', desc: 'Cómo se presentó la idea al lab.' },
      { slug: 'modelo-local', titulo: 'Modelo local: la prueba', fuente: 'docs/local-model-bringup.md', estado: 'historico', desc: '¿Puede el chip correr un modelo? Sí, medido.' },
      { slug: 'entrenamiento', titulo: 'Taller de entrenamiento', fuente: 'docs/training-workshop.md', estado: 'historico', desc: 'La receta para entrenar un modelo propio.' },
      { slug: 'parametros', titulo: 'Explorador de parámetros', html: 'docs/param-explorer.html', estado: 'historico', desc: 'Tamaño, velocidad y memoria del modelo.' },
      { slug: 'memoria', titulo: 'Panel de memoria', html: 'docs/memory-dashboard.html', estado: 'historico', desc: 'Una medición de agosto de 2026.' },
      { slug: 'esp32-clasico', titulo: 'Cableado del ESP32 clásico', fuente: 'hardware/buddy-zero-wiring.md', estado: 'historico', desc: 'Una placa que el firmware ya no compila.' },
    ],
  },
];

export const todas = secciones.flatMap((s) =>
  (s.grupos ? s.grupos.flatMap((g) => g.paginas) : s.paginas).map((p) => ({ estado: 'vigente', ...p, seccion: s, ruta: `${s.id}/${p.slug}` })));

const insignia = {
  propuesta: { text: 'propuesta', variant: 'caution' },
  historico: undefined, // toda la sección ya lo dice
  vigente: undefined,
};
const entrada = (s) => (p) => ({
  label: p.titulo,
  link: `/${s.id}/${p.slug}`,
  ...(insignia[p.estado] ? { badge: insignia[p.estado] } : {}),
});
export const sidebar = secciones.map((s) => ({
  label: s.titulo,
  collapsed: !!s.cerrada,
  items: s.grupos ? s.grupos.map((g) => ({ label: g.titulo, items: g.paginas.map(entrada(s)) })) : s.paginas.map(entrada(s)),
}));
