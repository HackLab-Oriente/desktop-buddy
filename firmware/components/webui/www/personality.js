// The personality page: who the buddy is, and what it says with each face. The buddy keeps the
// pack; this page changes a copy of it and sends only what is different.

import { FACES, LIGHTS } from './blockdefs.js';
import { change, config, el, loadConfig, request } from './buddy.js';
import { animate, BUILT_IN, drawFace, readFace, readLights, writeFace } from './face.js';
import './terminal.js';

const MAX_PROMPT = 1024;
const MAX_LINE = 120;
const MAX_FILE = 64 * 1024;
const MAX_NAMES = 256;   // what Claude gets to choose from, brain_request.h
const MAX_COLORS = 8;

const NEW = {};
const $ = (id) => document.getElementById(id);
const prompt = $('prompt');
const lines = $('lines');
const mix = $('mix');
const message = $('message');

let saved = null;      // { id, prompt, moods, faces: Map(name -> { look, lights, lines, mix }) }
let original = null;   // the same, of the one that came with the firmware
let now = null;        // the same, as it is on the page
let openName = null;   // the open face, null for the character or NEW
let tab = 'lines';
let busy = false;

const bytes = (text) => new TextEncoder().encode(text).length;
// As the buddy keeps them: one trimmed sentence in each line and no empty ones.
const sentences = (text) => text.split('\n').map((s) => s.trim()).filter(Boolean);
const tidy = (text) => sentences(text).join('\n');
const plural = (n, one, many) => n + ' ' + (n === 1 ? one : many);

function title(name) {
  const known = FACES.find(([, n]) => n === name);
  const text = known ? known[0] : name;
  return text[0].toUpperCase() + text.slice(1);
}

// A face has lights of its own, or a mood that others can have too.
const ownMood = (name) => 'face:' + name;

function readPack(json) {
  const sent = JSON.parse(json);
  const manifest = JSON.parse(sent.manifest);
  let map = {};
  try { map = JSON.parse(sent.expressions); } catch (err) { console.error(err); }   // it keeps its built-in faces
  const moods = manifest.moods || BUILT_IN;
  const faces = new Map();
  for (const [name, text] of Object.entries(sent.lines)) {
    // The buddy lists the faces of the active pack, also for another one.
    if (!map[name] && Object.keys(map).length) continue;
    const look = readFace(map[name]);
    faces.set(name, {
      look,
      lights: look.mood === ownMood(name) && moods[look.mood] ? readLights(moods[look.mood]) : null,
      lines: tidy(text),
      mix: (map[name] || {}).use_markov === true,
    });
  }
  return { id: sent.id, prompt: (manifest.brain || {}).system_prompt || '', moods, faces };
}

const copyFace = (face) => structuredClone(face);
const lightsOf = (face) => face.lights || readLights(now.moods[face.look.mood]);

const promptChanged = () => now.prompt.trim() !== saved.prompt.trim();
const isNew = (name) => !saved.faces.has(name);
const differs = (name, key) => isNew(name) ||
  JSON.stringify(now.faces.get(name)[key]) !== JSON.stringify(saved.faces.get(name)[key]);
const linesChanged = (name) => isNew(name) || tidy(now.faces.get(name).lines) !== saved.faces.get(name).lines;
const mixChanged = (name) => differs(name, 'mix');
const faceChanged = (name) => linesChanged(name) || mixChanged(name) || differs(name, 'look') || differs(name, 'lights');
const dirty = () => now !== null && (promptChanged() || [...now.faces.keys()].some(faceChanged));

function show(text, state) {
  message.className = 'message ' + (state || '');
  message.textContent = text;
}

function buildList() {
  const item = (name, text, icon) => {
    const button = el('button', { type: 'button', onclick: () => open(name) });
    button.name_ = name;
    button.append(icon, el('span', {}, text), el('small'));
    return button;
  };
  const lines3 = (d) => {
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    svg.setAttribute('viewBox', '0 0 40 40');
    svg.setAttribute('aria-hidden', 'true');
    svg.innerHTML = `<path d="${d}" stroke="currentColor" stroke-width="2.5"/>`;
    return svg;
  };
  $('faces').replaceChildren(
    item(null, 'Carácter', lines3('M9 13H31M9 20H31M9 27H22')),
    ...[...now.faces.keys()].map((name) => item(name, title(name), el('canvas', { width: 80, height: 80, ariaHidden: 'true' }))),
    item(NEW, 'Cara nueva', lines3('M20 10V30M10 20H30')));
}

