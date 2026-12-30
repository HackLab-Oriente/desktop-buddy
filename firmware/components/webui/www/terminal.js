// The settings, as commands. Opens with "/" on every page, over what is there.
// It goes through saveConfig() like the forms do, so the buddy checks the same.

import { PROTECTION, SPEECH, address, askBuddy, config, el, loadConfig, restarting, saveConfig } from './buddy.js';

const COMMANDS = [
  { name: 'pregunta', args: '<lo que quieras>', does: 'le habla: puede contestar y hacer cosas', run: askIt },
  { name: 'estado', does: 'cómo está el buddy', run: printStatus },
  { name: 'nombre', args: '<nuevo>', does: 'le cambia el nombre',
    run: (name) => (name.trim() ? save({ device: { name: name.trim().toLowerCase() } }) : print(config.device.name)) },
  { name: 'red', args: '<nombre de la red>', does: 'lo pasa a otra red', run: changeNetwork },
  { name: 'clave', does: 'guarda una clave de API', secret: true, run: changeKey },
  { name: 'modelo', args: '<modelo>', does: 'cambia con qué piensa',
    run: (model) => (model.trim() ? save({ brain: { model: model.trim() } }) : print(config.brain.model)) },
  { name: 'voz', args: '<elevenlabs u openai>', does: 'cambia quién escucha y habla por él', run: changeSpeech },
  { name: 'clavevoz', does: 'guarda la clave de ese servicio', secret: true, run: changeSpeechKey },
  { name: 'proteccion', args: '<pin, contraseña o nada>', does: 'qué pide antes de cambiar algo', run: changeProtection },
  { name: 'fabrica', args: '<ajuste>', does: 'vuelve al valor de fábrica', run: reset },
  { name: 'personalidad', does: 'abre sus packs, sus caras y sus frases', run: () => go('/personality') },
  { name: 'reflejos', does: 'abre el editor', run: () => go('/') },
  { name: 'memoria', does: 'abre lo que el buddy sabe de ti', run: () => go('/memory') },
  { name: 'acciones', does: 'abre los temporizadores, los recordatorios, el reloj y tu casa', run: () => go('/actions') },
  { name: 'ajustes', does: 'abre la placa', run: () => go('/settings') },
  { name: 'ayuda', does: 'esta lista', run: printHelp },
  { name: 'limpiar', does: 'borra la pantalla', run: clear },
  { name: 'salir', does: 'cierra la terminal', run: () => closeTerminal() },
];
const OFFLINE = ['personalidad', 'reflejos', 'acciones', 'ajustes', 'ayuda', 'limpiar', 'salir'];

const output = el('div', { className: 'output' });
output.setAttribute('role', 'log');
const options = el('div', { className: 'options' });
const prompt = el('label', { htmlFor: 'command', textContent: '/' });
const input = el('input', { id: 'command', autocomplete: 'off', autocapitalize: 'off', spellcheck: false });
const line = el('form', { className: 'line' }, prompt, input,
  el('button', { type: 'button', textContent: 'Esc cerrar', onclick: () => closeTerminal() }));
const terminal = el('section', { className: 'terminal', hidden: true }, output, options, line);
terminal.setAttribute('aria-label', 'Terminal');
document.body.append(terminal);

let question = null;   // { answer(text), secret }: the line is an answer, not a command
let past = [];
let pastAt = 0;
let marked = 0;
let listAll = true;
let running = false;
let focusBefore = null;

function print(text, className) {
  const entry = el('div', { className: className || '' });
  entry.append(text);
  output.append(entry);
  output.scrollTop = output.scrollHeight;
}

function printPairs(pairs) {
  const table = el('div', { className: 'pairs' });
  for (const [key, value] of pairs) table.append(el('span', {}, key), el('span', {}, value));
  print(table);
}

function printStatus() {
  printPairs([
    ['nombre', config.device.name],
    ['dirección', address(config.device.name)],
    ['red', config.wifi.ssid],
    ['protección', PROTECTION[config.auth.mode].toLowerCase()],
    ['cerebro', config.brain.api_key_set ? config.brain.model : 'sin clave: solo reacciona'],
    ['voz', config.voice ? speechNow() : 'todavía no habla'],
  ]);
}

function printHelp() {
  printPairs(COMMANDS.map((c) => ['/' + c.name + (c.args ? ' ' + c.args : ''), c.does]));
}

async function save(change) {
  print('Guardando…', 'muted');
  const waiting = output.lastChild;
  const result = await saveConfig(change);
  waiting.remove();
  print(result.text, result.ok ? '' : 'error');
}

