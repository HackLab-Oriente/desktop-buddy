import { PROTECTION, SPEECH, address, config, el, loadConfig, restarting, saveConfig } from './buddy.js';
import { drawBoard, drawPiece } from './board.js';
import { playCue } from './cues.js';
import './terminal.js';   // before the keys below, so that it gets Escape first

const $ = (id) => document.getElementById(id);
const phone = matchMedia('(max-width: 640px)');
const board = $('board');
const wires = $('wires');

// `side` is where the label goes next to the drawing. The order on a phone,
// where there is no drawing, is in style.css.
// voice.problem, as the owner reads it.
const NOT_SAID = {
  auth: 'la clave no sirve',
  plan: 'tu plan no incluye esa voz, o no queda crédito',
  rate_limit: 'demasiadas peticiones seguidas',
  timeout: 'el servicio no respondió',
};

const PARTS = [
  {
    id: 'wifi', side: 'left', piece: 'Antena', title: 'Red WiFi',
    value: () => config.wifi.ssid || 'Sin red',
    fields: [
      { id: 'ssid', label: 'Nombre de la red', max: 32, value: () => config.wifi.ssid,
        hint: () => 'Solo redes de 2,4 GHz.' },
      { id: 'psk', label: 'Contraseña', max: 63, secret: true,
        hint: () => 'Escríbela aunque no haya cambiado. Vacía si la red es abierta.' },
    ],
    action: 'Cambiar de red',
    change: ({ ssid, psk }) => ({ wifi: { ssid, psk } }),
    confirm: ({ ssid, psk }) => '¿Conectar el buddy a «' + ssid + '»' + (psk ? '' : ' sin contraseña') + '? Se va a reiniciar.',
  },
  {
    id: 'brain', side: 'left', piece: 'Procesador', title: 'Cerebro',
    value: () => (config.brain.api_key_set ? config.brain.model : 'Sin clave: solo reacciona'),
    fields: [
      { id: 'api_key', label: 'Clave de API', max: 256, secret: true, trim: true,
        hint: () => (config.brain.api_key_set
          ? 'Ya hay una. Escribe otra solo si quieres cambiarla.'
          : 'Se crea en console.anthropic.com.') },
      { id: 'model', label: 'Modelo', max: 64, trim: true, value: () => config.brain.model,
        hint: () => 'Vacío vuelve al de fábrica.' },
    ],
    action: 'Guardar',
    change: (typed) => {
      const brain = {};
      if (typed.api_key) brain.api_key = typed.api_key;   // empty means "I did not touch it"
      // Unchanged is not sent: saving the factory model would pin it, and a
      // new firmware with a newer one would change nothing here.
      if (typed.model !== config.brain.model) brain.model = typed.model;
      return { brain };
    },
  },
  {
    id: 'boot', side: 'left', piece: 'En la placa', title: 'Botón BOOT',
    value: () => '3 s abre el portal WiFi. 10 s borra todos los ajustes y lo que sabe de ti.',
  },
  {
    id: 'auth', side: 'left', piece: 'Puertos', title: 'Protección',
    value: () => PROTECTION[config.auth.mode],
    fields: [
      { id: 'mode', label: 'Antes de cambiar algo', value: () => config.auth.mode,
        options: [['pin', 'Pide un PIN'], ['password', 'Pide una contraseña'], ['none', 'No pide nada']],
        hint: ({ mode }) => ({
          pin: 'Sale en la pantalla del buddy: hay que estar delante.',
          password: 'Sirve también desde otra habitación.',
          none: 'Cualquiera en tu red puede cambiar la personalidad, los reflejos y los ajustes.',
        })[mode] },
      { id: 'password', label: 'Contraseña', max: 64, secret: true, when: ({ mode }) => mode === 'password',
        hint: () => (config.auth.password_set
          ? 'Ya hay una. Escribe otra solo si quieres cambiarla.'
          : 'De 8 caracteres o más. Que no sea una que uses en otro sitio: aquí viaja sin cifrar.') },
    ],
    action: 'Guardar',
    change: ({ mode, password }) => ({ auth: mode === 'password' && password ? { mode, password } : { mode } }),
    confirm: ({ mode }) => (mode === 'none'
      ? '¿Quitar la protección? Cualquiera en tu red podrá cambiar la personalidad, los reflejos y los ajustes.' : ''),
  },
  {
    id: 'device', side: 'right', piece: 'Pantalla', title: 'Nombre',
    value: () => config.device.name,
    fields: [
      { id: 'name', label: 'Nombre del buddy', max: 32, trim: true, value: () => config.device.name,
        hint: () => 'Abre esta página en ' + address(config.device.name) },
    ],
    action: 'Guardar',
    change: ({ name }) => ({ device: { name: name.toLowerCase() } }),
  },
  { id: 'leds', side: 'right', piece: 'Anillo', title: 'Personalidad', href: '/personality', value: () => 'Su carácter y sus frases' },
  { id: 'reflexes', side: 'right', piece: 'Pad táctil', title: 'Reflejos', href: '/', value: () => 'Cómo reacciona' },
  {
    id: 'voice', side: 'right', piece: 'Parlante', title: 'Voz',
    missing: () => !config.voice,   // built without a microphone or a speaker
    value: () => {
      const { voice } = config;
      if (!voice) return 'Todavía no habla';
      if (voice.problem === 'no_audio') return 'El audio no arrancó: revisa los pines y el log';
      const names = [...new Set([voice.stt, voice.tts])];
      const without = names.filter((p) => !voice[p].api_key_set);
      if (!without.length && voice.problem) {
        return 'La última frase no sonó: ' + (NOT_SAID[voice.problem] || 'el servicio no la aceptó');
      }
      if (!without.length && voice.pack_refused) return SPEECH[voice.tts] + ' no pudo usar la voz del pack: habla con la tuya';
      return without.length ? 'Falta la clave de ' + without.map((p) => SPEECH[p]).join(' y la de ')
        : names.map((p) => SPEECH[p]).join(' y ');
    },
    fields: [
      { id: 'stt', label: 'Entiende lo que dices con', value: () => config.voice.stt, options: Object.entries(SPEECH),
        hint: () => 'Tu grabación se le envía a ese servicio.' },
      { id: 'tts', label: 'Habla con', value: () => config.voice.tts, options: Object.entries(SPEECH),
        hint: () => '' },
      { id: 'answers', label: 'Te responde con', value: () => config.voice.answers,
        options: [['both', 'Voz y texto'], ['voice', 'Solo voz'], ['text', 'Solo texto']],
        hint: ({ answers }) => ({
          both: 'Lo dice y lo escribe en la pantalla.',
          voice: 'No escribe lo que dice. Si la voz falla, lo escribe para que no se pierda.',
          text: 'No gasta crédito de voz al responder.',
        })[answers] + ' Los temporizadores y los recordatorios siempre suenan y se ven.' },
      { id: 'follow_up', label: 'Después de responderte', value: () => config.voice.follow_up,
        options: [['question', 'Sigue escuchando si espera que le respondas'], ['always', 'Sigue escuchando siempre'],
          ['off', 'Deja de escuchar']],
        when: ({ answers }) => answers !== 'text',
        hint: ({ follow_up }) => (follow_up === 'off' ? 'Para seguir, usa el botón o llámalo otra vez.'
          : 'Tienes cinco segundos para empezar a hablar, sin botón, y hasta quince para decirlo. A otra persona o a un televisor cercano también los oye, y les hace caso como a ti.') },
      { id: 'cues', label: 'Sonidos al seguir escuchando', value: () => config.voice.cues,
        options: [['console', 'Consola'], ['marimba', 'Marimba'], ['bubbles', 'Burbujas'], ['drop', 'Gota'], ['off', 'Sin sonido']],
        when: ({ answers, follow_up }) => answers !== 'text' && follow_up !== 'off',
        hint: ({ cues }) => (cues === 'off' ? 'Solo la pantalla dice cuándo te escucha.'
          : 'Uno que sube cuando te escucha, y otro que baja cuando deja de hacerlo. En el buddy suenan distinto: al guardar, él también los hace oír.'),
        listen: ({ cues }) => (cues === 'off' ? null : () => playCue(cues)) },
      ...Object.entries(SPEECH).flatMap(([id, name]) => [
        { id: id + '_key', label: 'Clave de ' + name, max: 256, secret: true, trim: true,
          when: ({ stt, tts }) => stt === id || tts === id,
          hint: () => (config.voice[id].api_key_set
            ? 'Ya hay una. Escribe otra solo si quieres cambiarla.'
            : 'Se crea en ' + { elevenlabs: 'elevenlabs.io', openai: 'platform.openai.com' }[id] + '.') },
        { id: id + '_voice', label: 'Voz de ' + name, max: 64, trim: true, value: () => config.voice[id].voice,
          when: ({ tts }) => tts === id,
          hint: () => ({ elevenlabs: 'El «voice ID» de la voz, no su nombre.', openai: 'Por ejemplo marin o cedar.' })[id] +
            ' Vacío vuelve a la de fábrica.' + (config.voice[id].pack_voice ? ' El pack en uso trae la suya, y usa esta solo si aquella falla. Se cambia en Personalidad.' : '') },
      ]),
    ],
    action: 'Guardar',
    change: (typed) => {
      const voice = {};
      if (typed.stt !== config.voice.stt) voice.stt = typed.stt;
      if (typed.tts !== config.voice.tts) voice.tts = typed.tts;
      if (typed.answers !== config.voice.answers) voice.answers = typed.answers;
      if (typed.follow_up !== config.voice.follow_up) voice.follow_up = typed.follow_up;
      if (typed.cues !== config.voice.cues) voice.cues = typed.cues;
      for (const id of Object.keys(SPEECH)) {
        const provider = {};
        if (typed[id + '_key']) provider.api_key = typed[id + '_key'];
        if (typed[id + '_voice'] !== config.voice[id].voice) provider.voice = typed[id + '_voice'];
        if (Object.keys(provider).length) voice[id] = provider;
      }
      return { voice };
    },
  },
];