function render() {
  const changed = dirty();
  for (const button of $('faces').children) {
    const name = button.name_;
    const face = now.faces.get(name);
    button.setAttribute('aria-pressed', String(name === openName));
    button.classList.toggle('changed', name === null ? promptChanged() : !!face && faceChanged(name));
    if (!face) continue;
    button.querySelector('small').textContent = sentences(face.lines).length;
    drawFace(button.querySelector('canvas'), face.look, null, { open: 1, x: 0, now: 0 });
  }
  $('save').disabled = $('revert').disabled = busy || !changed;
  for (const box of document.querySelectorAll('main textarea, main input, main select, #add-file, #remove, #try')) box.disabled = busy;

  const used = bytes(now.prompt.trim());
  const count = $('prompt-count');
  count.className = 'hint' + (used > MAX_PROMPT ? ' error' : '');
  count.textContent = used > MAX_PROMPT
    ? `Es muy largo: sobran unas ${used - MAX_PROMPT} letras.`
    : `Ocupa ${used} de ${MAX_PROMPT}. Va con cada pregunta: uno corto responde antes y gasta menos.` +
      (config && !config.brain.api_key_set ? ' Este buddy no tiene clave de API, así que por ahora no lo usa.' : '');
  $('prompt-original').hidden = busy || !original || original.prompt === now.prompt;
  if (!now.faces.has(openName)) return;

  const own = sentences(now.faces.get(openName).lines);
  const long = own.filter((s) => bytes(s) > MAX_LINE).length;
  $('lines-count').className = 'hint' + (long ? ' error' : '');
  $('lines-count').textContent = long
    ? plural(long, 'frase no cabe', 'frases no caben') + ` en la pantalla. El máximo son ${MAX_LINE} letras.`
    : own.length ? plural(own.length, 'frase.', 'frases.')
    : openName === 'neutral' ? 'Esta cara necesita al menos una frase: las demás usan las suyas cuando no tienen.'
    : 'Sin frases propias, dice las de la cara normal.';
  const first = original && original.faces.get(openName);
  const face = now.faces.get(openName);
  $('lines-original').hidden = busy || !first || first.lines === tidy(face.lines);
  $('look-original').hidden = busy || !first ||
    JSON.stringify([first.look, first.lights]) === JSON.stringify([face.look, face.lights]);
  $('remove').hidden = openName === 'neutral';
  renderFields();
}

// ===== the controls of a face =====

