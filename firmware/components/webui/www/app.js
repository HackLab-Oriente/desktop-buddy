'use strict';

const MAX_BYTES = 64 * 1024;   // kMaxReflexBytes in webui.cpp
const TIMEOUT_MS = 20000;

const script = document.getElementById('script');
const save = document.getElementById('save');
const revert = document.getElementById('revert');
const badge = document.getElementById('badge');
const message = document.getElementById('message');

// What the buddy has, or null while that is unknown. Nothing can be saved
// until it is known: the empty box of a failed load would erase the reflexes.
let onBuddy = null;
let busy = false;

function dirty() {
  return onBuddy !== null && script.value !== onBuddy;
}

function render() {
  script.disabled = onBuddy === null;
  save.disabled = busy || onBuddy === null;
  revert.disabled = busy || (onBuddy !== null && !dirty());
  revert.textContent = onBuddy === null ? 'Reintentar' : 'Descartar cambios';
}

function show(state, label, text) {
  badge.className = 'badge ' + state;
  badge.textContent = label;
  message.className = 'message ' + state;
  message.textContent = text || '';
}

async function load() {
  busy = true;
  onBuddy = null;
  render();
  show('', 'Cargando…');
  try {
    const res = await fetch('/reflex', { cache: 'no-store', signal: AbortSignal.timeout(TIMEOUT_MS) });
    if (!res.ok) throw new Error('HTTP ' + res.status);
    script.value = await res.text();
    onBuddy = script.value;   // read back: the box normalises line endings
    show('ok', 'Listo');
  } catch (err) {
    console.error(err);
    show('error', 'Sin conexión', 'No se pudieron leer los reflejos. Revisa que el buddy esté encendido y en tu misma red.');
  }
  busy = false;
  render();
}

async function upload() {
  const text = script.value;
  const bytes = new TextEncoder().encode(text).length;
  if (bytes === 0) {
    show('error', 'Sin guardar', 'El código está vacío. Para dejar el buddy sin reflejos, escribe solo un comentario: # vacío');
    return;
  }
  if (bytes > MAX_BYTES) {
    show('error', 'Sin guardar', 'El código pesa ' + Math.ceil(bytes / 1024) + ' KB y el máximo es 64 KB.');
    return;
  }

  busy = true;
  render();
  show('', 'Guardando…');
  try {
    const res = await fetch('/reflex', {
      method: 'POST',
      // Not JSON: a type that forces a CORS preflight, see content_type_ok().
      headers: { 'Content-Type': 'application/json' },
      body: text,
      signal: AbortSignal.timeout(TIMEOUT_MS),
    });
    if (res.ok) {
      onBuddy = text;
      // The buddy answers before compiling (#65), so do not claim it worked.
      show('ok', dirty() ? 'Sin guardar' : 'Guardado',
           'Guardado. Esta página no sabe si el código tiene errores: si los tiene, el buddy conserva los reflejos anteriores y el error sale en el log del puerto serie.');
    } else {
      show('error', 'Sin guardar', 'El buddy no guardó los cambios: ' + await res.text());
    }
  } catch (err) {
    console.error(err);
    show('error', 'Sin conexión', 'El buddy no confirmó que guardó. Tu código sigue aquí: revisa la conexión y vuelve a guardar.');
  }
  busy = false;
  render();
}

script.addEventListener('input', () => {
  if (!busy) show('', dirty() ? 'Sin guardar' : 'Listo');
  render();
});

save.addEventListener('click', upload);

revert.addEventListener('click', () => {
  if (dirty() && !confirm('¿Descartar los cambios y volver a lo que tiene el buddy?')) return;
  load();
});

window.addEventListener('beforeunload', (ev) => {
  if (dirty()) ev.preventDefault();
});

load();
