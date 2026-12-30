// Home Assistant: where it is, the key for it, and a sentence to try.

import { change, config, restarting, saveConfig } from './buddy.js';

const $ = (id) => document.getElementById(id);
const FIELDS = ['home-address', 'home-key', 'home-language', 'home-names'];

let busy = false;

// As people write it: the address bar's copy ends in a path, and without a port it is
// the one that Home Assistant comes with.
function whole(typed) {
  const text = typed.trim();
  if (!text || /^https:/i.test(text)) return text;
  const bare = !/^http:/i.test(text);
  const [host] = text.replace(/^http:\/*/i, '').toLowerCase().split(/[/?#]/);
  return 'http://' + host + (bare && !host.includes(':') ? ':8123' : '');
}

function fill() {
  if (!config || busy) return;
  const { address, api_key_set: hasKey, language, names } = config.home;
  if (!$('home-address').dataset.typed) $('home-address').value = address;
  if (!$('home-language').dataset.typed) $('home-language').value = language;
  if (!$('home-names').dataset.typed) $('home-names').value = names;
  $('home-key-hint').textContent = hasKey
    ? 'Ya hay una. Escribe otra solo si quieres cambiarla.' : 'Pega aquí el token de larga duración.';
  for (const id of [...FIELDS, 'home-save', 'home-remove']) $(id).disabled = restarting;
  const connected = Boolean(address && hasKey);
  $('home-remove').hidden = !address && !hasKey;
  $('home-try').hidden = !connected;
  $('home-steps').hidden = connected;
  $('home-form').classList.toggle('fresh', !connected);
  $('home-state').textContent = connected ? 'Conectada' : address ? 'Falta la clave' : 'Sin conectar';
  $('home-send').disabled = restarting;
}

function say(id, text, wrong) {
  $(id).className = (id === 'home-answer' ? '' : 'message') + (wrong ? ' error' : '');
  $(id).textContent = text;
  if (id === 'home-answer') $(id).hidden = !text;
}

async function save(home, done) {
  busy = true;
  for (const id of [...FIELDS, 'home-save', 'home-remove', 'home-send']) $(id).disabled = true;
  say('home-message', 'Guardando…');
  say('home-answer', '');
  const result = await saveConfig({ home });
  busy = false;
  if (result.ok) {
    for (const id of FIELDS) delete $(id).dataset.typed;
    $('home-key').value = '';
  }
  say('home-message', result.ok ? done() : result.text, !result.ok);
  fill();
}

$('home-form').addEventListener('input', (ev) => {
  ev.target.dataset.typed = '1';
  say('home-message', '');
});

$('home-form').addEventListener('submit', (ev) => {
  ev.preventDefault();
  if (busy || !config) return;
  const address = whole($('home-address').value);
  const key = $('home-key').value.trim();
  if (!address) return say('home-message', 'Escribe la dirección de tu Home Assistant.', true);
  if (/^https:/i.test(address)) {
    return say('home-message', 'El buddy solo llega a Home Assistant por tu red local, con una dirección que empiece por http://', true);
  }
  $('home-address').value = address;
  const home = { address, language: $('home-language').value, names: $('home-names').value.replace(/\s+/g, ' ').trim() };
  if (key) home.api_key = key;   // empty means "I did not touch it"
  save(home, () => config.home.api_key_set ? 'Guardado. Pruébalo aquí arriba.' : 'Guardado. Falta la clave de acceso.');
});

$('home-remove').addEventListener('click', () => {
  if (busy || !confirm('¿Quitar Home Assistant? El buddy borra la dirección y la clave.')) return;
  for (const id of FIELDS) delete $(id).dataset.typed;
  save({ address: '', api_key: '', names: '' }, () => 'Quitado. Si ya no usas esa clave, bórrala también en Home Assistant.');
});

const ANSWERS = {
  silent: 'No contestó. Revisa la dirección, y que esté encendido y en tu misma red. Si era una orden, mira si la hizo antes de repetirla.',
  unsent: 'No se envió: el buddy está ocupado con otra orden. Espera un momento.',
  key: 'No acepta la clave. Crea otra en Home Assistant y pégala aquí.',
  strange: 'En esa dirección contesta algo que no parece Home Assistant.',
  unset: 'Falta la dirección o la clave.',
};

$('home-try').addEventListener('submit', async (ev) => {
  ev.preventDefault();
  const sentence = $('home-sentence').value.trim();
  if (busy || !sentence) return;
  busy = true;
  $('home-send').disabled = true;
  say('home-answer', 'Preguntando…');
  try {
    const res = await change('/home', sentence);
    if (res.status === 401) say('home-answer', 'No se envió: el buddy no sabe si eres tú.', true);
    else if (res.status === 400 || res.status === 422) say('home-answer', 'Escribe una sola frase más corta.', true);
    else if (!res.ok) throw new Error('HTTP ' + res.status);
    else {
      const { state, text } = JSON.parse(res.text);
      if (ANSWERS[state]) say('home-answer', ANSWERS[state], true);
      else if (state === 'partly') say('home-answer', 'No todo hizo caso: ' + text, true);
      else {
        say('home-answer', text || (state === 'done' ? 'Hecho.' : 'No pudo hacerlo.'), state === 'refused');
      }
    }
  } catch (err) {
    console.error(err);
    say('home-answer', 'El buddy no contestó. Si era una orden, mira si la hizo antes de repetirla.', true);
  }
  busy = false;
  fill();
});

document.addEventListener('config', fill);