// [key, label, what it is, when it makes sense]. What it is: a range, 'color',
// 'check' or the words there are.
const LOOK = [
  ['Ojos', [
    ['count', 'Cuántos', [[2, 'Dos'], [1, 'Uno, cíclope']]],
    ['shape', 'Forma', [['round', 'Redondeada'], ['heart', 'Corazón'], ['star', 'Estrella'], ['cross', 'Equis'], ['arc', 'Arco']]],
    ['width', 'Ancho', [8, 60]],
    ['height', 'Alto', [8, 60]],
    ['corner', 'Redondez', [0, 50], (f) => f.shape === 'round'],
    ['gap', 'Separación', [20, 80], (f) => f.count === 2],
    ['second', 'El otro ojo', [30, 160], (f) => f.count === 2],
    ['tilt', 'Inclinación', [-40, 40], (f) => f.count === 2],
    ['y', 'Altura', [50, -50]],
  ]],
  ['Color', [
    ['fill', 'Relleno', [['shade', 'Un color'], ['two', 'Dos colores'], ['rainbow', 'Arcoíris']]],
    ['color', 'Color', 'color', (f) => f.fill !== 'rainbow'],
    ['color2', 'Segundo', 'color', (f) => f.fill === 'two'],
    ['flow', 'Se mueve', 'check', (f) => f.fill === 'rainbow'],
  ]],
  ['Párpados', [
    ['openness', 'Abiertos', [10, 100]],
    ['lift', 'El de abajo', [0, 30], (f) => !['cross', 'arc'].includes(f.shape)],
    ['brow', 'Ceño', [[0, 'Ninguno'], [1, 'Enojado'], [-1, 'Triste']], (f) => !['cross', 'arc'].includes(f.shape)],
    ['blink_ms', 'Parpadea cada', [1000, 10000, 200], null, (v) => (v / 1000).toFixed(1) + ' s'],
  ]],
  ['Detalles', [
    ['pupil', 'Pupilas', [['none', 'Sin pupilas'], ['round', 'Redondas'], ['slit', 'De gato'], ['shine', 'Con brillo']],
      (f) => !['cross', 'arc'].includes(f.shape)],
    ['pupil_size', 'Tamaño', [15, 85], (f) => f.pupil !== 'none' && !['cross', 'arc'].includes(f.shape)],
    ['mouth', 'Boca', [['none', 'Sin boca'], ['smile', 'Sonrisa'], ['sad', 'Triste'], ['flat', 'Recta'],
      ['open', 'Abierta'], ['cat', 'De gato'], ['teeth', 'Con dientes']]],
    ['cheeks', 'Mejillas', 'check'],
  ]],
];
const own = (f) => f.lights !== null;
const lit = (f) => own(f) && f.lights.anim !== 'off';
const LAMPS = [
  ['anim', 'Movimiento', [['breathe', 'Respira'], ['pulse', 'Late'], ['spin', 'Da vueltas'], ['flow', 'Los colores giran'],
    ['solid', 'Quieta'], ['off', 'Apagada']], own],
  ['period_ms', 'Duración', [200, 10000, 100], (f) => lit(f) && f.lights.anim !== 'solid', (v) => (v / 1000).toFixed(1) + ' s'],
  ['floor', 'Brillo mínimo', [0, 1, 0.01], (f) => own(f) && ['breathe', 'pulse'].includes(f.lights.anim), (v) => Math.round(v * 100) + ' %'],
  ['dir', 'Sentido', [['cw', 'Como el reloj'], ['ccw', 'Al revés']], (f) => own(f) && ['spin', 'flow'].includes(f.lights.anim)],
  ['spread', 'Repartidos', 'check', (f) => lit(f) && f.lights.anim !== 'flow' && f.lights.colors.length > 1],
];
const fields = [];   // { row, input, output, key, from, when, say }

function field(from, [key, label, kind, when, say]) {
  const id = 'f-' + key;
  const words = Array.isArray(kind) && Array.isArray(kind[0]);
  const input = words
    ? el('select', { id }, ...kind.map(([value, text]) => el('option', { value }, text)))
    : el('input', { id, type: Array.isArray(kind) ? 'range' : kind === 'check' ? 'checkbox' : 'color' });
  // Higher on the screen is a smaller number, and a slider goes up to the right.
  const flip = Array.isArray(kind) && !words && kind[0] > kind[1] ? -1 : 1;
  if (Array.isArray(kind) && !words) {
    [input.min, input.max, input.step] = [kind[0] * flip, kind[1] * flip, kind[2] || 1];
  }
  const output = el('output', { htmlFor: id });
  const row = el('div', { className: 'field' }, el('label', { htmlFor: id }, label), input, output);
  input.addEventListener('input', () => {
    const to = from(now.faces.get(openName));
    if (input.type === 'checkbox') to[key] = input.checked;
    else to[key] = typeof to[key] === 'number' ? Number(input.value) * flip : input.value;
    edited();
  });
  fields.push({
    row, when,
    show(face) {
      const value = from(face)[key];
      if (input.type === 'checkbox') input.checked = value;
      else input.value = typeof value === 'number' && !words ? value * flip : value;
      output.textContent = input.type !== 'range' ? '' : say ? say(value) : value * flip;
    },
  });
  return row;
}

const lampColors = el('div', { className: 'colors' });
const lampChoice = el('select', { id: 'f-mood' });

