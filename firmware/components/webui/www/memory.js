// What the buddy knows about its owner: to read, correct and delete.

import { change, el, loadConfig, openUp, request } from './buddy.js';
import './terminal.js';

const $ = (id) => document.getElementById(id);

let notes = [];
let editing = 0;    // the number of the one that is being corrected
let asking = 0;     // the one that waits for a second tap to be deleted, or 'all'
let busy = false;

const WRONG = {
  text: 'No se guardó: usa una sola línea, de unas 190 letras como máximo. Las tildes cuentan doble.',
  full: 'No se guardó: no cabe nada más. Borra algo primero.',
  id: 'Esa nota ya no estaba.',
  'not saved': 'El buddy no pudo guardarlo. Vuelve a intentarlo.',
};

function say(text, wrong) {
  $('message').className = 'message' + (wrong ? ' error' : '');
  $('message').textContent = text;
}

function show(part) {
  $('closed').hidden = part !== 'closed';
  $('opened').hidden = part !== 'opened';
}

// Not the PIN at once: opening a page should not light up the buddy's screen.
function closed(text, button) {
  $('closed-message').textContent = text;
  $('open').textContent = button;
  show('closed');
}

function draw() {
  $('notes').replaceChildren(...notes.map((note) => note.id === editing ? editor(note) : row(note)));
  if (!notes.length) $('notes').append(el('li', {}, 'Todavía no sabe nada de ti.'));
  $('clear').hidden = !notes.length;
  $('clear').textContent = asking === 'all' ? '¿Borrar todo? Toca otra vez' : 'Borrar todo';
}

function row(note) {
  const sure = asking === note.id;
  return el('li', {}, el('div', {}, note.text),
    el('button', { type: 'button', ariaLabel: 'Cambiar: ' + note.text, onclick: () => edit(note.id) }, 'Cambiar'),
    el('button', { type: 'button', ariaLabel: (sure ? 'Confirmar que se borra: ' : 'Borrar: ') + note.text,
      onclick: () => remove(note.id) }, sure ? '¿Seguro?' : 'Borrar'));
}

function editor(note) {
  const input = el('input', { value: note.text, maxLength: 200, autocomplete: 'off', ariaLabel: 'La nota' });
  const form = el('form', {
    noValidate: true,
    onsubmit: (ev) => {
      ev.preventDefault();
      const text = input.value.trim();
      if (!text) return input.focus();
      send('?id=' + note.id, text, 'Guardado.');
    },
  }, input, el('button', { type: 'submit' }, 'Guardar'), el('button', { type: 'button', onclick: () => edit(0) }, 'Cancelar'));
  return el('li', {}, form);
}

function edit(id) {
  if (busy) return;
  editing = id;
  asking = 0;
  say('');
  draw();
  const input = $('notes').querySelector('input');
  if (input) input.focus();
}

// The first tap asks and the second one does it.
function remove(id) {
  if (busy) return;
  if (asking === id) return send('?id=' + id, '', 'Borrado.');
  asking = id;
  draw();
  const button = id === 'all' ? $('clear')
    : $('notes').children[notes.findIndex((note) => note.id === id)].lastElementChild;
  button.focus();
}

async function send(query, body, done) {
  if (busy) return false;
  busy = true;
  say('Guardando…');
  let saved = false;
  try {
    const res = await change('/notes' + query, body);
    saved = res.ok;
    if (res.status === 401) say('No se guardó: el buddy no sabe si eres tú.', true);
    else if (!res.ok) say(WRONG[res.text] || 'No se guardó (error ' + res.status + ').', true);
    else say(done);
    asking = 0;
    if (res.ok || res.status === 404) {
      editing = 0;
      await read(request);
    }
  } catch (err) {
    console.error(err);
    say(saved ? 'Guardado, pero no se pudo leer la lista otra vez.' : 'El buddy no responde. Revisa la conexión y vuelve a intentarlo.', true);
  }
  busy = false;
  // What is being typed in a note that was refused stays there.
  if (!editing) draw();
  return saved;
}

async function read(how) {
  const res = await how('/notes', { cache: 'no-store' });
  if (res.status === 401) {
    closed('Solo quien cuida al buddy puede ver lo que sabe.', 'Ver la memoria');
    return;
  }
  if (!res.ok) throw new Error('HTTP ' + res.status);
  notes = JSON.parse(res.text);
  draw();
  show('opened');
}

async function load(how) {
  try {
    await loadConfig();
    await read(how);
  } catch (err) {
    console.error(err);
    closed('No se pudo leer la memoria del buddy. Revisa que esté encendido y en tu misma red.', 'Reintentar');
  }
}

$('open').addEventListener('click', () => load(openUp));
$('clear').addEventListener('click', () => remove('all'));
$('add').addEventListener('submit', async (ev) => {
  ev.preventDefault();
  const text = $('text').value.trim();
  if (!text) return $('text').focus();
  if (await send('', text, 'Apuntado.')) $('text').value = '';
});

load(request);