async function askIt(text) {
  if (!text.trim()) return print('Escribe algo después: /pregunta avísame en diez minutos', 'error');
  // Bytes, which is what the buddy counts.
  if (new TextEncoder().encode(text.trim()).length > 500) return print('Es muy largo. Dilo en menos palabras.', 'error');
  print('Pensando…', 'muted');
  const waiting = output.lastChild;
  try {
    const answer = await askBuddy(text.trim());
    print(answer.text, answer.ok ? '' : 'error');
  } finally {
    waiting.remove();
  }
}

function clear() {
  output.textContent = '';
  past = [];
}

function ask(text, secret) {
  prompt.textContent = text + ':';
  input.type = secret ? 'password' : 'text';
  input.value = '';
  // null when the owner closes it instead of answering.
  const answered = new Promise((answer) => { question = { answer, secret }; });
  showOptions();
  return answered;
}

async function changeNetwork(ssid) {
  if (!ssid.trim()) return print(config.wifi.ssid);
  const psk = await ask('contraseña de «' + ssid + '» (vacía si es abierta)', true);
  if (psk === null) return;
  const sure = await ask('pasarlo a «' + ssid + '»' + (psk ? '' : ' sin contraseña') + ' y reiniciarlo, ¿sigo? (s/n)');
  if (sure === null) return;
  if (!/^s/i.test(sure)) return print('No cambié nada.');
  await save({ wifi: { ssid, psk } });
}

async function changeKey(typed) {
  if (typed.trim()) return print('Escribe solo /clave. La pido aparte para que no quede a la vista.', 'error');
  const key = await ask('pega la clave', true);
  if (key === null) return;
  if (!key.trim()) return print('No cambié nada. Para borrarla: /fabrica clave');
  await save({ brain: { api_key: key.trim() } });
}

function speechNow() {
  const { voice } = config;
  const one = (id) => SPEECH[id] + (voice[id].api_key_set ? '' : ' (sin clave)');
  return voice.stt === voice.tts ? one(voice.tts) : 'escucha con ' + one(voice.stt) + ' y habla con ' + one(voice.tts);
}

async function changeSpeech(typed) {
  if (!config.voice) return print('Este buddy se hizo sin micrófono ni parlante.', 'error');
  if (!typed.trim()) return print(speechNow());
  const id = plain(typed);
  if (!Object.keys(SPEECH).includes(id)) return print('Di cuál: elevenlabs u openai.', 'error');
  await save({ voice: { stt: id, tts: id } });
}

async function changeSpeechKey(typed) {
  if (!config.voice) return print('Este buddy se hizo sin micrófono ni parlante.', 'error');
  if (typed.trim()) return print('Escribe solo /clavevoz. La pido aparte para que no quede a la vista.', 'error');
  // The one that speaks. With another one listening, the settings page has both.
  const id = config.voice.tts;
  const key = await ask('pega la clave de ' + SPEECH[id], true);
  if (key === null) return;
  if (!key.trim()) return print('No cambié nada. Para borrar todo lo de la voz: /fabrica voz');
  await save({ voice: { [id]: { api_key: key.trim() } } });
}

async function changeProtection(typed) {
  if (!typed.trim()) return print(PROTECTION[config.auth.mode]);
  const mode = { pin: 'pin', contrasena: 'password', nada: 'none' }[plain(typed)];
  if (!mode) return print('Di cuál: pin, contraseña o nada.', 'error');
  const auth = { mode };
  if (mode === 'password') {
    const password = await ask(config.auth.password_set
      ? 'contraseña nueva (vacía deja la que hay)' : 'contraseña nueva, de 8 caracteres o más', true);
    if (password === null) return;
    if (password) auth.password = password;
  }
  if (mode === 'none') {
    const sure = await ask('cualquiera en tu red podrá cambiar el buddy, ¿sigo? (s/n)');
    if (sure === null) return;
    if (!/^s/i.test(sure)) return print('No cambié nada.');
  }
  await save({ auth });
}

async function reset(what) {
  const change = {
    nombre: { device: { name: '' } },
    modelo: { brain: { model: '' } },
    clave: { brain: { api_key: '' } },
    proteccion: { auth: { mode: '', password: '' } },
    voz: { voice: { stt: '', tts: '', answers: '', follow_up: '', cues: '', elevenlabs: { api_key: '', voice: '' }, openai: { api_key: '', voice: '' } } },
  }[plain(what)];
  if (!change) return print('Di cuál: nombre, modelo, clave, voz o protección.', 'error');
  await save(change);
}

function go(path) {
  if (location.pathname !== path) {
    location.href = path;
    return;
  }
  closeTerminal();
  if (path === '/settings' && location.hash) location.hash = 'placa';   // from one of its parts
}

// "Fábrica" is also "fabrica".
function plain(text) {
  return text.trim().toLowerCase().normalize('NFD').replace(/[\u0300-\u036f]/g, '');
}

function matches() {
  const typed = input.value;
  return question || running || /\s/.test(typed) ? [] : COMMANDS.filter((c) => c.name.startsWith(plain(typed)));
}