function buildFields() {
  $('look').replaceChildren(...LOOK.map(([legend, all]) =>
    el('fieldset', {}, el('legend', {}, legend), ...all.map((f) => field((face) => face.look, f)))));
  const colors = el('div', { className: 'field', role: 'group', ariaLabel: 'Colores' }, el('span', {}, 'Colores'), lampColors);
  $('lights').replaceChildren(el('fieldset', {},
    el('div', { className: 'field' }, el('label', { htmlFor: 'f-mood' }, 'Luces'), lampChoice),
    ...LAMPS.map((f) => field((face) => face.lights || lightsOf(face), f)), colors));
  fields.push({ row: colors, when: lit, show: showColors });
  lampChoice.addEventListener('change', () => {
    const face = now.faces.get(openName);
    if (lampChoice.value === ownMood(openName)) face.lights = lightsOf(face);   // starting from the ones it had
    else face.lights = null;
    face.look.mood = lampChoice.value;
    edited();
  });
}

function showColors(face) {
  const { colors } = face.lights || { colors: [] };
  if (lampColors.children.length !== colors.length + 1 + (colors.length > 0)) {
    const button = (text, onclick) => el('button', { type: 'button', onclick }, text);
    lampColors.replaceChildren(...colors.map((color, i) => {
      const input = el('input', { type: 'color', ariaLabel: 'Color ' + (i + 1) });
      input.addEventListener('input', () => { now.faces.get(openName).lights.colors[i] = input.value; edited(); });
      return input;
    }),
    button(colors.length ? 'Otro' : 'Elegir colores', () => {
      const { lights, look } = now.faces.get(openName);
      lights.colors.push(lights.colors.length ? '#ffffff' : look.color);
      edited();
    }));
    if (colors.length) lampColors.append(button('Quitar', () => { now.faces.get(openName).lights.colors.pop(); edited(); }));
  }
  colors.forEach((color, i) => { lampColors.children[i].value = color; });
  lampColors.children[colors.length].hidden = colors.length >= MAX_COLORS;
}

function renderFields() {
  const face = now.faces.get(openName);
  const names = Object.keys(now.moods).filter((m) => m && !m.startsWith('face:'));
  const label = (m) => { const known = LIGHTS.find(([, n]) => n === m); return known ? known[0] : m; };
  const mood = face.look.mood;
  lampChoice.replaceChildren(
    ...(mood === '' || (!names.includes(mood) && !face.lights) ? [el('option', { value: mood }, 'Las que ya tenga')] : []),
    ...names.map((m) => el('option', { value: m }, label(m)[0].toUpperCase() + label(m).slice(1))),
    el('option', { value: ownMood(openName) }, 'Propias de esta cara'));
  lampChoice.value = mood;
  for (const f of fields) {
    f.row.hidden = !!f.when && !f.when(f.row.closest('#look') ? face.look : face);
    if (!f.row.hidden) f.show(face);
  }
}

function open(name) {
  openName = name;
  const face = now.faces.get(name);
  $('character').hidden = name !== null;
  $('new').hidden = name !== NEW;
  $('face').hidden = !face;
  if (face) {
    $('face-title').textContent = title(name);
    $('face-name').textContent = title(name).toLowerCase() === name ? '' : name;
    lines.value = face.lines;
    lines.scrollTop = 0;
    mix.checked = face.mix;
    lampColors.replaceChildren();
  }
  for (const button of $('tabs').children) {
    button.setAttribute('aria-pressed', String(button.dataset.tab === tab));
    $('tab-' + button.dataset.tab).hidden = button.dataset.tab !== tab;
  }
  render();
  if (name === NEW) $('new-name').focus();
}

function copyOf(pack) {
  return { ...pack, faces: new Map([...pack.faces].map(([name, f]) => [name, copyFace(f)])) };
}

const PROBLEM = {
  offline: 'No se pudo leer la personalidad. Revisa que el buddy esté encendido y en tu misma red.',
  flash: 'El buddy no pudo leer su personalidad de la memoria. Está usando la cara que trae por dentro.',
};

