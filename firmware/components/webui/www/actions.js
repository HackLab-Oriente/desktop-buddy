// The clock and the countdowns.

import { change, config, el, loadConfig, request, restarting, saveConfig } from './buddy.js';
import { browserZone, knowsZone, posixRule, zones } from './zone.js';
import './terminal.js';

const $ = (id) => document.getElementById(id);
const FIELDS = ['show', 'zone', 'style', 'format'];
const DAYS = ['dom', 'lun', 'mar', 'mié', 'jue', 'vie', 'sáb'];
const MONTHS = ['ene', 'feb', 'mar', 'abr', 'may', 'jun', 'jul', 'ago', 'sep', 'oct', 'nov', 'dic'];

let shown = null;   // what each field had when it was filled
let busy = false;

// "America/Bogota" as it is read: "Bogota, America" would be stranger than the
// name every other device uses.
const zoneName = (zone) => zone.replace(/_/g, ' ');

function fill() {
  if (!config || busy) return;
  const saved = config.clock;
  const next = { show: saved.show, zone: saved.zone || browserZone(), style: saved.style, format: saved.format };
  $('zone').replaceChildren(...zones(next.zone).map((zone) => el('option', { value: zone }, zoneName(zone))));
  // The terminal, or another page, can change the same: what the owner has not
  // touched follows it.
  const typed = shown && Object.fromEntries(FIELDS.map((id) => [id, $(id).dataset.typed || next[id]]));
  for (const id of FIELDS) {
    $(id).value = (typed || next)[id];
    $(id).disabled = restarting;
  }
  shown = next;
  $('save').disabled = restarting;
  explain();
}

function explain() {
  if (!config) return;
  const zone = $('zone').value;
  $('zone-hint').textContent = !config.clock.zone && zone === browserZone()
    ? 'Tomada de este navegador. Guárdala para que el buddy sepa la hora.'
    : knowsZone(zone) ? '' : 'El buddy la usa, pero este navegador no la conoce.';
  $('preview-hint').textContent = $('show').value === 'never' ? 'El reloj no sale nunca' : 'Así se ve en su pantalla';
  drawClock();
}

// The same as clock_text() in the firmware.
function drawClock() {
  if (!config) return;
  if (!knowsZone($('zone').value)) {   // saved from a newer browser
    for (const part of document.querySelectorAll('.preview text')) part.textContent = '';
    return;
  }
  const parts = new Intl.DateTimeFormat('en-US', {
    timeZone: $('zone').value, hourCycle: 'h23', year: 'numeric', month: 'numeric', day: 'numeric', hour: 'numeric', minute: 'numeric',
  }).formatToParts(new Date());
  const now = Object.fromEntries(parts.map(({ type, value }) => [type, Number(value)]));
  const twelve = $('format').value === '12';
  const weekday = new Date(Date.UTC(now.year, now.month - 1, now.day)).getUTCDay();
  const hour = String(twelve ? now.hour % 12 || 12 : now.hour);
  const minute = String(now.minute).padStart(2, '0');
  const half = !twelve ? '' : now.hour < 12 ? 'a. m.' : 'p. m.';
  const date = `${DAYS[weekday]} ${now.day} ${MONTHS[now.month - 1]}`;
  const text = { time: `${hour}:${minute}`, date: `${date} ${half}`.trim(), hour, minute, half, day: date };
  for (const [part, value] of Object.entries(text)) $('preview-' + part).textContent = value;
  for (const style of ['line', 'stack']) $(style).toggleAttribute('hidden', $('style').value !== style);
}

$('form').addEventListener('change', (ev) => {
  ev.target.dataset.typed = ev.target.value;
  $('message').textContent = '';
  explain();
});