// Something this buddy was built without: its row is there and does nothing.
const isMissing = (part) => Boolean(config && part.missing && part.missing());

let openId = null;
let busy = false;

function light(id) {
  board.classList.toggle('picking', id !== null);
  board.querySelectorAll('[data-piece]').forEach((g) => g.classList.toggle('on', g.dataset.piece === id));
  wires.querySelectorAll('g').forEach((g) => g.classList.toggle('on', g.dataset.piece === id));
}

function buildForm(part) {
  const inputs = {};
  const hints = {};
  const labels = {};
  const listens = {};
  const message = el('p', { className: 'message' });
  message.setAttribute('role', 'status');
  const form = el('form', { noValidate: true });
  for (const f of part.fields) {
    inputs[f.id] = f.options
      ? el('select', { id: f.id }, ...f.options.map(([value, text]) => el('option', { value }, text)))
      : el('input', {
        id: f.id, type: f.secret ? 'password' : 'text', maxLength: f.max,
        autocomplete: 'off', autocapitalize: 'off', spellcheck: false,
      });
    hints[f.id] = el('span', { className: 'hint' });
    labels[f.id] = el('label', { htmlFor: f.id }, f.label, inputs[f.id], hints[f.id]);
    form.append(labels[f.id]);
    if (!f.listen) continue;
    listens[f.id] = el('button', { type: 'button', textContent: 'Oír aquí los dos' });
    listens[f.id].addEventListener('click', () => f.listen(typedNow())());
    form.append(el('div', { className: 'buttons' }, listens[f.id]));
  }
  const buttons = el('div', { className: 'buttons' }, el('button', { type: 'submit', textContent: part.action }));
  const forget = el('button', { type: 'button', textContent: 'Borrar la clave' });
  if (part.id === 'brain') buttons.append(forget);
  form.append(message, buttons);

  const shown = {};
  const typedNow = () => {
    const typed = {};
    for (const f of part.fields) typed[f.id] = f.trim ? inputs[f.id].value.trim() : inputs[f.id].value;
    return typed;
  };
  const explain = () => {
    const typed = typedNow();
    for (const f of part.fields) {
      hints[f.id].textContent = f.hint(typed);
      if (f.when) labels[f.id].hidden = !f.when(typed);
      if (f.listen) listens[f.id].hidden = labels[f.id].hidden || !f.listen(typed);
    }
    forget.hidden = !config.brain.api_key_set;
  };
  const fill = () => {
    for (const f of part.fields) inputs[f.id].value = shown[f.id] = f.value ? f.value() : '';
    explain();
  };
  const send = async (change) => {
    busy = true;
    message.className = 'message';
    message.textContent = 'Guardando…';
    const controls = form.querySelectorAll('input, select, button');
    controls.forEach((c) => { c.disabled = true; });
    const result = await saveConfig(change);
    busy = false;
    message.className = 'message' + (result.ok ? '' : ' error');
    message.textContent = result.text;
    if (restarting) return;
    controls.forEach((c) => { c.disabled = false; });
    if (result.ok) fill();   // on an error, what was typed stays
  };

  form.addEventListener('submit', (ev) => {
    ev.preventDefault();
    const typed = typedNow();
    const question = part.confirm ? part.confirm(typed) : '';
    if (question && !confirm(question)) return;
    send(part.change(typed));
  });
  form.addEventListener('change', explain);
  forget.addEventListener('click', () => {
    if (confirm('¿Borrar la clave de API? El buddy dejará de responder con IA.')) send({ brain: { api_key: '' } });
  });
  // The terminal can change the same thing with this form open. What the owner
  // has not touched follows it, or saving would put the old value back.
  part.refresh = () => {
    for (const f of part.fields) {
      if (f.value && inputs[f.id].value === shown[f.id]) inputs[f.id].value = shown[f.id] = f.value();
    }
    explain();
  };
  fill();
  return form;
}