async function load() {
  $('problem').hidden = true;
  let status = 0;
  try {
    const res = await request('/pack', { cache: 'no-store' });
    status = res.status;
    if (!res.ok) throw new Error('HTTP ' + res.status);
    saved = readPack(res.text);
  } catch (err) {
    console.error(err);
    $('problem-text').textContent = status === 500 ? PROBLEM.flash : PROBLEM.offline;
    $('problem').hidden = false;
    return;
  }
  now = copyOf(saved);
  prompt.value = now.prompt;
  buildList();
  show('');
  open(saved.faces.has(openName) ? openName : null);
  if (saved.id === 'zero') {
    original = saved;
  } else {
    // Only for bringing things back: without it the page still works.
    try {
      const res = await request('/pack?id=zero', { cache: 'no-store' });
      if (res.ok) original = readPack(res.text);
    } catch (err) { console.error(err); }
  }
  render();
}

const WRONG = {
  'system_prompt': 'El carácter no puede quedar vacío ni pasar de 1024 letras. Las tildes y la ñ cuentan doble.',
  'lines': 'Esas frases tienen un carácter que no es texto. Bórralo y vuelve a guardar.',
  'lines.long': 'Hay una frase demasiado larga para la pantalla. Las tildes y la ñ cuentan doble.',
  'lines.size': 'Son demasiadas frases para una sola cara.',
  'lines.total': 'Son demasiadas frases: entre todas las caras no caben en la memoria del buddy.',
  'lines.neutral': 'La cara normal necesita al menos una frase: las demás usan las suyas cuando no tienen.',
  'expression': 'El buddy no conoce esta cara. Vuelve a cargar la página.',
  'expression.name': 'El buddy no puede usar ese nombre: es muy largo, tiene signos raros o se parece demasiado al de otra cara.',
  'expression.many': 'Ya son 64 caras, y no caben más.',
  'lights': 'Ya son 64 luces en este pack, y no caben más.',
};

function failure(res) {
  if (res.status === 401) return 'No se guardó: el buddy no sabe si eres tú.';
  if (res.status === 422) return WRONG[res.text] || 'El buddy no entendió el cambio (' + res.text + ').';
  if (res.status === 503) return 'El buddy está ocupado. Espera un momento y vuelve a intentarlo.';
  return 'El buddy no pudo guardarlo en su memoria (error ' + res.status + ').';
}

// One part at a time, so what does not fit is told apart from the rest, which
// is saved. Stops at the first that fails, with it open.
async function save() {
  const was = saved.id;
  const todo = [];
  if (promptChanged()) {
    const text = now.prompt.trim();
    todo.push([null, { system_prompt: text }, () => { saved.prompt = text; }]);
  }
  for (const [name, face] of now.faces) {
    if (!faceChanged(name)) continue;
    const done = { ...copyFace(face), lines: tidy(face.lines) };
    const edit = { expression: name };
    if (linesChanged(name)) edit.lines = done.lines;
    if (mixChanged(name)) edit.use_markov = done.mix;
    if (differs(name, 'look')) edit.face = writeFace(done.look);
    if (done.lights && differs(name, 'lights')) edit.lights = done.lights;
    todo.push([name, edit, () => { saved.faces.set(name, done); }]);
  }
  if (saved === original) saved = copyOf(saved);
  busy = true;
  show('Guardando…');
  render();
  let problem = null;
  for (const [name, edit, done] of todo) {
    try {
      const res = await change('/pack', JSON.stringify(edit));
      if (!res.ok) problem = failure(res);
      else {
        done();
        saved.id = '';   // from here on it is a copy, and its name is the buddy's business
      }
    } catch (err) {
      console.error(err);
      problem = 'El buddy no confirmó el cambio. Revisa la conexión y vuelve a intentarlo.';
    }
    if (problem) {
      busy = false;
      open(name);
      return show(problem, 'error');
    }
  }
  busy = false;
  render();
  show(was === 'zero'
    ? 'Guardado, y el buddy ya lo usa. Ahora tienes tu propia copia de la personalidad: la original sigue intacta.'
    : 'Guardado, y el buddy ya lo usa.');
}

