// The personality page: who the buddy is, and what it says with each face. The buddy keeps the
// pack; this page changes a copy of it and sends only what is different.

import { FACES } from './blockdefs.js';
import { change, config, el, loadConfig, request } from './buddy.js';
import './terminal.js';

const MAX_PROMPT = 1024;
const MAX_LINE = 120;
const MAX_FILE = 64 * 1024;

const $ = (id) => document.getElementById(id);
const prompt = $('prompt');
const lines = $('lines');
const mix = $('mix');
const message = $('message');

let saved = null;      // { id, prompt, faces: Map(name -> { eye, color, ring, lines, mix }) }
let original = null;   // the same, of the one that came with the firmware
let now = null;        // { prompt, faces: Map(name -> { lines, mix }) }, as they are typed
let openName = null;   // the open face, or null for the character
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

function readPack(json) {
  const sent = JSON.parse(json);
  const manifest = JSON.parse(sent.manifest);
  let map = {};
  try { map = JSON.parse(sent.expressions); } catch (err) { console.error(err); }   // it keeps its built-in faces
  const faces = new Map();
  for (const [name, text] of Object.entries(sent.lines)) {
    const face = map[name] || {};
    const mood = (manifest.moods || {})[face.mood] || {};
    const color = /^#[0-9a-f]{6}$/i.test(face.color) ? face.color : '#00beff';
    faces.set(name, {
      eye: { width: 26, height: 30, openness: 100, lift: 0, brow: 0, ...face.eye },
      color,
      ring: mood.anim === 'off' ? null : mood.colors || [color],
      lines: tidy(text),
      mix: face.use_markov === true,
    });
  }
  return { id: sent.id, prompt: (manifest.brain || {}).system_prompt || '', faces };
}

// The eyes as round_face.cpp draws them, in the panel's 240 pixels.
function drawEyes({ eye, color }, id) {
  const scale = 2.6;
  const w = eye.width * scale;
  const h = Math.max(6, eye.height * scale * eye.openness / 100);
  const top = 120 - h / 2;
  const bottom = 120 + h / 2 - eye.lift * scale;
  const dark = '#' + [1, 3, 5].map((i) => Math.round(parseInt(color.slice(i, i + 2), 16) * 0.45)
    .toString(16).padStart(2, '0')).join('');
  const one = (side) => {
    const x = 120 + (side ? 42 : -42) - w / 2;
    const slant = eye.brow ? h * 0.24 : 0;
    const right = (eye.brow > 0) === (side === 0);   // which end of the lid is lower
    const lid = [top + (right ? 0 : slant), top + (right ? slant : 0)];
    return `<clipPath id="${id}${side}"><path d="M${x} ${lid[0]}L${x + w} ${lid[1]}V${bottom}H${x}z"/></clipPath>` +
      `<rect x="${x}" y="${top}" width="${w}" height="${h}" rx="${Math.min(w * 0.42, h / 2)}" ` +
      `fill="url(#${id}g)" clip-path="url(#${id}${side})"/>`;
  };
  return `<linearGradient id="${id}g" x1="0" x2="0" y1="0" y2="1"><stop stop-color="${color}"/>` +
    `<stop offset="1" stop-color="${dark}"/></linearGradient>` + one(0) + one(1);
}

