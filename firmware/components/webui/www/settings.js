'use strict';

const $ = (id) => document.getElementById(id);
const badge = $('badge');
const controls = document.querySelectorAll('input, button');

// What the buddy has, or null while that is unknown. The secrets never come.
let onBuddy = null;

const WRONG = {
  'brain.api_key': 'La clave no puede tener espacios ni tildes. Cópiala completa y pégala otra vez.',
  'brain.model': 'El nombre del modelo solo lleva letras, números, puntos y guiones.',
  'wifi.ssid': 'Escribe el nombre de la red, de 32 letras como máximo.',
  'wifi.psk': 'La contraseña debe tener entre 8 y 63 caracteres.',
  'device.name': 'El nombre solo lleva letras minúsculas sin tildes, números y guiones, y no empieza ni termina con guion.',
};

function setBadge(state, label) {
  badge.className = 'badge ' + state;
  badge.textContent = label;
}

function say(section, state, text) {
  const message = $(section).querySelector('.message');
  message.className = 'message ' + state;
  message.textContent = text;
}

function enable(on) {
  controls.forEach((c) => { c.disabled = !on; });
}

function address(name) {
  return 'http://' + name + '.local/';
}

// Only the section that was saved: the others may hold something half typed.
function fill(section) {
  const { brain, wifi, device } = onBuddy;
  if (section === 'brain') {
    $('api_key').value = '';
    $('api_key').placeholder = brain.api_key_set ? '•••••••• guardada' : 'sk-ant-…';
    $('api_key_hint').textContent = brain.api_key_set
      ? 'Ya hay una clave. Escribe otra solo si quieres cambiarla.'
      : 'Todavía no hay clave. Se crea en console.anthropic.com.';
    $('forget').hidden = !brain.api_key_set;
    $('model').value = brain.model;
  } else if (section === 'wifi') {
    $('ssid').value = wifi.ssid;
    $('psk').value = '';
  } else {
    $('name').value = device.name;
    $('name_hint').textContent = 'Ahora: ' + address(device.name);
  }
}

async function read() {
  const res = await request('/config', { cache: 'no-store' });
  if (!res.ok) throw new Error('HTTP ' + res.status);
  onBuddy = JSON.parse(res.text);
}

async function load() {
  setBadge('', 'Cargando…');
  enable(false);
  try {
    await read();
    ['brain', 'wifi', 'device'].forEach(fill);
    setBadge('ok', 'Listo');
    enable(true);
  } catch (err) {
    console.error(err);
    setBadge('error', 'Sin conexión');
    say('brain', 'error', 'No se pudieron leer los ajustes. Revisa que el buddy esté encendido y en tu misma red, y vuelve a cargar la página.');
  }
}

// Returns whether it was saved; `done` says so in the words of each section.
async function send(section, change, done) {
  enable(false);
  setBadge('', 'Guardando…');
  say(section, '', '');
  let sent = false;
  try {
    const res = await request('/config', {
      method: 'POST',
      // Not a form: a type that forces a CORS preflight, see content_type_ok().
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ [section]: change }),
    });
    if (res.status === 422) {
      setBadge('error', 'Sin guardar');
      say(section, 'error', WRONG[res.text] || 'El buddy no entendió el cambio (' + res.text + ').');
    } else if (!res.ok) {
      throw new Error('HTTP ' + res.status + ' ' + res.text);
    } else if (res.text === 'restarting') {
      setBadge('', 'Reiniciando');
      say(section, '', done());
      return;   // this page has nobody to talk to any more
    } else {
      sent = true;
      await read();
      fill(section);
      setBadge('ok', 'Guardado');
      say(section, '', done());
    }
  } catch (err) {
    console.error(err);
    setBadge('error', sent ? 'Sin conexión' : 'Sin guardar');
    say(section, 'error', sent
      ? 'Se guardó, pero el buddy dejó de responder. ' + (change.name
        ? 'Ábrelo en ' + address(change.name)
        : 'Vuelve a cargar la página.')
      : 'El buddy no confirmó el cambio. Revisa la conexión y vuelve a intentarlo.');
  }
  enable(true);
}

$('brain').addEventListener('submit', (ev) => {
  ev.preventDefault();
  const change = {};
  const model = $('model').value.trim();
  // Unchanged is not sent: saving the factory model would pin it, and a new
  // firmware with a newer one would change nothing here.
  if (model !== onBuddy.brain.model) change.model = model;
  const key = $('api_key').value.trim();
  if (key) change.api_key = key;   // empty means "I did not touch it"
  send('brain', change, () => 'Guardado. El buddy lo usa desde la próxima pregunta.');
});

$('forget').addEventListener('click', () => {
  if (!confirm('¿Borrar la clave de API? El buddy dejará de responder con IA.')) return;
  send('brain', { api_key: '' }, () => onBuddy.brain.api_key_set
    ? 'Se borró la clave guardada aquí. Queda la que se puso al compilar.'
    : 'Clave borrada.');
});

$('wifi').addEventListener('submit', (ev) => {
  ev.preventDefault();
  const ssid = $('ssid').value;
  const psk = $('psk').value;
  if (!confirm('¿Conectar el buddy a «' + ssid + '»' + (psk ? '' : ' sin contraseña') + '? Se va a reiniciar.')) return;
  send('wifi', { ssid, psk }, () => 'El buddy se está reiniciando para conectarse a «' + ssid +
    '». Si no lo logra en medio minuto, muestra otra vez el código QR para configurar la red.');
});

$('device').addEventListener('submit', (ev) => {
  ev.preventDefault();
  const byName = location.hostname.endsWith('.local');
  send('device', { name: $('name').value.trim().toLowerCase() }, () => {
    const now = address(onBuddy.device.name);
    return byName && now !== 'http://' + location.hostname + '/'
      ? 'Guardado. La dirección de esta página ya no sirve. Ábrela en ' + now
      : 'Guardado. También abre en ' + now;
  });
});

load();