async function tryIt() {
  const face = now.faces.get(openName);
  const wanted = { expression: openName };
  // The text covers the face, so it is only for the sentences.
  let text = '';
  if (tab === 'lines') {
    const at = lines.value.slice(0, lines.selectionStart).split('\n').length - 1;
    text = (lines.value.split('\n')[at] || '').trim() || sentences(lines.value)[0] || '';
    if (bytes(text) > MAX_LINE) return show(WRONG['lines.long'], 'error');
    wanted.text = text;
  }
  if (differs(openName, 'look') || differs(openName, 'lights')) {
    wanted.face = writeFace(face.look);
    if (face.lights) wanted.lights = face.lights;
  }
  $('try').disabled = true;
  try {
    const res = await change('/pack/try', JSON.stringify(wanted));
    if (res.ok) show(text ? 'Míralo en su pantalla: «' + text + '»' : 'Mira la cara en su pantalla.');
    else show(res.status === 401 ? 'No se mostró: el buddy no sabe si eres tú.' : failure(res), 'error');
  } catch (err) {
    console.error(err);
    show('El buddy no responde. Revisa que esté encendido y en tu misma red.', 'error');
  }
  $('try').disabled = false;
}

function create(ev) {
  ev.preventDefault();
  const name = $('new-name').value.trim().normalize('NFC');
  const plain = (n) => n.normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLowerCase();
  let wrong = '';
  if (!name) wrong = 'Ponle un nombre.';
  // The sentences go in a file with this name.
  else if (/[^\p{Script=Latin}0-9 _-]/u.test(name) || bytes(name) > 40) wrong = 'Usa solo letras, números, espacios y guiones, y que no sea muy largo.';
  else if ([...now.faces.keys()].some((n) => plain(n) === plain(name))) wrong = 'Ya hay una cara con ese nombre.';
  $('new-error').textContent = wrong;
  if (wrong) return;
  const face = copyFace(now.faces.get('neutral'));
  if (face.lights) face.look.mood = ownMood(name);
  now.faces.set(name, { ...face, lines: '' });
  $('new-name').value = '';
  tab = 'look';
  buildList();
  open(name);
  let used = 0;
  for (const n of now.faces.keys()) used += bytes(n) + 3;
  show('Falta guardarla.' + (used > MAX_NAMES
    ? ' Ya son muchas caras para Claude: no podrá elegir las últimas, aunque los reflejos sí.' : ''));
}

async function remove() {
  const name = openName;
  if (!confirm('¿Borrar la cara «' + title(name) + '» y sus frases? Los reflejos que la usen dejarán de cambiar la cara.')) return;
  if (!isNew(name)) {
    busy = true;
    render();
    let problem = '';
    try {
      const res = await change('/pack', JSON.stringify({ expression: name, remove: true }));
      if (!res.ok) problem = failure(res);
    } catch (err) {
      console.error(err);
      problem = 'El buddy no confirmó el cambio. Revisa la conexión y vuelve a intentarlo.';
    }
    busy = false;
    if (problem) {
      render();
      return show(problem, 'error');
    }
    if (saved === original) saved = copyOf(saved);
    saved.id = '';
    saved.faces.delete(name);
  }
  now.faces.delete(name);
  buildList();
  open('neutral');
  show('Cara borrada.');
}

// From Windows a .txt can still come in its old encoding.
function decode(buffer) {
  try {
    return new TextDecoder('utf-8', { fatal: true }).decode(buffer);
  } catch (err) {
    return new TextDecoder('windows-1252').decode(buffer);
  }
}

