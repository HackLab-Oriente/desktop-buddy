// What every page shares: talking to the buddy, and what it has saved.

import { unlock } from './unlock.js';

const TIMEOUT_MS = 20000;

// AbortSignal.timeout() is missing on phones still in use (iOS 15). The timer
// also covers the body, so it returns the text and not the response.
export async function request(path, options) {
  const abort = new AbortController();
  const timer = setTimeout(() => abort.abort(), (options && options.timeout) || TIMEOUT_MS);
  try {
    const res = await fetch(path, { ...options, signal: abort.signal });
    // `bytes` for what is not text, unless it says what went wrong.
    const bytes = options && options.binary && res.ok ? new Uint8Array(await res.arrayBuffer()) : null;
    const text = bytes ? '' : await res.text();
    setLink(true);
    return { ok: res.ok, status: res.status, text, bytes };
  } catch (err) {
    setLink(false);
    throw err;
  } finally {
    clearTimeout(timer);
  }
}

const post = (path, body, timeout) => request(path, {
  timeout,
  method: 'POST',
  // Neither a form nor always JSON: a type that forces a CORS preflight, see
  // content_type_ok().
  headers: { 'Content-Type': 'application/json' },
  body,
});

// Every change goes through here. When the buddy asks who it is, so does this
// page, and then it sends the same again. Still 401 if the owner gave up.
export async function change(path, body, timeout) {
  for (;;) {
    const res = await post(path, body, timeout);
    if (res.status !== 401 || !await unlock(res.text, post)) return res;
  }
}

// The same for what is not for everyone on the network, once the owner has asked to
// see it.
export async function openUp(path) {
  for (;;) {
    const res = await request(path, { cache: 'no-store' });
    if (res.status !== 401 || !await unlock(res.text, post)) return res;
  }
}

// A new element. Text goes in as text and never as markup: a network can be
// called <script>.
export function el(tag, props, ...children) {
  const node = Object.assign(document.createElement(tag), props);
  node.append(...children);
  return node;
}

export function address(name) {
  return 'http://' + name + '.local/';
}

// The frame around every page: the name on top, the connection at the foot. It
// is the same everywhere and nothing in it moves from one page to the next, so
// what it said last is kept to be there from the first moment.
const REMEMBERED = 'buddy-frame';
let online = true;   // this page has just come from the buddy
let known = null;    // { name, ssid }

function setLink(value) {
  if (online === value) return;
  online = value;
  renderFrame();
}

function renderFrame() {
  if (known) {
    document.getElementById('title').textContent = known.name;
    document.title = known.name + ': ' + document.body.dataset.page;
  }
  const link = document.getElementById('link');
  link.className = restarting ? '' : online ? 'on' : 'off';
  link.textContent = restarting ? 'Reiniciando…'
    : !online ? 'Sin conexión con el buddy'
    : known ? 'Conectado a ' + known.ssid : 'Conectado';
}

const WRONG = {
  'brain.api_key': 'La clave no puede tener espacios ni tildes. Cópiala completa y pégala otra vez.',
  'brain.model': 'El nombre del modelo solo lleva letras, números, puntos y guiones.',
  'voice.elevenlabs.api_key': 'La clave de ElevenLabs no puede tener espacios ni tildes. Cópiala completa y pégala otra vez.',
  'voice.elevenlabs.voice': 'La voz es un código de letras y números, el «voice ID» de ElevenLabs.',
  'voice.openai.api_key': 'La clave de OpenAI no puede tener espacios ni tildes. Cópiala completa y pégala otra vez.',
  'voice.openai.voice': 'La voz de OpenAI es una sola palabra, como marin.',
  'wifi.ssid': 'Escribe el nombre de la red, de 32 letras como máximo.',
  'wifi.psk': 'La contraseña debe tener entre 8 y 63 caracteres.',
  'auth.password': 'La contraseña debe tener entre 8 y 64 caracteres. Las tildes y la ñ cuentan doble.',
  'clock.zone': 'El buddy no entiende esa zona horaria.',
  'clock.tz': 'El buddy no entiende esa zona horaria.',
  'home.address': 'Tiene que ser una dirección de tu red local, como http://192.168.1.20:8123',
  'home.names': 'Los nombres no caben: son 400 letras como máximo, y las tildes cuentan doble.',
  'home.api_key': 'La clave no puede tener espacios ni tildes. Cópiala completa y pégala otra vez.',
  'device.name': 'El nombre solo lleva letras minúsculas sin tildes, números y guiones, y no empieza ni termina con guion.',
};

// What the buddy has, or null while that is unknown. The secrets never come,
// only whether there is one. Whoever shows it listens for "config".
export let config = null;
export let restarting = false;

function setConfig(value) {
  config = value;
  if (value) known = { name: value.device.name, ssid: value.wifi.ssid };
  try { sessionStorage.setItem(REMEMBERED, JSON.stringify(known)); } catch (err) { /* only a convenience */ }
  renderFrame();
  document.dispatchEvent(new Event('config'));
}

