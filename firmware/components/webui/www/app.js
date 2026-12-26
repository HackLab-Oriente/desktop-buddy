import { change, config, loadConfig, request } from './buddy.js';
import { paint } from './berry.js';
import { join, split } from './program.js';
import './terminal.js';

const NO_SCRIPT = '# no script yet\n';   // what /reflex says when there is none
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
let pack = '';   // whose reflexes these are
// A save whose answer never came may still have been written.
let unconfirmed = false;
let busy = false;
let wrongLine = 0;   // from 1, as Berry counts; 0 is none

let program = null;      // what the blocks last wrote, as split() gives it
let savedProgram = null; // the same, of what the buddy has
let blocks = null;       // blocks.js, once somebody opens them
let inBlocks = null;     // the code of what the blocks show; null is none
let live = false;        // in sight and showing this code: what changes in them counts
let opening = 0;         // one more each time, so that a slow one knows it is late

const isFromBlocks = () => program !== null && script.value === program.code;
const whole = () => (isFromBlocks() ? join(program) : script.value);

// To compare two programs. Not in it: where each block is, as moving one is
// nothing to save, nor their order, which undoing does not bring back.
function inside(p) {
  if (!p || !p.blocks) return null;
  const { blocks: { blocks: loose = [] } = {}, variables = [] } = p.blocks;
  const text = (v) => JSON.stringify(v, (key, it) => (key === 'x' || key === 'y' ? undefined : it));
  return [...loose, ...variables].map(text).sort().join('\n');
}

function dirty() {
  return onBuddy !== null && (unconfirmed || script.value !== onBuddy ||
    (isFromBlocks() && inside(program) !== inside(savedProgram)));   // loose blocks write nothing
}