async function addFiles(files) {
  const name = openName;
  const face = now.faces.get(name);
  let found = [];
  for (const file of files) {
    if (file.size > MAX_FILE) return show('«' + file.name + '» es demasiado grande: caben 64 KB por cara.', 'error');
    const text = decode(await file.arrayBuffer());
    if (/[\u0000-\u0008\u000e-\u001f]/.test(text)) return show('«' + file.name + '» no es un archivo de texto. Guárdalo como .txt.', 'error');
    found = found.concat(sentences(text.replace(/\r\n?/g, '\n')));
  }
  const all = new Set(sentences(face.lines));
  const before = all.size;
  found.forEach((s) => all.add(s));
  const added = all.size - before;
  face.lines = [...all].join('\n');
  if (openName === name) open(name);
  lines.scrollTop = lines.scrollHeight;
  const repeated = found.length - added;
  show(!found.length ? 'Ese archivo no tiene frases.'
    : (added ? plural(added, 'frase agregada', 'frases agregadas') + ', sin guardar todavía.' : 'No hay ninguna nueva.') +
      (repeated ? ' ' + plural(repeated, 'ya estaba.', 'ya estaban.') : ''));
}

// What was said about the last change is not about this one.
function edited() {
  show('');
  render();
}

prompt.addEventListener('input', () => { now.prompt = prompt.value; edited(); });
lines.addEventListener('input', () => { now.faces.get(openName).lines = lines.value; edited(); });
mix.addEventListener('change', () => { now.faces.get(openName).mix = mix.checked; edited(); });
$('prompt-original').addEventListener('click', () => {
  now.prompt = prompt.value = original.prompt;
  render();
  show('Este es el carácter original.' + (promptChanged() ? ' Falta guardarlo.' : ''));
});
$('lines-original').addEventListener('click', () => {
  const { lines: text, mix: mixed } = original.faces.get(openName);
  Object.assign(now.faces.get(openName), { lines: text, mix: mixed });
  open(openName);
  show('Estas son las frases originales.' + (linesChanged(openName) ? ' Falta guardarlas.' : ''));
});
$('look-original').addEventListener('click', () => {
  const { look, lights } = copyFace(original.faces.get(openName));
  Object.assign(now.faces.get(openName), { look, lights });
  open(openName);
  show('Esta es la cara original.' + (faceChanged(openName) ? ' Falta guardarla.' : ''));
});
$('remove').addEventListener('click', remove);
$('new').addEventListener('submit', create);
$('tabs').addEventListener('click', (ev) => {
  if (!ev.target.dataset.tab) return;
  tab = ev.target.dataset.tab;
  open(openName);
});
$('add-file').addEventListener('click', () => $('file').click());
$('file').addEventListener('change', async (ev) => {
  await addFiles([...ev.target.files]);
  ev.target.value = '';   // or the same file again would not be a change
});
$('try').addEventListener('click', tryIt);
$('save').addEventListener('click', save);
$('retry').addEventListener('click', load);
$('revert').addEventListener('click', () => {
  if (!confirm('¿Descartar los cambios y volver a lo que tiene el buddy?')) return;
  now = copyOf(saved);
  prompt.value = now.prompt;
  buildList();
  open(now.faces.has(openName) ? openName : null);
  show('');
});

// Dropped anywhere on the page: beside the box, the browser would open the file
// and leave with what is not saved.
const withFiles = (ev) => ev.dataTransfer && [...ev.dataTransfer.types].includes('Files');
document.addEventListener('dragover', (ev) => {
  if (!withFiles(ev)) return;
  ev.preventDefault();
  $('face').classList.add('dropping');
});
document.addEventListener('dragleave', (ev) => {
  if (!ev.relatedTarget) $('face').classList.remove('dropping');
});
document.addEventListener('drop', (ev) => {
  if (!withFiles(ev)) return;
  ev.preventDefault();
  $('face').classList.remove('dropping');
  if (now === null || busy) return;
  if (!now.faces.has(openName)) return show('Abre primero la cara que va a decir esas frases.', 'error');
  tab = 'lines';
  addFiles([...ev.dataTransfer.files]);
});

document.addEventListener('config', () => { if (now) render(); });
window.addEventListener('beforeunload', (ev) => {
  if (!dirty()) return;
  ev.preventDefault();
  ev.returnValue = '';   // older Chrome ignores preventDefault() alone
});

buildFields();
animate($('screen'), () => {
  const face = now && now.faces.get(openName);
  return face ? { face: face.look, lights: lightsOf(face) } : null;
});
loadConfig().catch(console.error);   // the frame, and whether there is a key
load();
