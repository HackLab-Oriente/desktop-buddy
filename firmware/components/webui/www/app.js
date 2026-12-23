import { loadConfig, request } from './buddy.js';
import { paint } from './berry.js';
import './terminal.js';

const MAX_BYTES = 32 * 1024;   // kMaxScriptBytes in berry_host.h

const script = document.getElementById('script');
const save = document.getElementById('save');
const revert = document.getElementById('revert');
const colours = document.getElementById('paint');
const message = document.getElementById('message');
const tabs = document.querySelectorAll('.views > button');

const editor = document.querySelector('.editor');
const beside = document.getElementById('beside');
const startPanel = document.getElementById('start');

// What the buddy has, or null while that is unknown. Nothing can be saved
// until it is known: the empty box of a failed load would erase the reflexes.
let onBuddy = null;
// A save whose answer never came may still have been written.
let unconfirmed = false;
let busy = false;
let wrongLine = 0;   // from 1, as Berry counts; 0 is none

// The blocks travel in the last line of the script, as a comment: with nothing
// else to store they cannot get lost nor belong to another script. Blocks only
// write Berry, so the line also says which code they wrote: if that is not what
// is above it, somebody edited it by hand and the blocks no longer tell the truth.
const BLOCKS_LINE = /(?:^|\n)# bloques:1:([0-9a-f]{8}):(\{[^\n]*\})\n?$/;
let program = null;      // { code, blocks }: what the blocks last wrote
let savedProgram = null; // the same, of what the buddy has
let blocks = null;       // blocks.js, once somebody opens them
let inBlocks = null;     // the code of what the blocks show

function digest(text) {   // FNV-1a
  let h = 0x811c9dc5;
  for (let i = 0; i < text.length; i++) h = Math.imul(h ^ text.charCodeAt(i), 0x01000193);
  return (h >>> 0).toString(16).padStart(8, '0');
}

function split(text) {
  const at = BLOCKS_LINE.exec(text);
  if (!at) return { code: text, program: null };
  const code = text.slice(0, at.index) + (at.index ? '\n' : '');
  try {
    if (digest(code) === at[1]) return { code, program: { code, blocks: JSON.parse(at[2]) } };
  } catch (err) {
    console.error(err);
  }
  return { code, program: null };
}

const isFromBlocks = () => program !== null && script.value === program.code;

function whole() {
  if (!isFromBlocks()) return script.value;
  return program.code + '# bloques:1:' + digest(program.code) + ':' + JSON.stringify(program.blocks) + '\n';
}

function dirty() {
  return onBuddy !== null && (unconfirmed || script.value !== onBuddy);
}

// Berry says "string:12: what went wrong" when it knows the line.
function showScriptError(text) {
  const at = /^string:(\d+): ([^]*)$/.exec(text);
  const what = at ? 'Error en la línea ' + at[1] + ': ' + at[2]
    : text === 'ran too long' ? 'El código tarda demasiado: puede tener un ciclo que no termina'
    : 'Error: ' + text;
  show('error', what + '. No se guardó y nada cambió en el buddy.');
  if (!at) return;
  const lines = script.value.split('\n');
  const n = Math.max(1, Math.min(Number(at[1]), lines.length));
  const start = lines.slice(0, n - 1).reduce((sum, line) => sum + line.length + 1, 0);
  wrongLine = n;
  repaint();
  script.focus();
  script.setSelectionRange(start, start + lines[n - 1].length);
  const height = script.scrollHeight / lines.length;
  script.scrollTop = Math.max(0, n * height - script.clientHeight / 2);
  script.scrollLeft = 0;
}

function render() {
  script.disabled = onBuddy === null;
  for (const b of tabs) b.disabled = onBuddy === null;
  save.disabled = busy || onBuddy === null;
  revert.disabled = busy || (onBuddy !== null && !dirty());
  revert.textContent = onBuddy === null ? 'Reintentar' : 'Descartar cambios';
}

// One line for everything, next to the buttons it is about.
function show(state, text) {
  message.className = 'message ' + state;
  message.textContent = text;
}

function repaint() {
  if (editor.dataset.view === 'blocks') {
    paint(beside, script.value, wrongLine);
    const wrong = beside.querySelector('.wrong');
    if (wrong) wrong.scrollIntoView({ block: 'nearest' });
  } else {
    paint(colours, script.value, wrongLine);
    follow();
  }
}

// The colours go where the text went.
function follow() {
  colours.style.transform = `translate(${-script.scrollLeft}px, ${-script.scrollTop}px)`;
}

async function load() {
  busy = true;
  onBuddy = null;
  render();
  show('', 'Leyendo los reflejos…');
  try {
    const res = await request('/reflex', { cache: 'no-store' });
    if (!res.ok) throw new Error('HTTP ' + res.status);
    script.value = res.text;   // the box normalises line endings, so read it back
    const read = split(script.value);
    script.value = onBuddy = read.code;
    program = savedProgram = read.program;
    unconfirmed = false;
    show('', 'Sin cambios.');
  } catch (err) {
    console.error(err);
    show('error', 'No se pudieron leer los reflejos. Revisa que el buddy esté encendido y en tu misma red.');
    if (editor.dataset.view === 'blocks') startWith('No se pudieron leer los reflejos del buddy.', false);
  }
  busy = false;
  wrongLine = 0;
  repaint();
  render();
  // Whoever works with blocks finds them open.
  if (onBuddy !== null) await showView(program || editor.dataset.view === 'blocks' ? 'blocks' : 'code');
}