// One open at a time. Not while saving: the answer would have nowhere to go.
function open(id) {
  if (busy || restarting || config === null) return;
  if (id !== null && isMissing(PARTS.find((p) => p.id === id))) return;
  openId = id;
  for (const part of PARTS) {
    if (!part.fields) continue;
    if (part.form) part.form.remove();
    part.form = part.id === id ? buildForm(part) : null;
    part.button.setAttribute('aria-expanded', String(part.id === id));
    if (!part.form) continue;
    part.node.append(part.form);
    part.form.querySelector('input, select').focus({ preventScroll: true });
    part.node.scrollIntoView({ block: 'nearest' });
  }
  render();
}

function buildPart(part) {
  part.valueNode = el('span', { className: 'value' });
  part.actionNode = el('span', { className: 'action' });
  const row = [el('small', {}, part.piece), el('b', {}, part.title), part.valueNode, part.actionNode];
  if (part.fields) {
    part.button = el('button', { type: 'button', className: 'row' }, ...row);
    part.button.addEventListener('click', () => open(openId === part.id ? null : part.id));
  } else {
    part.button = part.href
      ? el('a', { className: 'row', href: part.href }, ...row)
      : el('div', { className: 'row' }, ...row);
  }
  part.node = el('div', { className: 'part', id: 'part-' + part.id },
    drawPiece(part.id), part.button);
  part.node.addEventListener('mouseenter', () => light(part.id));
  part.node.addEventListener('mouseleave', () => light(openId));
  part.node.addEventListener('focusin', () => light(part.id));
  $(part.side).append(part.node);
}