// Berry says "string:12: what went wrong" when it knows the line.
function showScriptError(text) {
  const at = /^string:(\d+): ([^]*)$/.exec(text);
  const what = /too deeply nested/.test(text) ? 'Hay demasiadas cosas una dentro de otra' + (at ? ' en la línea ' + at[1] : '')
    : at ? 'Error en la línea ' + at[1] + ': ' + at[2]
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
  live = false;
  inBlocks = null;
  opening++;
  render();
  show('', 'Leyendo los reflejos…');
  try {
    // First: if the buddy changes its pack in between, saving is refused.
    await loadConfig();
    pack = config.pack.active;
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
    if (editor.dataset.view === 'blocks') cover('No se pudieron leer los reflejos del buddy.');
  }
  busy = false;
  wrongLine = 0;
  repaint();
  render();
  if (onBuddy === null) return;
  // Whoever works with blocks finds them open. If they do not open, the code.
  if (!program) await showView(editor.dataset.view);
  else if (await showView('blocks') === false) {
    showView('code');
    show('error', 'No se pudieron abrir los bloques de estos reflejos. Aquí está su código.');
  }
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
    show('error', (saving ? 'Los bloques y su código pesan ' : 'El código pesa ') + Math.ceil(bytes / 1024) + ' KB y el máximo es 32 KB.');
    return;
  }

  if (!saving && program &&
      !confirm('Cambiaste el código a mano. Si lo guardas así, estos reflejos ya no se abrirán como bloques. ¿Guardar?')) return;
  if (saving && !savedProgram && dirty() && onBuddy !== NO_SCRIPT &&
      !confirm('El buddy tiene reflejos escritos a mano. ¿Reemplazarlos por los de estos bloques?')) return;

  busy = true;
  wrongLine = 0;
  repaint();
  render();
  show('', 'Probando el código…');
  try {
    const res = await change('/reflex?pack=' + pack, body);
    if (res.ok) {
      onBuddy = text;
      savedProgram = saving;
      if (!saving && !isFromBlocks()) program = null;
      unconfirmed = false;
      show('', 'Guardado. El buddy ya usa estos reflejos.' + (dirty() ? ' Lo que escribiste después está sin guardar.' : ''));
      // The first change to the pack that came with the buddy makes a copy.
      loadConfig().then(() => { pack = config.pack.active; }).catch(console.error);
    } else if (res.status === 409) {
      show('error', 'No se guardó: el buddy ya usa otro pack. Copia tu código y vuelve a cargar la página para ver los reflejos de ese pack.');
    } else if (res.status === 422) {
      showScriptError(res.text);
    } else if (res.status === 401) {
      show('error', 'No se guardó: el buddy no sabe si eres tú. Tu código sigue aquí.');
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

// Takes what the blocks say now. They tell of their changes a moment later.
function take() {
  if (!live || !blocks.isReady()) return;
  const code = blocks.getCode();
  program = { code, blocks: blocks.getProgram() };
  inBlocks = code;
  if (script.value !== code) {
    script.value = code;
    repaint();
  }
}

function setView(view) {
  if (blocks) blocks.putAway();   // which ends what was being typed in them
  take();
  live = false;
  opening++;
  editor.dataset.view = view;
  document.getElementById('tools').hidden = true;
  for (const b of tabs) b.setAttribute('aria-pressed', b.dataset.view === view);
  repaint();
}

// Instead of the blocks: with something to choose, or only to say something.
function cover(text, { start = false, anyway = false } = {}) {
  document.getElementById('start-text').textContent = text;
  document.getElementById('start-with').hidden = !start;
  document.getElementById('open-anyway').hidden = !anyway;
  startPanel.hidden = text === '';
  // Covered is not enough: the keyboard would still reach them.
  document.getElementById('blocks').inert = text !== '';
  document.getElementById('tools').hidden = text !== '';
}

function uncover() {
  cover('');
  blocks.resize();
  live = true;
}

// Puts a program in the blocks, and in the code what they write. With `sameAs`,
// only if they write exactly that: the blocks are not to say one thing while the
// buddy does another. True when they are open, null when it is no longer wanted.
async function openBlocks(open, sameAs) {
  const turn = ++opening;
  live = false;
  inBlocks = null;
  cover('Cargando los bloques…');
  try {
    if (!blocks) {
      const module = await import('./blocks.js');
      await module.start(document.getElementById('blocks'), () => {
        if (!live) return;
        take();
        edited();
      });
      blocks = module;
    }
    if (turn !== opening) return null;   // somebody went elsewhere, and may be typing
    open();
  } catch (err) {
    console.error(err);
    if (turn === opening) {
      cover('No se pudieron abrir los bloques. Tu código sigue en la otra pestaña.', { start: program !== null });
      return false;
    }
    return null;
  }
  if (sameAs !== undefined && blocks.getCode() !== sameAs) {
    cover('Estos bloques no escriben el mismo código que tiene el buddy. Si los abres, lo que ellos escriben ' +
      'reemplaza ese código en esta página. Nada cambia en el buddy hasta que guardes.', { anyway: true });
    return false;
  }
  uncover();
  if (sameAs === undefined) {
    take();
    edited();
  } else {
    inBlocks = sameAs;
  }
  return true;
}

// False when it could not show the blocks.
async function showView(view) {
  setView(view);
  if (view === 'code') return true;
  if (isFromBlocks()) {
    if (program.code === inBlocks && blocks.isReady()) {   // they are there already, with what can be undone
      uncover();
      return true;
    }
    const { blocks: made, code } = program;
    if (made) return openBlocks(() => blocks.openProgram(made, false), code);
    cover('Estos bloques son de otra versión del buddy y esta página no sabe abrirlos. ' +
      'Puedes empezar otros: nada cambia en el buddy hasta que guardes.', { start: true });
    return false;
  }
  cover(script.value === NO_SCRIPT ? 'Este buddy todavía no tiene reflejos.'
    : 'Estos reflejos están escritos a mano y los bloques no saben leerlos. ' +
      'Puedes empezar otros con bloques: nada cambia en el buddy hasta que guardes.', { start: true });
  return false;
}

for (const b of tabs) {
  b.addEventListener('click', () => {
    const view = b.dataset.view;
    if (view === editor.dataset.view) return;
    if (view === 'blocks' && program && program.blocks && !isFromBlocks()) {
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
  if (!name) return;
  if (script.value !== onBuddy && !confirm('Tu código tiene cambios sin guardar. ¿Reemplazarlo por bloques y perderlos?')) return;
  openBlocks(() => blocks.openExample(name, false));
});
document.getElementById('open-anyway').addEventListener('click', () => {
  const { blocks: made } = program;
  openBlocks(() => blocks.openProgram(made, false));
});
document.getElementById('example').addEventListener('change', (ev) => {
  blocks.openExample(ev.target.value, true);
  ev.target.value = '';
});
document.getElementById('undo').addEventListener('click', () => blocks.undo());
document.getElementById('redo').addEventListener('click', () => blocks.redo());

script.addEventListener('input', () => {
  // Somebody else's reflexes, or a copy of these, pasted with their blocks.
  const read = split(script.value);
  if (read.program) {
    script.value = read.code;
    program = read.program;
  }
  edited();
});

// Copying all of it takes the blocks too: their line is not in the box.
script.addEventListener('copy', (ev) => {
  if (!isFromBlocks() || script.selectionStart !== 0 || script.selectionEnd !== script.value.length) return;
  ev.clipboardData.setData('text/plain', whole());
  ev.preventDefault();
});

script.addEventListener('scroll', follow);

const wide = document.getElementById('wide');
function setWide(on) {
  document.body.classList.toggle('wide', on);
  wide.setAttribute('aria-pressed', on);
  wide.title = on ? 'Salir de pantalla completa' : 'Pantalla completa';
  if (blocks) blocks.resize();
}
wide.addEventListener('click', () => setWide(!document.body.classList.contains('wide')));
document.addEventListener('keydown', (ev) => {
  // In the text and in the blocks Escape already means something.
  if (ev.key === 'Escape' && (ev.target === document.body || ev.target.closest('.views, .bar, .beside, .start'))) setWide(false);
});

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

load();