async function upload() {
  const text = script.value;
  const saving = isFromBlocks() ? program : null;
  const body = whole();
  const bytes = new TextEncoder().encode(body).length;
  if (text === '') {
    show('error', 'El código está vacío. Para dejar el buddy sin reflejos, escribe solo un comentario: # vacío');
    return;
  }
  if (bytes > MAX_BYTES) {
    show('error', 'El código pesa ' + Math.ceil(bytes / 1024) + ' KB y el máximo es 32 KB.');
    return;
  }

  if (saving && !savedProgram && dirty() &&
      !confirm('El buddy tiene reflejos escritos a mano. ¿Reemplazarlos por los de estos bloques?')) return;

  busy = true;
  wrongLine = 0;
  repaint();
  render();
  show('', 'Probando el código…');
  try {
    const res = await request('/reflex', {
      method: 'POST',
      // Not JSON: a type that forces a CORS preflight, see content_type_ok().
      headers: { 'Content-Type': 'application/json' },
      body,
    });
    if (res.ok) {
      onBuddy = text;
      savedProgram = saving;
      unconfirmed = false;
      show('', 'Guardado. El buddy ya usa estos reflejos.' + (dirty() ? ' Lo que escribiste después está sin guardar.' : ''));
    } else if (res.status === 422) {
      showScriptError(res.text);
    } else if (res.status === 503 && res.text === 'restarting') {
      show('error', 'Los reflejos anteriores se trabaron. El buddy se está reiniciando sin ellos: espera un minuto y vuelve a guardar.');
    } else if (res.status === 503) {
      show('error', 'El buddy está ocupado y no aplicó los cambios. Intenta otra vez en unos segundos.');
    } else {
      console.error(res.status, res.text);
      show('error', 'El buddy no pudo guardar los cambios (error ' + res.status + '). Tu código sigue aquí.');
    }
  } catch (err) {
    console.error(err);
    unconfirmed = true;
    show('error', 'El buddy no confirmó que guardó. Tu código sigue aquí: revisa la conexión y vuelve a guardar.');
  }
  busy = false;
  render();
}

function edited() {
  if (!busy) show('', dirty() ? 'Cambios sin guardar.' : 'Sin cambios.');
  wrongLine = 0;
  repaint();
  render();
}

// ---- Code or blocks: two views of the same reflexes -------------------------

function setView(view) {
  if (blocks) blocks.putAway();
  editor.dataset.view = view;
  for (const b of tabs) b.setAttribute('aria-pressed', b.dataset.view === view);
  document.getElementById('tools').hidden = view !== 'blocks' || !startPanel.hidden;
  repaint();
  if (view === 'blocks' && blocks) blocks.resize();
}

// Instead of the blocks: with something to choose, or only to say something.
function startWith(text, choose) {
  document.getElementById('start-text').textContent = text;
  document.getElementById('start-with').hidden = !choose;
  startPanel.hidden = text === '';
  setView(editor.dataset.view);
}

// `open` puts something in them once they are here.
async function openBlocks(open) {
  startWith('Cargando los bloques…', false);
  try {
    if (!blocks) {
      const module = await import('./blocks.js');
      await module.start(document.getElementById('blocks'), (code, made) => {
        // Hidden, they cannot be what changed: the text could be ahead.
        if (editor.dataset.view !== 'blocks') return;
        program = { code, blocks: made };
        inBlocks = code;
        if (script.value === code) return;
        script.value = code;
        edited();
      });
      blocks = module;
    }
    startWith('', false);
    open();
  } catch (err) {
    console.error(err);
    inBlocks = null;
    startWith('No se pudieron abrir los bloques. Tu código sigue en la otra pestaña.', false);
  }
}

async function showView(view) {
  setView(view);
  if (view === 'code') return;
  if (isFromBlocks() && program.code === inBlocks) {
    startWith('', false);   // they are there already, with what can be undone
  } else if (isFromBlocks()) {
    const { blocks: made } = program;
    await openBlocks(() => blocks.openProgram(made, false));
  } else {
    startWith('Estos reflejos están escritos a mano y los bloques no saben leerlos. ' +
      'Puedes empezar otros con bloques: nada cambia en el buddy hasta que guardes.', true);
  }
}

for (const b of tabs) {
  b.addEventListener('click', () => {
    const view = b.dataset.view;
    if (view === editor.dataset.view) return;
    if (view === 'blocks' && program && !isFromBlocks()) {
      if (!confirm('Cambiaste el código a mano y los bloques no saben leer esos cambios. ' +
        '¿Volver a los bloques y perderlos?')) return;
      script.value = program.code;
      edited();
    }
    showView(view);
  });
}

document.getElementById('start-with').addEventListener('click', (ev) => {
  const name = ev.target.value;
  if (name) openBlocks(() => blocks.openExample(name, false));
});
document.getElementById('example').addEventListener('change', (ev) => {
  blocks.openExample(ev.target.value, true);
  ev.target.value = '';
});
document.getElementById('undo').addEventListener('click', () => blocks.undo());
document.getElementById('redo').addEventListener('click', () => blocks.redo());

script.addEventListener('input', edited);

script.addEventListener('scroll', follow);

save.addEventListener('click', upload);

revert.addEventListener('click', () => {
  if (dirty() && !confirm('¿Descartar los cambios y volver a lo que tiene el buddy?')) return;
  load();
});

window.addEventListener('beforeunload', (ev) => {
  if (!dirty()) return;
  ev.preventDefault();
  ev.returnValue = '';   // older Chrome ignores preventDefault() alone
});

loadConfig().catch(console.error);   // only for the frame: load() says what is wrong
load();