function render() {
  board.classList.toggle('asleep', restarting);
  for (const part of PARTS) {
    part.valueNode.textContent = config || !(part.fields) ? part.value() : '…';
    const missing = isMissing(part);
    part.node.classList.toggle('missing', missing);
    part.actionNode.textContent = missing ? '' : part.href ? 'Abrir' : !part.fields ? '' : openId === part.id ? 'Cerrar' : 'Cambiar';
    if (part.fields) part.button.disabled = config === null || restarting || missing;
    if (part.form) part.refresh();
  }
  drawWires();
}

// From each label to its piece.
function drawWires() {
  const area = wires.getBoundingClientRect();
  if (!area.width) return;   // a phone: no drawing, no wires
  wires.innerHTML = PARTS.map((part) => {
    const box = part.node.getBoundingClientRect();
    const end = board.querySelector(`[data-end="${part.id}"]`).getBoundingClientRect();
    const left = part.side === 'left';
    const x = (left ? box.right : box.left) - area.left;
    const y = box.top - area.top + 0.75;
    const toX = end.left + end.width / 2 - area.left;
    const toY = end.top + end.height / 2 - area.top;
    const bend = x + (left ? 17 : -17);
    return `<g data-piece="${part.id}"><path d="M${x} ${y}H${bend}L${bend + (toX - bend) / 4} ${toY}H${toX}"/>` +
      `<circle cx="${toX}" cy="${toY}" r="4"/></g>`;
  }).join('');
  light(openId);
}

async function load() {
  $('problem').hidden = true;
  try {
    await loadConfig();
  } catch (err) {
    console.error(err);
    $('problem').hidden = false;
  }
}

drawBoard(board);
PARTS.forEach(buildPart);
board.addEventListener('click', (ev) => {
  const piece = ev.target.closest('[data-piece]');
  const part = piece && PARTS.find((p) => p.id === piece.dataset.piece);
  if (!part) return;
  if (part.href) location.href = part.href;
  else if (part.fields) open(part.id);
});
$('retry').addEventListener('click', load);

document.addEventListener('config', render);
document.addEventListener('keydown', (ev) => {
  if (ev.key === 'Escape') closePart();
  if ((ev.key !== 'ArrowDown' && ev.key !== 'ArrowUp') || ev.target.closest('input, select')) return;
  // In the order they are seen, which on a phone is not the one in the page.
  const rows = PARTS.filter((p) => (p.fields && !isMissing(p)) || p.href).map((p) => p.button);
  if (phone.matches) rows.sort((a, b) => a.getBoundingClientRect().top - b.getBoundingClientRect().top);
  const part = document.activeElement.closest('.part');
  const at = part ? rows.findIndex((r) => part.contains(r)) : -1;
  const next = ev.key === 'ArrowDown' ? at + 1 : at < 0 ? rows.length - 1 : at - 1;
  ev.preventDefault();
  rows[(next + rows.length) % rows.length].focus();
});

function closePart() {
  const part = PARTS.find((p) => p.id === openId);
  if (!part || busy) return;
  open(null);
  part.button.focus();
}

new ResizeObserver(drawWires).observe($('sheet'));
render();
load();
