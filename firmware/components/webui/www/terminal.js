// The settings, as commands. Opens with "/" on every page, over what is there.
// It goes through saveConfig() like the forms do, so the buddy checks the same.

import { address, config, el, loadConfig, restarting, saveConfig } from './buddy.js';

const COMMANDS = [
  { name: 'estado', does: 'cómo está el buddy', run: printStatus },
  { name: 'nombre', args: '<nuevo>', does: 'le cambia el nombre',
    run: (name) => (name ? save({ device: { name: name.toLowerCase() } }) : print(config.device.name)) },
  { name: 'red', args: '<nombre de la red>', does: 'lo pasa a otra red', run: changeNetwork },
  { name: 'clave', does: 'guarda una clave de API', run: changeKey },
  { name: 'modelo', args: '<modelo>', does: 'cambia con qué piensa',
    run: (model) => (model ? save({ brain: { model } }) : print(config.brain.model)) },
  { name: 'fabrica', args: '<ajuste>', does: 'vuelve al valor de fábrica', run: reset },
  { name: 'reflejos', does: 'abre el editor', run: () => go('/') },
  { name: 'ajustes', does: 'abre la placa', run: () => go('/settings') },
  { name: 'ayuda', does: 'esta lista', run: printHelp },
  { name: 'limpiar', does: 'borra la pantalla', run: () => { output.textContent = ''; } },
  { name: 'salir', does: 'cierra la terminal', run: () => closeTerminal() },
];
const OFFLINE = ['reflejos', 'ajustes', 'ayuda', 'limpiar', 'salir'];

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
    ['cerebro', config.brain.api_key_set ? config.brain.model : 'sin clave: solo reacciona'],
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

function ask(text, secret) {
  prompt.textContent = text + ':';
  input.type = secret ? 'password' : 'text';
  input.value = '';
  showOptions();
  // null when the owner closes it instead of answering.
  return new Promise((answer) => { question = { answer, secret }; });
}

async function changeNetwork(ssid) {
  if (!ssid) return print(config.wifi.ssid);
  const psk = await ask('contraseña de ' + ssid + ' (vacía si es abierta)', true);
  if (psk === null) return;
  const sure = await ask('se va a reiniciar, ¿sigo? (s/n)');
  if (sure === null) return;
  if (!/^s/i.test(sure)) return print('No cambié nada.');
  await save({ wifi: { ssid, psk } });
}

async function changeKey(typed) {
  if (typed) return print('Escribe solo /clave. La pido aparte para que no quede a la vista.', 'error');
  const key = await ask('pega la clave', true);
  if (key === null) return;
  if (!key.trim()) return print('No cambié nada. Para borrarla: /fabrica clave');
  await save({ brain: { api_key: key.trim() } });
}

async function reset(what) {
  const change = {
    nombre: { device: { name: '' } },
    modelo: { brain: { model: '' } },
    clave: { brain: { api_key: '' } },
  }[what];
  if (!change) return print('Di cuál: nombre, modelo o clave.', 'error');
  await save(change);
}

function go(path) {
  if (location.pathname === path) closeTerminal();
  else location.href = path;
}

function matches() {
  const typed = input.value.toLowerCase();
  return question || running || /\s/.test(typed) ? [] : COMMANDS.filter((c) => c.name.startsWith(typed));
}

function showOptions() {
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
  const [name, ...rest] = text.trim().split(/\s+/);
  if (!name) return;
  past.push(text.trim());
  pastAt = past.length;
  listAll = false;
  print('/' + text.trim(), 'muted');
  const command = COMMANDS.find((c) => c.name === name.toLowerCase());
  if (!command) return print('No conozco /' + name + '. Escribe /ayuda para ver qué puedo hacer.', 'error');
  if (restarting && !OFFLINE.includes(command.name)) return print('El buddy se está reiniciando.', 'error');
  running = true;
  showOptions();
  try {
    if (!config && !OFFLINE.includes(command.name)) await loadConfig();
    await command.run(rest.join(' ').replace(/^["«](.*)["»]$/, '$1'));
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
  const exact = COMMANDS.some((c) => c.name === text.trim().toLowerCase());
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
  } else if (ev.key === '/' && !ev.ctrlKey && !ev.metaKey && !ev.target.closest('input, textarea')) {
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
