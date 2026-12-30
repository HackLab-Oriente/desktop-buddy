// What the buddy does when it is asked: now, with its clock, and in the house.

import { askBuddy, change, config, el, loadConfig, openUp, request, restarting, saveConfig } from './buddy.js';
import { browserZone, knowsZone, posixRule, zones } from './zone.js';
import { drawTechnical, hasFacts, isTechnical, STYLES } from './clocks.js';
import './home.js';
import './terminal.js';

const $ = (id) => document.getElementById(id);
const FIELDS = ['show', 'zone', 'style', 'format'];

// ===== the three parts =====

const PARTS = ['ahora', 'reloj', 'casa'];
let part = PARTS[0];

function openPart() {
  const wanted = location.hash.slice(1);
  part = PARTS.includes(wanted) ? wanted : PARTS[0];
  // Not the ids themselves: the browser would scroll to them, past the header.
  for (const id of PARTS) $('part-' + id).hidden = id !== part;
  for (const link of document.querySelectorAll('.parts a')) {
    if (link.hash === '#' + part) link.setAttribute('aria-current', 'true');
    else link.removeAttribute('aria-current');
  }
  if (part === 'reloj') drawStyles();
  scrollTo(0, 0);
}

addEventListener('hashchange', openPart);

// ===== the clock =====

const STYLE_NAMES = {
  line: 'En una línea', stack: 'En dos líneas', board: 'Placa', scope: 'Osciloscopio', terminal: 'Terminal',
  segments: 'Siete segmentos', binary: 'Binario', gauge: 'Instrumento', island: 'Isla', county: 'Comarca',
  mosaic: 'Azulejos', outbreak: 'Brote',
};
const SHOWN = { idle: 'Tras 5 minutos', asked: 'Si lo pides', never: 'Nunca' };

for (const style of ['line', 'stack', ...STYLES]) {
  $('style').append(el('label', {},
    el('input', { type: 'radio', name: 'style', value: style }),
    el('canvas', { width: 176, height: 176, ariaHidden: 'true' }), STYLE_NAMES[style] || style));
}

const chosen = () => $('form').elements.style;   // the radios, which have one value among them
const valueOf = (id) => (id === 'style' ? chosen().value : $(id).value);
function setValue(id, value) {
  if (id === 'style') chosen().value = value;
  else $(id).value = value;
}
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
    setValue(id, (typed || next)[id]);
    $(id).disabled = restarting;
  }
  shown = next;
  $('save').disabled = restarting;
  $('clock-state').textContent = saved.zone ? SHOWN[saved.show] : 'Sin zona horaria';
  explain();
}

function explain() {
  if (!config) return;
  const zone = $('zone').value;
  $('zone-hint').textContent = !config.clock.zone && zone === browserZone()
    ? 'Tomada de este navegador. Guárdala para que el buddy sepa la hora.'
    : knowsZone(zone) ? '' : 'El buddy la usa, pero este navegador no la conoce.';
  $('preview-hint').textContent = $('show').value === 'never' ? 'El reloj no sale nunca'
    : hasFacts(valueOf('style')) ? 'Así se ve en su pantalla, con sus propios datos de red y memoria' : 'Así se ve en su pantalla';
  drawClock();
  if (part === 'reloj') drawStyles();
}

// What a drawing of the clock needs to know, in the format that is chosen.
function face(text, now, half) {
  const at = new Date();
  return {
    time: text.time, date: text.day.toUpperCase(), half: !half ? '' : now.hour < 12 ? 'AM' : 'PM',
    hour: now.hour, minute: now.minute, second: at.getSeconds(), part: at.getMilliseconds() / 1000,
  };
}

// The two that are only letters, as small as the others in the gallery.
function drawLetters(canvas, stacked, text) {
  const c = canvas.getContext('2d');
  c.setTransform(canvas.width / 240, 0, 0, canvas.height / 240, 0, 0);
  c.fillStyle = '#101214';
  c.fillRect(0, 0, 240, 240);
  c.textAlign = 'center';
  c.fillStyle = '#fff';
  c.font = (stacked ? 110 : 80) + 'px Clock, sans-serif';
  c.fillText(stacked ? text.hour : text.time, 120, stacked ? 96 : 136);
  c.fillStyle = '#00beff';
  if (stacked) c.fillText(text.minute, 120, 187);
  else {
    c.font = '23px Clock, sans-serif';
    c.fillText(text.date, 120, 176);
  }
}

let styled = '';   // what the gallery was drawn with

function drawStyles() {
  const got = config && zoned();
  if (!got) return;
  const { text, now, twelve } = got;
  const key = text.time + text.date;
  if (styled === key) return;
  styled = key;
  for (const label of $('style').querySelectorAll('label')) {
    const style = label.firstChild.value;
    const canvas = label.querySelector('canvas');
    if (isTechnical(style)) drawTechnical(canvas, style, face(text, now, twelve));
    else drawLetters(canvas, style === 'stack', text);
  }
}

