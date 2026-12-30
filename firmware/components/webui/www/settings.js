import { PROTECTION, SPEECH, config, el, loadConfig, restarting, saveConfig } from './buddy.js';
import { drawBoard, drawPiece } from './board.js';
import { playCue } from './cues.js';
import './terminal.js';   // before the keys below, so that it gets Escape first

const $ = (id) => document.getElementById(id);
const phone = matchMedia('(max-width: 640px)');
const calm = matchMedia('(prefers-reduced-motion: reduce)');
const board = $('board');
const wires = $('wires');

// voice.problem, as the owner reads it.
const NOT_SAID = {
  auth: 'la clave no sirve',
  plan: 'tu plan no incluye esa voz, o no queda crédito',
  rate_limit: 'demasiadas peticiones seguidas',
  timeout: 'el servicio no respondió',
};

const PROVIDERS = Object.entries(SPEECH);
const WHERE = { elevenlabs: 'elevenlabs.io', openai: 'platform.openai.com' };

// The services in use that have no key yet.
const keyless = () => [...new Set([config.voice.stt, config.voice.tts])].filter((p) => !config.voice[p].api_key_set);
const keylessText = () => 'Falta la clave de ' + keyless().map((p) => SPEECH[p]).join(' y la de ');

// `side` is where the label goes next to the drawing, and `hash` the address of the
// page a part opens. The orders of the list and of a phone are below and in style.css.
//
// A field shows only its name. `info` waits behind a button, and `note` is for what the
// owner has to know about what is chosen now.
const PARTS = [
  {
    id: 'wifi', hash: 'red', side: 'left', piece: 'Antena', title: 'Red WiFi',
    value: () => config.wifi.ssid || 'Sin red',
    lead: () => (config.wifi.ssid ? 'Conectado a ' + config.wifi.ssid : ''),
    groups: [{ title: 'Pasar a otra red', fields: [
      { id: 'ssid', label: 'Nombre de la red', max: 32, empty: () => 'Como sale en tu teléfono',
        info: 'Solo sirven las redes de 2,4 GHz. Para cambiar la contraseña de la red de ahora, escribe su mismo nombre.' },
      { id: 'psk', label: 'Contraseña', max: 63, secret: true, empty: () => 'Vacía si la red es abierta' },
    ] }],
    action: 'Conectar',
    // Before the question, which would make no sense with these.
    check: ({ ssid, psk }) => (!ssid ? ['ssid', 'Escribe el nombre de la red.']
      : psk && psk.length < 8 ? ['psk', 'La contraseña debe tener entre 8 y 63 caracteres.'] : null),
    confirm: ({ ssid, psk }) => '¿Conectar el buddy a «' + ssid + '»' + (psk ? '' : ' sin contraseña') + '? Se va a reiniciar.',
    change: ({ ssid, psk }) => ({ wifi: { ssid, psk } }),
  },
  {
    id: 'brain', hash: 'cerebro', side: 'left', piece: 'Procesador', title: 'Cerebro',
    value: () => (config.brain.api_key_set ? config.brain.model : 'Sin clave: solo reacciona'),
    bad: () => !config.brain.api_key_set,
    groups: [{ fields: [
      { id: 'model', label: 'Modelo', max: 64, trim: true, value: () => config.brain.model,
        info: 'El modelo de Claude con el que piensa. Vacío vuelve al de fábrica.' },
      { id: 'api_key', label: 'Clave de API de Anthropic', has: () => config.brain.api_key_set, where: 'console.anthropic.com',
        confirm: '¿Borrar la clave de API? El buddy dejará de responder con IA.',
        remove: { brain: { api_key: '' } } },
    ] }],
    // Only what is different is sent: saving the factory model would pin it, and a new
    // firmware with a newer one would change nothing here.
    change: (_, changed) => ({ brain: changed }),
  },
  {
    id: 'boot', side: 'left', piece: 'En la placa', title: 'Botón BOOT',
    value: () => '3 s abre el portal WiFi. 10 s borra todos los ajustes y lo que sabe de ti.',
  },
  {
    id: 'auth', hash: 'proteccion', side: 'left', piece: 'Puertos', title: 'Protección',
    value: () => PROTECTION[config.auth.mode],
    groups: [{ fields: [
      { id: 'mode', label: 'Antes de cambiar algo, pide', value: () => config.auth.mode,
        options: [['pin', 'Un PIN'], ['password', 'Una contraseña'], ['none', 'Nada']],
        info: 'El PIN sale en la pantalla del buddy, así que hay que estar delante. La contraseña sirve también desde otra habitación.',
        note: ({ mode }) => (mode === 'none' ? 'Cualquiera en tu red puede cambiar la personalidad, los reflejos y los ajustes.' : '') },
      { id: 'password', label: 'Contraseña', max: 64, secret: true, when: ({ mode }) => mode === 'password',
        empty: () => (config.auth.password_set ? 'Ya hay una' : '8 caracteres o más'),
        info: 'Que no sea una que uses en otro sitio: aquí viaja sin cifrar. Si la olvidas, mantén BOOT 10 s en la placa: borra todos los ajustes, también la red, y lo que sabe de ti.' },
    ] }],
    confirm: ({ mode }) => (mode === 'none'
      ? '¿Quitar la protección? Cualquiera en tu red podrá cambiar la personalidad, los reflejos y los ajustes.' : ''),
    change: ({ mode }, { password }) => ({ auth: password ? { mode, password } : { mode } }),
  },
  {
    id: 'device', hash: 'nombre', side: 'right', piece: 'Pantalla', title: 'Nombre',
    value: () => config.device.name,
    groups: [{ fields: [
      { id: 'name', label: 'Nombre del buddy', max: 32, trim: true, value: () => config.device.name,
        info: 'También es su dirección en tu red: si se llama «gato», esta página abre en http://gato.local/' },
    ] }],
    change: ({ name }) => ({ device: { name: name.toLowerCase() } }),
  },
  { id: 'leds', side: 'right', piece: 'Anillo', title: 'Personalidad', href: '/personality', value: () => 'Su carácter y sus frases' },
  { id: 'reflexes', side: 'right', piece: 'Pad táctil', title: 'Reflejos', href: '/', value: () => 'Cómo reacciona' },
  {
    id: 'voice', hash: 'voz', side: 'right', piece: 'Parlante', title: 'Voz',
    missing: () => !config.voice,   // built without a microphone or a speaker
    value: () => {
      const { voice } = config;
      if (!voice) return 'Todavía no habla';
      if (voice.problem === 'no_audio') return 'El audio no arrancó';
      if (keyless().length) return keylessText();
      if (voice.problem) return 'La última frase no sonó';
      return voice.stt === voice.tts ? 'Escucha y habla con ' + SPEECH[voice.stt]
        : 'Escucha con ' + SPEECH[voice.stt] + ', habla con ' + SPEECH[voice.tts];
    },
    bad: () => Boolean(config.voice && (config.voice.problem || keyless().length)),
    problem: () => {
      const { voice } = config;
      if (voice.problem === 'no_audio') return 'El audio no arrancó: revisa los pines y el log.';
      if (keyless().length) return keylessText() + '.';
      if (voice.problem) return 'La última frase no sonó: ' + (NOT_SAID[voice.problem] || 'el servicio no la aceptó') + '.';
      return voice.pack_refused ? SPEECH[voice.tts] + ' no pudo usar la voz del pack: habla con la tuya.' : '';
    },
    groups: [
      { title: 'Cómo conversa', fields: [
        { id: 'answers', label: 'Te responde con', value: () => config.voice.answers,
          options: [['both', 'Voz y texto'], ['voice', 'Solo voz'], ['text', 'Solo texto']],
          info: 'Con «Solo voz», si la voz falla, lo escribe para que no se pierda. «Solo texto» no gasta crédito de voz. Los temporizadores y los recordatorios siempre suenan y se ven.' },
        { id: 'follow_up', label: 'Después de responder, sigue escuchando', value: () => config.voice.follow_up,
          options: [['question', 'Si espera respuesta'], ['always', 'Siempre'], ['off', 'Nunca']],
          when: ({ answers }) => answers !== 'text',
          info: 'Tienes cinco segundos para empezar a hablar, sin botón, y hasta quince para decirlo. Con «Nunca», usa el botón o llámalo otra vez.',
          note: ({ follow_up }) => (follow_up === 'always' ? 'También oye a otras personas o a un televisor cercano, y les hace caso como a ti.' : '') },
        { id: 'cues', label: 'Sonido al seguir escuchando', value: () => config.voice.cues,
          options: [['console', 'Consola'], ['marimba', 'Marimba'], ['bubbles', 'Burbujas'], ['drop', 'Gota'], ['off', 'Sin sonido']],
          when: ({ answers, follow_up }) => answers !== 'text' && follow_up !== 'off',
          listen: (cue) => (cue === 'off' ? null : () => playCue(cue)),
          info: 'Uno que sube cuando te escucha, y otro que baja cuando deja de hacerlo. Toca uno para oírlo. En el buddy suenan distinto: al guardar, él también los hace oír.' },
      ] },
      { title: 'Con qué servicios', fields: [
        { id: 'stt', label: 'Entiende lo que dices con', value: () => config.voice.stt, options: PROVIDERS,
          info: 'Tu grabación se le envía a ese servicio.' },
        { id: 'tts', label: 'Habla con', value: () => config.voice.tts, options: PROVIDERS },
        ...PROVIDERS.map(([id, name]) => ({
          id: id + '_voice', label: 'Voz de ' + name, max: 64, trim: true, value: () => config.voice[id].voice,
          when: ({ tts }) => tts === id,
          info: { elevenlabs: 'El «voice ID» de la voz, no su nombre.', openai: 'Por ejemplo marin o cedar.' }[id] + ' Vacío vuelve a la de fábrica.',
          note: () => (config.voice[id].pack_voice ? 'Ahora suena la del pack en uso, que se cambia en Personalidad. Esta queda de respaldo.' : ''),
        })),
        ...PROVIDERS.map(([id, name]) => ({
          id: id + '_key', label: 'Clave de ' + name, has: () => config.voice[id].api_key_set, where: WHERE[id],
          when: ({ stt, tts }) => stt === id || tts === id,
          confirm: '¿Borrar la clave de ' + name + '? El buddy no podrá usar ese servicio.',
          remove: { voice: { [id]: { api_key: '' } } },
        })),
      ] },
    ],
    change: (_, changed) => {
      const voice = {};
      for (const [field, value] of Object.entries(changed)) {
        const [, id, what] = field.match(/^(elevenlabs|openai)_(key|voice)$/) || [];
        if (id) voice[id] = { ...voice[id], [what === 'key' ? 'api_key' : 'voice']: value };
        else voice[field] = value;
      }
      return { voice };
    },
  },
];
const partOf = (id) => PARTS.find((p) => p.id === id);
const LIST = ['device', 'wifi', 'brain', 'voice', 'auth'].map(partOf);   // the most used first