export async function loadConfig() {
  const res = await request('/config', { cache: 'no-store' });
  if (!res.ok) throw new Error('HTTP ' + res.status);
  setConfig(JSON.parse(res.text));
}

// What each mode asks for, as the settings and the terminal say it.
export const PROTECTION = {
  pin: 'Pide un PIN de su pantalla',
  password: 'Pide una contraseña',
  none: 'No pide nada',
};

// Who can listen and speak for the buddy, as the owner reads it.
export const SPEECH = { elevenlabs: 'ElevenLabs', openai: 'OpenAI' };

function savedText(change) {
  const { device, brain, auth } = config;
  if (change.auth) {
    return auth.mode === 'none' ? 'Guardado. Cualquiera en tu red puede cambiar el buddy.'
      : auth.mode === 'pin' ? 'Guardado. Para el próximo cambio pide el PIN que sale en su pantalla.'
      : 'Guardado. Para el próximo cambio pide la contraseña.';
  }
  if (change.clock) return 'Guardado.';
  if (change.device) {
    const now = address(device.name);
    return location.hostname.endsWith('.local') && now !== 'http://' + location.hostname + '/'
      ? 'Guardado. La dirección de esta página ya no sirve. Ábrela en ' + now
      : 'Guardado. También abre en ' + now;
  }
  if (change.brain && change.brain.api_key === '') {
    return brain.api_key_set
      ? 'Se borró la clave guardada aquí. Queda la que se puso al compilar.'
      : 'Clave borrada. El buddy ya no responde con IA.';
  }
  if (change.voice?.openai?.api_key === '' && config.voice.openai.api_key_set) {
    return 'Se borró lo guardado aquí. Queda la clave de OpenAI que se puso al compilar.';
  }
  if (change.voice && Object.keys(change.voice).length === 1 && Object.values(change.voice)[0].api_key === '') return 'Clave borrada. El buddy ya no puede usar ese servicio.';
  if (change.voice) return 'Guardado. El buddy lo usa desde la próxima vez que le hables.';
  return 'Guardado. El buddy lo usa desde la próxima pregunta.';
}

// Never throws: `text` is always something to show the owner.
export async function saveConfig(changes) {
  let sent = false;
  try {
    const res = await change('/config', JSON.stringify(changes));
    if (res.status === 401) return { ok: false, text: 'No se guardó nada: el buddy no sabe si eres tú.' };
    if (res.status === 422) {
      return { ok: false, text: WRONG[res.text] || 'El buddy no entendió el cambio (' + res.text + ').' };
    }
    if (!res.ok) throw new Error('HTTP ' + res.status + ' ' + res.text);
    if (res.text === 'restarting') {
      restarting = true;   // this page has nobody to talk to any more
      setConfig(config);
      return {
        ok: true,
        text: 'El buddy se está reiniciando para conectarse a «' + changes.wifi.ssid +
          '». Si no lo logra en medio minuto, muestra otra vez el código QR para configurar la red.',
      };
    }
    sent = true;
    await loadConfig();
    return { ok: true, text: savedText(changes) };
  } catch (err) {
    console.error(err);
    if (!sent) {
      return { ok: false, text: 'El buddy no confirmó el cambio. Revisa la conexión y vuelve a intentarlo.' };
    }
    return {
      ok: false,
      text: 'Se guardó, pero el buddy dejó de responder. ' + (changes.device && changes.device.name
        ? 'Ábrelo en ' + address(changes.device.name)
        : 'Vuelve a cargar la página.'),
    };
  }
}

const UNANSWERED = {
  offline: 'El buddy no tiene red, así que no puede pensar.',
  no_key: 'Le falta la clave de API. Se pone en Ajustes, en Cerebro.',
  auth: 'La clave de API no sirve. Cámbiala en Ajustes, en Cerebro.',
  rate_limit: 'Demasiadas preguntas seguidas. Espera un momento.',
  busy: 'Todavía está pensando en otras preguntas. Espera un momento.',
  bad_reply: 'No supo qué contestar. Prueba con otras palabras.',
};

const later = (ms) => new Promise((done) => setTimeout(done, ms));

// Like talking to it: it can do things. Throws only if the buddy is not there.
export async function askBuddy(text) {
  const sent = await change('/ask', text);
  if (sent.status === 401) return { ok: false, text: 'No le pregunté nada: el buddy no sabe si eres tú.' };
  let res = sent;
  // As long as four questions in front of it could take, and no longer.
  for (const until = Date.now() + 120000; res.status === 202 && Date.now() < until;) {
    await later(700);
    try {
      res = await request('/ask?id=' + sent.text, { cache: 'no-store' });
    } catch (err) {
      console.error(err);   // one lost poll is not a lost answer
    }
  }
  if (res.ok && res.status !== 202) return { ok: true, text: res.text || 'Contestó sin palabras.' };
  return { ok: false, text: UNANSWERED[res.text] || 'No llegó la respuesta. Si le pediste algo, mira en Acciones si lo hizo antes de repetirlo.' };
}

try {
  known = JSON.parse(sessionStorage.getItem(REMEMBERED));
} catch (err) { /* only a convenience */ }
renderFrame();