// The time where the buddy is, as clock_text() writes it in the firmware. Null if this
// browser does not know the zone, saved from a newer one.
function zoned() {
  if (!knowsZone($('zone').value)) return null;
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
  return { text, now, twelve };
}

function drawClock() {
  if (!config || part !== 'reloj') return;
  const style = valueOf('style');
  const got = zoned();
  const technical = isTechnical(style) && got !== null;
  $('technical').hidden = !technical;
  $('simple').toggleAttribute('hidden', technical);
  if (!got) {
    for (const words of document.querySelectorAll('#simple text')) words.textContent = '';
    return;
  }
  const { text, now, twelve } = got;
  for (const [name, value] of Object.entries(text)) $('preview-' + name).textContent = value;
  if (technical) drawTechnical($('technical'), style, face(text, now, twelve));
  for (const other of ['line', 'stack']) $(other).toggleAttribute('hidden', style !== other);
}

$('form').addEventListener('change', (ev) => {
  $(ev.target.name || ev.target.id).dataset.typed = ev.target.value;
  $('message').textContent = '';
  explain();
});

$('form').addEventListener('submit', async (ev) => {
  ev.preventDefault();
  const zone = $('zone').value;
  const clock = { format: $('format').value, style: valueOf('style'), show: $('show').value };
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
let reminders = null;   // the same, and also while they are closed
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
      el('div', {}, el('b', {}, 'De ' + length(t.total)), el('span', {})),
      el('button', { type: 'button', onclick: () => cancel(t.id), ariaLabel: 'Cancelar el temporizador de ' + length(t.total) }, 'Cancelar'))));
    if (!timers || !timers.length) list.append(el('li', {}, timers ? 'No hay ninguno.' : '…'));
  }
  (timers || []).forEach((t, i) => {
    list.children[i].querySelector('span').textContent = 'Faltan ' + left(remaining(t));
  });
  drawScreen();
}

const SVG = 'http://www.w3.org/2000/svg';