// Something this buddy was built without: its label is there and does nothing.
const isMissing = (part) => Boolean(config && part.missing && part.missing());

let open = null;      // the part on the page, or null with the board
const sections = {};   // each part as it was built, by id: coming back finds it as it was left
let saving = false;
const drafts = Object.fromEntries(LIST.map((part) => [part.id, {}]));   // what is typed and not saved, by field

// ===== the board =====

function light(id) {
  board.classList.toggle('picking', id !== null);
  board.querySelectorAll('[data-piece]').forEach((g) => g.classList.toggle('on', g.dataset.piece === id));
  wires.querySelectorAll('g').forEach((g) => g.classList.toggle('on', g.dataset.piece === id));
}
const rest = () => light(open && open.id);

function buildLabel(part) {
  part.valueNode = el('span', { className: 'value' });
  part.row = el(part.hash || part.href ? 'a' : 'div', { className: 'row' },
    el('small', {}, part.piece), el('b', {}, part.title), part.valueNode);
  part.node = el('div', { className: 'part', id: 'part-' + part.id }, drawPiece(part.id), part.row);
  // When the pointer moves, and not when the page does under it: coming back from a part
  // would leave the whole board grey for a label nobody pointed at.
  part.node.addEventListener('mousemove', (ev) => { if (ev.movementX || ev.movementY) light(part.id); });
  part.node.addEventListener('mouseleave', rest);
  part.node.addEventListener('focusin', () => { if (part.row.matches(':focus-visible')) light(part.id); });
  part.node.addEventListener('focusout', rest);
  $(part.side).append(part.node);
}