$('form').addEventListener('submit', async (ev) => {
  ev.preventDefault();
  const zone = $('zone').value;
  const clock = { format: $('format').value, style: $('style').value, show: $('show').value };
  if (knowsZone(zone)) Object.assign(clock, { zone, tz: posixRule(zone) });
  busy = true;
  for (const id of [...FIELDS, 'save']) $(id).disabled = true;
  $('message').className = 'message';
  $('message').textContent = 'Guardando…';
  const result = await saveConfig({ clock });
  busy = false;
  if (result.ok) for (const id of FIELDS) delete $(id).dataset.typed;
  $('message').className = 'message' + (result.ok ? '' : ' error');
  $('message').textContent = result.text;
  fill();
});

// ===== the countdowns =====

let timers = null;    // as they came, or null while that is unknown
let readAt = 0;
let cancelling = false;

function length(seconds) {
  const parts = [[Math.floor(seconds / 3600), 'hora'], [Math.floor(seconds / 60) % 60, 'minuto'], [seconds % 60, 'segundo']]
    .filter(([n]) => n).map(([n, unit]) => `${n} ${unit}${n === 1 ? '' : 's'}`);
  return parts.length > 1 ? parts.slice(0, -1).join(', ') + ' y ' + parts.at(-1) : parts[0];
}

function left(seconds) {
  const two = (n) => String(n).padStart(2, '0');
  const hours = Math.floor(seconds / 3600);
  const minutes = Math.floor(seconds / 60) % 60;
  return (hours ? hours + ':' + two(minutes) : minutes) + ':' + two(seconds % 60);
}

const remaining = (timer) => Math.max(0, timer.left - Math.floor((Date.now() - readAt) / 1000));

function drawTimers() {
  const list = $('timers');
  const ids = timers ? 'have ' + timers.map((t) => t.id).join() : 'none';
  // Only when there are others: a new button would lose the focus every second.
  if (list.dataset.ids !== ids) {
    list.dataset.ids = ids;
    list.replaceChildren(...(timers || []).map((t) => el('li', {},
      el('div', {}, el('b', {}, 'Temporizador de ' + length(t.total)), el('span', {})),
      el('button', { type: 'button', onclick: () => cancel(t.id), ariaLabel: 'Cancelar el temporizador de ' + length(t.total) }, 'Cancelar'))));
    if (!timers || !timers.length) list.append(el('li', {}, timers ? 'No hay temporizadores.' : '…'));
  }
  (timers || []).forEach((t, i) => {
    list.children[i].querySelector('span').textContent = 'Faltan ' + left(remaining(t));
  });
}

async function readTimers() {
  try {
    const res = await request('/timers', { cache: 'no-store', timeout: 5000 });
    if (!res.ok) throw new Error('HTTP ' + res.status);
    timers = JSON.parse(res.text);
    readAt = Date.now();
    drawTimers();
  } catch (err) {
    console.error(err);   // the foot of the page says that the buddy is gone
  }
}

async function cancel(id) {
  if (cancelling) return;
  cancelling = true;
  const message = $('timers-message');
  message.textContent = '';
  try {
    const res = await change('/timers', JSON.stringify({ cancel: id }));
    if (res.status === 401) message.textContent = 'No se canceló: el buddy no sabe si eres tú.';
    else if (!res.ok && res.status !== 404) throw new Error('HTTP ' + res.status);
    // 404: it was over already, which is what the list will show.
  } catch (err) {
    console.error(err);
    message.textContent = 'No se pudo cancelar. Revisa la conexión y vuelve a intentarlo.';
  }
  cancelling = false;
  await readTimers();
}

async function load() {
  $('problem').hidden = true;
  try {
    await loadConfig();
    await readTimers();
  } catch (err) {
    console.error(err);
    $('problem').hidden = false;
  }
}

$('retry').addEventListener('click', load);
document.addEventListener('config', fill);

// The buddy has one task for every page, so it is asked now and then and the
// seconds in between are counted here.
let ticks = 0;
let reading = false;
setInterval(async () => {
  if (document.hidden || restarting) return;
  drawClock();
  if (timers) drawTimers();
  const over = timers && timers.some((t) => remaining(t) === 0);
  if (reading || !config || (++ticks % 5 && !over)) return;
  reading = true;
  await readTimers();
  reading = false;
}, 1000);

drawTimers();
load();
