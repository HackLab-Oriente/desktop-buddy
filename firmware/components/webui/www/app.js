import { loadConfig, request } from './buddy.js';
import { paint } from './berry.js';
import './terminal.js';

const MAX_BYTES = 32 * 1024;   // kMaxScriptBytes in berry_host.h

const script = document.getElementById('script');
const save = document.getElementById('save');
const revert = document.getElementById('revert');
const colours = document.getElementById('paint');
const message = document.getElementById('message');

// What the buddy has, or null while that is unknown. Nothing can be saved
// until it is known: the empty box of a failed load would erase the reflexes.
let onBuddy = null;
// A save whose answer never came may still have been written.
let unconfirmed = false;
let busy = false;
let wrongLine = 0;   // from 1, as Berry counts; 0 is none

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
  paint(colours, script.value, wrongLine);
  follow();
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
    script.value = res.text;
    unconfirmed = false;
    onBuddy = script.value;   // read back: the box normalises line endings
    show('', 'Sin cambios.');
  } catch (err) {
    console.error(err);
    show('error', 'No se pudieron leer los reflejos. Revisa que el buddy esté encendido y en tu misma red.');
  }
  busy = false;
  wrongLine = 0;
  repaint();
  render();
}

async function upload() {
  const text = script.value;
  const bytes = new TextEncoder().encode(text).length;
  if (bytes === 0) {
    show('error', 'El código está vacío. Para dejar el buddy sin reflejos, escribe solo un comentario: # vacío');
    return;
  }
  if (bytes > MAX_BYTES) {
    show('error', 'El código pesa ' + Math.ceil(bytes / 1024) + ' KB y el máximo es 32 KB.');
    return;
  }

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
      body: text,
    });
    if (res.ok) {
      onBuddy = text;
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

script.addEventListener('input', () => {
  if (!busy) show('', dirty() ? 'Cambios sin guardar.' : 'Sin cambios.');
  wrongLine = 0;
  repaint();
  render();
});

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