function buildLink(part) {
  part.linkValue = el('small', {});
  part.link = el('a', { href: '#' + part.hash, id: 'go-' + part.id }, el('b', {}, part.title), part.linkValue);
  $('list').append(part.link);
}

// What the owner has typed there and is not saved, of what can be seen.
function changedIn(part) {
  const draft = drafts[part.id];
  const now = valuesOf(part);
  return Object.fromEntries(fieldsOf(part)
    .filter((f) => f.id in draft && draft[f.id] !== savedOf(f) && (!f.when || f.when(now)))
    .map((f) => [f.id, draft[f.id]]));
}
const fieldsOf = (part) => part.groups.flatMap((g) => g.fields);
const savedOf = (f) => (f.value ? f.value() : '');
const valuesOf = (part) => Object.fromEntries(fieldsOf(part).map((f) => [f.id, drafts[part.id][f.id] ?? savedOf(f)]));

function renderLabels() {
  board.classList.toggle('asleep', restarting);
  for (const part of PARTS) {
    const missing = isMissing(part);
    const text = config || !part.hash ? part.value() : '…';
    const bad = Boolean(config && part.bad && part.bad());
    const changed = Boolean(config && part.hash && !missing && Object.keys(changedIn(part)).length);
    part.valueNode.textContent = text;
    part.valueNode.classList.toggle('error', bad);
    part.node.classList.toggle('missing', missing);
    part.node.classList.toggle('changed', changed);
    if (missing) part.row.removeAttribute('href');
    else if (part.hash || part.href) part.row.href = part.href || '#' + part.hash;
    if (!part.link) continue;
    part.linkValue.textContent = text;
    part.linkValue.classList.toggle('error', bad);
    part.link.classList.toggle('changed', changed);
    part.link.hidden = missing;
    if (part === open) part.link.setAttribute('aria-current', 'true');
    else part.link.removeAttribute('aria-current');
  }
  drawWires();
}