function drawScreen(face) {
  const around = 2 * Math.PI * 131;
  const ring = (face.ring || ['#566065']).filter((c) => /^#[0-9a-f]{6}$/i.test(c));
  const part = around / 12 / Math.max(1, ring.length);
  $('screen').innerHTML = ring.map((color, i) =>
    `<circle cx="140" cy="140" r="131" fill="none" stroke="${color}" stroke-width="8" ` +
    `stroke-dasharray="${part - 5} ${around / 12 - part + 5}" stroke-dashoffset="${-i * part}" ` +
    `opacity="${face.ring ? 1 : 0.35}"/>`).join('') +
    '<circle cx="140" cy="140" r="120" fill="#101214"/>' +
    `<g transform="translate(20 20)">${drawEyes(face, 'big')}</g>`;
}

const promptChanged = () => now.prompt.trim() !== saved.prompt.trim();
const linesChanged = (name) => tidy(now.faces.get(name).lines) !== saved.faces.get(name).lines;
const mixChanged = (name) => now.faces.get(name).mix !== saved.faces.get(name).mix;
const faceChanged = (name) => linesChanged(name) || mixChanged(name);
const dirty = () => now !== null && (promptChanged() || [...now.faces.keys()].some(faceChanged));

function show(text, state) {
  message.className = 'message ' + (state || '');
  message.textContent = text;
}

function buildList() {
  const item = (name, text, icon) => {
    const button = el('button', { type: 'button', onclick: () => open(name) });
    button.dataset.name = name === null ? '' : name;
    button.innerHTML = `<svg viewBox="40 56 160 128" aria-hidden="true">${icon}</svg>`;
    button.append(el('span', {}, text), el('small'));
    return button;
  };
  $('faces').replaceChildren(
    item(null, 'Carácter', '<path d="M62 84H178M62 120H178M62 156H130" stroke="#e4e8e9" stroke-width="9"/>'),
    ...[...saved.faces].map(([name, face], i) => item(name, title(name), drawEyes(face, 'f' + i))));
}

function render() {
  const changed = dirty();
  for (const button of $('faces').children) {
    const name = button.dataset.name || null;
    button.setAttribute('aria-pressed', String(name === openName));
    button.classList.toggle('changed', name === null ? promptChanged() : faceChanged(name));
    button.querySelector('small').textContent = name === null ? '' : sentences(now.faces.get(name).lines).length;
  }
  $('save').disabled = $('revert').disabled = busy || !changed;
  for (const box of [prompt, lines, mix, $('add-file')]) box.disabled = busy;

  const used = bytes(now.prompt.trim());
  const count = $('prompt-count');
  count.className = 'hint' + (used > MAX_PROMPT ? ' error' : '');
  count.textContent = used > MAX_PROMPT
    ? `Es muy largo: sobran unas ${used - MAX_PROMPT} letras.`
    : `Ocupa ${used} de ${MAX_PROMPT}. Va con cada pregunta: uno corto responde antes y gasta menos.` +
      (config && !config.brain.api_key_set ? ' Este buddy no tiene clave de API, así que por ahora no lo usa.' : '');
  $('prompt-original').hidden = busy || !original || original.prompt === now.prompt;
  if (openName === null) return;

  const own = sentences(now.faces.get(openName).lines);
  const long = own.filter((s) => bytes(s) > MAX_LINE).length;
  $('lines-count').className = 'hint' + (long ? ' error' : '');
  $('lines-count').textContent = long
    ? plural(long, 'frase no cabe', 'frases no caben') + ` en la pantalla. El máximo son ${MAX_LINE} letras.`
    : own.length ? plural(own.length, 'frase.', 'frases.')
    : openName === 'neutral' ? 'Esta cara necesita al menos una frase: las demás usan las suyas cuando no tienen.'
    : 'Sin frases propias, dice las de la cara normal.';
  const first = original && original.faces.get(openName);
  $('lines-original').hidden = busy || !first || first.lines === tidy(now.faces.get(openName).lines);
}

function open(name) {
  openName = name;
  $('character').hidden = name !== null;
  $('face').hidden = name === null;
  if (name !== null) {
    $('face-title').textContent = title(name);
    $('face-name').textContent = title(name).toLowerCase() === name ? '' : name;
    lines.value = now.faces.get(name).lines;
    lines.scrollTop = 0;
    mix.checked = now.faces.get(name).mix;
    drawScreen(saved.faces.get(name));
  }
  render();
}

function copyOf(pack) {
  return {
    prompt: pack.prompt,
    faces: new Map([...pack.faces].map(([name, f]) => [name, { lines: f.lines, mix: f.mix }])),
  };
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
    const { mix: mixed } = face;
    const text = tidy(face.lines);
    const edit = { expression: name };
    if (linesChanged(name)) edit.lines = text;
    if (mixChanged(name)) edit.use_markov = mixed;
    todo.push([name, edit, () => { Object.assign(saved.faces.get(name), { lines: text, mix: mixed }); }]);
  }
  if (saved === original) saved = { ...saved, faces: new Map([...saved.faces].map(([n, f]) => [n, { ...f }])) };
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
  const at = lines.value.slice(0, lines.selectionStart).split('\n').length - 1;
  const text = (lines.value.split('\n')[at] || '').trim() || sentences(lines.value)[0] || '';
  if (bytes(text) > MAX_LINE) return show(WRONG['lines.long'], 'error');
  $('try').disabled = true;
  try {
    const res = await change('/pack/try', JSON.stringify({ expression: openName, text }));
    if (res.ok) show(text ? 'Míralo en su pantalla: «' + text + '»' : 'Mira la cara en su pantalla.');
    else show(res.status === 401 ? 'No se mostró: el buddy no sabe si eres tú.' : failure(res), 'error');
  } catch (err) {
    console.error(err);
    show('El buddy no responde. Revisa que esté encendido y en tu misma red.', 'error');
  }
  $('try').disabled = false;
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
  now.faces.set(openName, { lines: text, mix: mixed });
  open(openName);
  show('Estas son las frases originales.' + (faceChanged(openName) ? ' Falta guardarlas.' : ''));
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
  open(openName);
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
  if (openName === null) return show('Abre primero la cara que va a decir esas frases.', 'error');
  addFiles([...ev.dataTransfer.files]);
});

document.addEventListener('config', () => { if (now) render(); });
window.addEventListener('beforeunload', (ev) => {
  if (!dirty()) return;
  ev.preventDefault();
  ev.returnValue = '';   // older Chrome ignores preventDefault() alone
});

loadConfig().catch(console.error);   // the frame, and whether there is a key
load();