function showOptions() {
  // What is typed while the buddy answers could be a key, and the box is not
  // hiding it yet.
  input.readOnly = running && !question;
  const found = input.value || listAll ? matches() : [];
  marked = Math.min(marked, Math.max(0, found.length - 1));
  options.replaceChildren(...found.map((c, i) => el('button', {
    type: 'button', tabIndex: -1, className: i === marked ? 'on' : '',
    onclick: () => { input.value = ''; choose(c); },
  }, el('span', {}, '/' + c.name + (c.args ? ' ' + c.args : '')), el('span', {}, c.does))));
  const on = options.querySelector('.on');
  if (on) on.scrollIntoView({ block: 'nearest' });
}

function choose(command) {
  if (command.args) input.value = command.name + ' ';
  else run(command.name);
  input.focus();
  marked = 0;
  showOptions();
}

async function run(text) {
  // What follows the name goes as it was typed: a network can have two spaces.
  const [, name, args = ''] = /^\s*(\S*)(?:\s(.*))?$/.exec(text);
  if (!name) return;
  listAll = false;
  const command = COMMANDS.find((c) => c.name === plain(name));
  // Without repeating it: a key pasted here is not a command either.
  if (!command) return print('No conozco ese comando. Escribe /ayuda para ver qué puedo hacer.', 'error');
  const seen = command.secret ? command.name : text.trim();
  past.push(seen);
  pastAt = past.length;
  print('/' + seen, 'muted');
  if (restarting && !OFFLINE.includes(command.name)) return print('El buddy se está reiniciando.', 'error');
  running = true;
  showOptions();
  try {
    if (!config && !OFFLINE.includes(command.name)) await loadConfig();
    await command.run(args);
  } catch (err) {
    console.error(err);
    print('El buddy no responde. Revisa que esté encendido y en tu misma red.', 'error');
  }
  running = false;
  showOptions();
}

function answer(text) {
  const { answer: done, secret } = question;
  const asked = prompt.textContent;
  question = null;
  prompt.textContent = '/';
  input.type = 'text';
  input.value = '';
  if (text === null) print('cancelado', 'muted');
  else print(asked + ' ' + (secret ? '•'.repeat(Math.min(text.length, 12)) : text), 'muted');
  done(text);
}

function openTerminal() {
  if (!terminal.hidden) return;
  focusBefore = document.activeElement;
  terminal.hidden = false;
  listAll = true;
  input.focus();
  showOptions();
}

// While it asks something, closes the question first.
function closeTerminal() {
  if (question) return answer(null);
  terminal.hidden = true;
  if (focusBefore) focusBefore.focus();
}

line.addEventListener('submit', (ev) => {
  ev.preventDefault();
  const text = input.value;
  if (question) return answer(text);
  if (running) return;
  const found = matches();
  const exact = COMMANDS.some((c) => c.name === plain(text));
  input.value = '';
  if (!exact && found.length && options.children.length) choose(found[marked]);
  else run(text);
  marked = 0;
  showOptions();
});

input.addEventListener('input', () => {
  if (!question && input.value.startsWith('/')) {   // the prompt already has it
    input.value = input.value.slice(1);
    listAll = true;
  }
  marked = 0;
  showOptions();
});

input.addEventListener('keydown', (ev) => {
  if (question) return;
  const found = options.children.length ? matches() : [];
  if (ev.key === 'Tab' && found.length) {
    ev.preventDefault();
    input.value = found[marked].name + (found[marked].args ? ' ' : '');
    showOptions();
  } else if (ev.key === 'ArrowUp' || ev.key === 'ArrowDown') {
    ev.preventDefault();
    const step = ev.key === 'ArrowUp' ? -1 : 1;
    if (found.length) {
      marked = (marked + step + found.length) % found.length;
      showOptions();
    } else {
      pastAt = Math.max(0, Math.min(past.length, pastAt + step));
      input.value = past[pastAt] || '';
    }
  }
});

document.addEventListener('keydown', (ev) => {
  if (ev.key === 'Escape' && !terminal.hidden) {
    ev.stopImmediatePropagation();   // not also for what is under it
    closeTerminal();
  } else if (ev.key === '/' && !ev.ctrlKey && !ev.metaKey && !ev.target.closest('input:not([type="radio"]), textarea')) {
    ev.preventDefault();
    openTerminal();
  }
});
document.querySelectorAll('.open-terminal').forEach((b) => b.addEventListener('click', openTerminal));

const eyes = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
eyes.setAttribute('viewBox', '0 0 62 30');
eyes.setAttribute('aria-hidden', 'true');
eyes.innerHTML = '<rect width="22" height="30" rx="10"/><rect x="40" width="22" height="30" rx="10"/>';
const hello = el('div', { className: 'hello' });
hello.append(eyes, 'Elige un comando o empieza a escribirlo.');
print(hello);