// Its screen, as timer_rings.h draws it: a ring for each one, the first to end outside,
// and the time that is left. Nothing with none: its face is the pack's to draw.
function drawScreen() {
  const all = timers || [];
  $('countdown').hidden = !all.length;
  $('screen-left').textContent = all.length ? left(remaining(all[0])) : '';
  const rings = $('rings');
  while (rings.childElementCount > all.length) rings.lastChild.remove();
  while (rings.childElementCount < all.length) rings.append(document.createElementNS(SVG, 'circle'));
  all.forEach((t, i) => {
    const radius = 114 - i * 7;
    const length_ = 2 * Math.PI * radius;
    for (const [name, value] of Object.entries({
      cx: 120, cy: 120, r: radius, transform: 'rotate(-90 120 120)',
      'stroke-dasharray': `${length_ * remaining(t) / t.total} ${length_}`,
    })) rings.children[i].setAttribute(name, value);
  });
  const count = all.length + (reminders ? reminders.length : 0);
  $('now-state').textContent = count ? count + ' en marcha'
    : reminders ? 'Nada en marcha' : 'Sin temporizadores';   // it cannot see the reminders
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

// ===== the reminders =====

// "2026-12-30 08:00" is the owner's clock, whatever zone this browser is in: it is read
// and compared as if it were UTC.
function moment(at) {
  const when = new Date(at.replace(' ', 'T') + ':00Z');
  const parts = knowsZone(config.clock.zone) && new Intl.DateTimeFormat('en-US', {
    timeZone: config.clock.zone, year: 'numeric', month: 'numeric', day: 'numeric',
  }).formatToParts(new Date());
  const today = parts && Object.fromEntries(parts.map(({ type, value }) => [type, Number(value)]));
  const days = today && (Date.parse(at.slice(0, 10) + 'T00:00Z') - Date.UTC(today.year, today.month - 1, today.day)) / 86400000;
  const hour = when.getUTCHours();
  const minute = String(when.getUTCMinutes()).padStart(2, '0');
  const time = config.clock.format === '12'
    ? `${hour % 12 || 12}:${minute} ${hour < 12 ? 'a. m.' : 'p. m.'}` : `${hour}:${minute}`;
  const year = today && when.getUTCFullYear() !== today.year ? ' ' + when.getUTCFullYear() : '';
  const day = days === 0 ? 'Hoy' : days === 1 ? 'Mañana'
    : `${DAYS[when.getUTCDay()]} ${when.getUTCDate()} ${MONTHS[when.getUTCMonth()]}${year}`;
  return `${day}, ${time}`;
}

function drawReminders() {
  const list = $('reminders');
  $('closed').hidden = true;
  drawScreen();
  // Only when something is different: a new button would lose the focus.
  const now = JSON.stringify(reminders.map((r) => [r.id, r.text, moment(r.at), r.told]));
  if (list.dataset.shown === now) return;
  list.dataset.shown = now;
  list.replaceChildren(...reminders.map((r) => el('li', {},
    el('div', {}, el('b', {}, r.text), el('span', {}, moment(r.at) + (r.told ? '. Ya te avisó y espera a que lo veas.' : ''))),
    el('button', { type: 'button', onclick: () => cancelReminder(r.id), ariaLabel: 'Cancelar el recordatorio: ' + r.text }, 'Cancelar'))));
  if (!reminders.length) list.append(el('li', {}, 'No hay ninguno.'));
}

const UNREAD = 'No se pudieron leer los recordatorios.';

async function readReminders(how) {
  const message = $('reminders-message');
  try {
    const res = await how('/reminders', { cache: 'no-store', timeout: 5000 });
    if (res.status === 401) {
      // Not the PIN at once: opening a page should not light up the buddy's screen.
      reminders = null;
      $('reminders').replaceChildren();
      delete $('reminders').dataset.shown;
      $('closed').hidden = false;
      return;
    }
    if (!res.ok) throw new Error('HTTP ' + res.status);
    reminders = JSON.parse(res.text);
    drawReminders();
    if (message.textContent === UNREAD) message.textContent = '';
  } catch (err) {
    console.error(err);
    if (!reminders) message.textContent = UNREAD;
  }
}

async function cancelReminder(id) {
  if (cancelling) return;
  cancelling = true;
  const message = $('reminders-message');
  message.textContent = '';
  try {
    const res = await change('/reminders', JSON.stringify({ cancel: id }));
    if (res.status === 401) message.textContent = 'No se canceló: el buddy no sabe si eres tú.';
    else if (!res.ok && res.status !== 404) throw new Error('HTTP ' + res.status);
  } catch (err) {
    console.error(err);
    message.textContent = 'No se pudo cancelar. Revisa la conexión y vuelve a intentarlo.';
  }
  cancelling = false;
  await readReminders(request);
}

$('open').addEventListener('click', () => {
  $('reminders-message').textContent = '';
  readReminders(openUp);
});

// ===== asking =====

function ideas() {
  if (!config) return;
  const house = config.home.address && config.home.api_key_set;
  const list = ['Avísame en diez minutos', 'Recuérdame mañana a las ocho llamar a mamá',
    ...(house ? ['¿Qué luces están encendidas?'] : []), 'Muéstrame la hora'];
  if ($('ideas').childElementCount === list.length) return;
  $('ideas').replaceChildren(...list.map((text) => el('button', {
    type: 'button',
    onclick: () => { $('ask-text').value = text; $('ask-text').focus(); },
  }, text)));
}

$('ask').addEventListener('submit', async (ev) => {
  ev.preventDefault();
  const text = $('ask-text').value.trim();
  if (!text || $('ask-send').disabled) return;
  const answer = $('ask-answer');
  $('ask-send').disabled = true;
  answer.hidden = false;
  answer.className = '';
  answer.textContent = 'Pensando…';
  let said;
  try {
    said = await askBuddy(text);
  } catch (err) {
    console.error(err);
    said = { ok: false, text: 'El buddy no contestó. Si le pediste algo, mira si lo hizo antes de repetirlo.' };
  }
  answer.className = said.ok ? '' : 'error';
  answer.textContent = said.text;
  if (said.ok) $('ask-text').value = '';
  $('ask-send').disabled = false;
  await readTimers();
  await readReminders(request);
});

async function load() {
  $('problem').hidden = true;
  $('reminders-message').textContent = '';
  try {
    await loadConfig();
    await readTimers();
    await readReminders(request);
  } catch (err) {
    console.error(err);
    $('problem').hidden = false;
  }
}

$('retry').addEventListener('click', load);
document.addEventListener('config', () => { fill(); ideas(); });

// The buddy has one task for every page, so it is asked now and then and the
// seconds in between are counted here.
let ticks = 0;
let reading = false;
setInterval(async () => {
  if (document.hidden || restarting) return;
  drawClock();
  if (part === 'reloj') drawStyles();
  if (timers) drawTimers();
  const over = timers && timers.some((t) => remaining(t) === 0);
  if (reading || !config || (++ticks % 5 && !over)) return;
  reading = true;
  await readTimers();
  // Now and then, also after a time that failed, but not while they are closed.
  if ($('closed').hidden && ticks % 30 === 0) await readReminders(request);
  reading = false;
}, 1000);

// The technical ones move. Not for who asked their computer for less of that.
if (!matchMedia('(prefers-reduced-motion: reduce)').matches) {
  setInterval(() => {
    if (!document.hidden && !$('technical').hidden) drawClock();
  }, 60);
}
for (const font of ['15px Clock', '15px Mono', '15px Slab', '15px Cinzel', '15px Josefin', '15px Barlow']) document.fonts.load(font).then(() => { styled = ''; explain(); }, () => {});   // a canvas does not wait for them

openPart();
drawTimers();
load();