// From each label to its piece.
function drawWires() {
  const area = wires.getBoundingClientRect();
  if (!area.width) return;   // a phone, or a part open: no wires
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
  rest();
}

// ===== a part =====

// The help is there for whoever asks, one at a time.
function buildHelp(f, top) {
  if (!f.info) return [];
  const words = el('p', { className: 'hint', id: f.id + '-info', hidden: true }, f.info);
  const button = el('button', { type: 'button', className: 'info' }, 'i');
  button.setAttribute('aria-label', 'Ayuda: ' + f.label);
  button.setAttribute('aria-expanded', 'false');
  button.setAttribute('aria-controls', words.id);
  button.addEventListener('click', () => {
    const show = words.hidden;
    closeHelp();
    words.hidden = !show;
    button.setAttribute('aria-expanded', String(show));
  });
  top.append(button);
  return [words];
}

function closeHelp() {
  const button = document.querySelector('.info[aria-expanded="true"]');
  if (!button) return false;
  button.setAttribute('aria-expanded', 'false');
  $(button.getAttribute('aria-controls')).hidden = true;
  return true;
}

// Each kind of field gives back its node and what brings it up to date.
function buildChoice(f, type) {
  const name = el('b', { id: f.id + '-name' }, f.label);
  const top = el('div', { className: 'top' }, name);
  const box = el('div', { className: 'choice' + (f.listen ? ' many' : '') });
  box.setAttribute('role', 'radiogroup');
  box.setAttribute('aria-labelledby', name.id);
  const inputs = f.options.map(([value, text]) => {
    const input = el('input', { type: 'radio', name: f.id, value });
    input.addEventListener('change', () => type(f, value));
    const label = el('label', {}, input, el('span', {}, text));
    const play = f.listen && f.listen(value);
    if (play) {
      label.classList.add('plays');
      input.addEventListener('click', play);   // and not "change": the same one, again
    }
    box.append(label);
    return input;
  });
  const note = el('p', { className: 'note' });
  const node = el('div', { className: 'field-of' }, top, box, note, ...buildHelp(f, top));
  return { node, refresh: (now) => {
    for (const input of inputs) {
      input.checked = input.value === now[f.id];
      input.parentNode.classList.toggle('chosen', input.checked);
    }
    note.textContent = f.note ? f.note(now) : '';
  } };
}

function buildText(f, type) {
  const input = el('input', {
    id: f.id, type: f.secret ? 'password' : 'text', maxLength: f.max,
    autocomplete: 'off', autocapitalize: 'off', spellcheck: false,
  });
  input.addEventListener('input', () => type(f, f.trim ? input.value.trim() : input.value));
  const top = el('div', { className: 'top' }, el('label', { htmlFor: f.id }, f.label));
  const note = el('p', { className: 'hint' });
  const node = el('div', { className: 'field-of' }, top, input, note, ...buildHelp(f, top));
  return { node, refresh: (now) => {
    // Not over a space that is being typed.
    if ((f.trim ? input.value.trim() : input.value) !== now[f.id]) input.value = now[f.id];
    input.placeholder = f.empty ? f.empty() : '';
    note.textContent = f.note ? f.note(now) : '';
  } };
}

// A key never comes back from the buddy: only that there is one.
function buildKey(f, type, send) {
  let changing = false;
  const input = el('input', {
    id: f.id, type: 'password', maxLength: 256, autocomplete: 'off', placeholder: 'Pega la clave',
  });
  input.addEventListener('input', () => type(f, input.value.trim()));
  const link = (text, onclick) => el('button', { type: 'button', className: 'link', onclick }, text);
  const saved = el('span', { className: 'saved' }, 'Guardada');
  const change = link('Cambiar', () => { changing = true; type(f, ''); input.focus(); });
  change.setAttribute('aria-label', 'Cambiar la ' + f.label.toLowerCase());
  const more = el('div', { className: 'more' },
    link('Dejar la que hay', () => { changing = false; type(f, ''); change.focus(); }),
    link('Borrarla', async (ev) => {
      if (!confirm(f.confirm)) return;
      const done = await send(f.remove);
      if (done) { changing = false; type(f, '', true); }
      // The one put when it was compiled can still be there.
      (!done ? ev.target : f.has() ? change : input).focus();
    }));
  const where = el('a', { className: 'where', href: 'https://' + f.where, target: '_blank', rel: 'noopener' }, 'Crear una en ' + f.where);
  const node = el('div', { className: 'field-of' },
    el('div', { className: 'top' }, el('label', { htmlFor: f.id }, f.label), saved, change), input, more, where);
  return {
    node,
    saved: () => { changing = false; },
    refresh: (now) => {
      const has = f.has();
      // Also with something typed: another page can have saved one in the meantime, and what
      // is about to be sent has to be in sight.
      const editing = !has || changing || now[f.id] !== '';
      if (input.value.trim() !== now[f.id]) input.value = now[f.id];
      saved.hidden = change.hidden = editing;
      input.hidden = !editing;
      more.hidden = !has || !editing;
      where.hidden = has;
    },
  };
}

function buildSection(part) {
  const draft = drafts[part.id];
  const problem = el('p', { className: 'message error' });
  const lead = el('p', { className: 'lead' });
  const message = el('p', { className: 'message' });
  message.setAttribute('role', 'status');
  const save = el('button', { type: 'submit' }, part.action || 'Guardar');
  const drop = el('button', { type: 'button' }, 'Descartar');
  const bar = el('div', { className: 'save' }, save, drop, message);
  const form = el('form', { noValidate: true });
  const tell = (text, bad) => {
    message.className = 'message' + (bad ? ' error' : '');
    message.textContent = text;
    bar.classList.toggle('empty', !text && save.hidden);
  };
  const type = (f, value, quiet) => {
    if (value === savedOf(f)) delete draft[f.id];
    else draft[f.id] = value;
    if (!quiet) tell('');
    renderLabels();
    refresh();
  };
  // True if it was saved. The owner can be looking at another part by then.
  const send = async (change) => {
    saving = true;
    tell('Guardando…');
    refresh();
    const result = await saveConfig(change);
    saving = false;
    if (open && open !== part) sections[open.id].refresh();
    refresh();
    tell(result.text, !result.ok);
    return result.ok;
  };

  const built = [];
  for (const group of part.groups) {
    const box = el('div', { className: 'group' });
    if (group.title) box.append(el('h3', {}, group.title));
    for (const f of group.fields) {
      const field = f.options ? buildChoice(f, type) : f.has ? buildKey(f, type, send) : buildText(f, type);
      built.push([f, field]);
      box.append(field.node);
    }
    form.append(box);
  }
  form.append(bar);

  function refresh() {
    const now = valuesOf(part);
    for (const [f, field] of built) {
      field.refresh(now);
      field.node.hidden = Boolean(f.when) && !f.when(now);
    }
    problem.textContent = part.problem ? part.problem() : '';
    lead.textContent = part.lead ? part.lead() : '';
    const still = saving || restarting;
    form.querySelectorAll('input, button:not(.info)').forEach((control) => { control.disabled = still; });
    save.hidden = drop.hidden = restarting || !Object.keys(changedIn(part)).length;
    bar.classList.toggle('empty', save.hidden && !message.textContent);
  }

  const forget = (ids) => {
    for (const id of ids) delete draft[id];
    for (const [f, field] of built) if (field.saved && ids.includes(f.id)) field.saved();
  };
  drop.addEventListener('click', () => {
    forget(Object.keys(draft));
    tell('');
    renderLabels();
    refresh();
    $('section-title').focus({ preventScroll: true });
  });
  form.addEventListener('submit', async (ev) => {
    ev.preventDefault();
    const now = valuesOf(part);
    const changed = changedIn(part);
    if (saving || restarting || !Object.keys(changed).length) return;
    const wrong = part.check && part.check(now);
    if (wrong) {
      tell(wrong[1], true);
      return $(wrong[0]).focus();
    }
    const question = part.confirm ? part.confirm(now) : '';
    if (question && !confirm(question)) return;
    if (!await send(part.change(now, changed))) {   // what was typed stays
      if (open === part && !restarting) save.focus({ preventScroll: true });
      return;
    }
    forget(Object.keys(changed));   // and not what was typed in a field that is hidden now
    renderLabels();
    refresh();
    if (open === part) $('section-title').focus({ preventScroll: true });
  });

  return {
    refresh,
    // "Saved" is not news when the owner comes back. What went wrong, and a restart, are.
    leave: () => { if (!saving && !restarting && !message.classList.contains('error')) tell(''); },
    nodes: [...heading(part), problem, lead, form],
  };
}

const heading = (part) => [
  el('a', { className: 'to-list', href: '#placa' }, '‹ Ajustes'),
  el('h2', { id: 'section-title', tabIndex: -1 }, part.title),
];

// ===== from one to the other =====

function wanted() {
  const part = LIST.find((p) => '#' + p.hash === location.hash);
  return part && !isMissing(part) ? part : null;
}

function render() {
  const next = wanted();
  if (open && open !== next && sections[open.id]) sections[open.id].leave();
  const arrived = next !== open;
  open = next;
  // It is the same board: large by itself, and small over the list.
  const place = open ? $('small-board') : $('middle');
  if (board.parentNode !== place) place.append(board);
  $('sheet').hidden = open !== null;
  $('opened').hidden = open === null;
  renderLabels();
  if (open && !config) $('section').replaceChildren(...heading(open));
  else if (open) {
    const built = Boolean(sections[open.id]);
    if (!built) sections[open.id] = buildSection(open);
    if (arrived || !built) $('section').replaceChildren(...sections[open.id].nodes);
    sections[open.id].refresh();
  }
  rest();
}

// What came from the buddy can be what the owner had typed: that is no longer a change,
// and it must not come back as one later.
function onConfig() {
  for (const part of LIST) {
    if (isMissing(part)) continue;
    for (const f of fieldsOf(part)) if (drafts[part.id][f.id] === savedOf(f)) delete drafts[part.id][f.id];
  }
  render();
}

let swiped = false;   // the browser has already animated it, going back with a gesture
let moving = null;
addEventListener('popstate', (ev) => { swiped = Boolean(ev.hasUAVisualTransition); });
addEventListener('hashchange', () => {
  const before = open;
  const step = () => {
    render();
    if (Boolean(before) !== Boolean(open)) scrollTo(0, 0);
    if (open) $('section-title').focus({ preventScroll: true });
    else if (before) before.row.focus({ preventScroll: true });
  };
  // The board shrinks into its corner, or grows back, so that it is clear where it went.
  // From a part to another nothing else moves.
  if (Boolean(before) === Boolean(wanted()) || !document.startViewTransition || calm.matches || swiped) step();
  else {
    const { dataset } = document.documentElement;
    dataset.way = before ? 'out' : 'in';
    const mine = moving = document.startViewTransition(step);
    const done = () => { if (moving === mine) delete dataset.way; };
    mine.finished.then(done, done);
  }
  swiped = false;
});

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
PARTS.forEach(buildLabel);
LIST.forEach(buildLink);
board.addEventListener('click', (ev) => {
  if (open) return;   // small, it is a link to the large one
  const piece = ev.target.closest('[data-piece]');
  const part = piece && partOf(piece.dataset.piece);
  if (part && part.row.href) part.row.click();
});
// The answer is for the part that asked: nobody leaves before it comes. The button of the
// browser can, and what went wrong is there on coming back.
$('opened').addEventListener('click', (ev) => {
  if (saving && ev.target.closest('a[href^="#"]')) ev.preventDefault();
});
$('retry').addEventListener('click', async () => {
  await load();
  if (config && open) $('section-title').focus({ preventScroll: true });
});
// To the board, and not to a new page: that would forget what is typed.
document.querySelector('nav [aria-current]').addEventListener('click', (ev) => {
  if (ev.metaKey || ev.ctrlKey || ev.shiftKey) return;
  ev.preventDefault();
  if (!saving) location.hash = 'placa';
});

document.addEventListener('config', onConfig);
document.addEventListener('keydown', (ev) => {
  if (ev.key === 'Escape' && open && !saving && !closeHelp()) location.hash = 'placa';
  if ((ev.key !== 'ArrowDown' && ev.key !== 'ArrowUp') || ev.target.closest('input, select')) return;
  // In the order they are seen, which on a phone is not the one in the page.
  const rows = open ? LIST.filter((p) => !isMissing(p)).map((p) => p.link) : PARTS.filter((p) => p.row.href).map((p) => p.row);
  if (open && phone.matches) return;   // there the list is not on the page
  if (phone.matches) rows.sort((a, b) => a.getBoundingClientRect().top - b.getBoundingClientRect().top);
  const at = rows.indexOf(document.activeElement);
  if (open && at < 0) return;   // the arrows scroll the part
  const next = ev.key === 'ArrowDown' ? at + 1 : at < 0 ? rows.length - 1 : at - 1;
  ev.preventDefault();
  rows[(next + rows.length) % rows.length].focus();
});

new ResizeObserver(drawWires).observe($('sheet'));
render();
load();
