// What is wrong with a pack, for whoever wrote it. The firmware takes what it can
// and leaves the reason in a log nobody sees; this says it before that. The page
// uses it, and so does tools/validar-pack.mjs.
//
// The limits are the firmware's, and host_test/test_packcheck.mjs compares them.

import { BUILT_IN, colorOf, EYE, LIGHTS, RANGES, REST, WORDS } from './face.js';

export const LIMITS = {
  files: 80, bytes: 256 * 1024, file: 64 * 1024, path: 96, levels: 4, script: 32 * 1024, entries: 64, name: 48,
  colors: 8, prompt: 1024, line: 120, lines: 128 * 1024, names: 256, depth: 20, api: 1, pools: 16,
};
export const MARKOV = { order: [1, 3], mix: [0, 1], max_words: [1, 40], no_repeat_last: [0, 32] };
export const MOMENTS = ['thinking', 'listening', 'timer'];
export const PHRASES = ['timer', 'cannot', 'timers_full', 'no_clock', 'not_noted', 'reminder', 'reminder_late', 'reminders_full',
  'home_silent', 'home_key', 'home_partly', 'home_guarded', 'rest_done', 'rest_partly', 'rest_undone'];
export const VOICES = ['elevenlabs', 'openai'];
export const isVoice = (id) => typeof id === 'string' && /^(?!sk[_-])[A-Za-z0-9_-]{1,64}$/.test(id);   // as pack_parse.h
export const CALLS = ['on', 'emit', 'log', 'say', 'line', 'hint', 'ask', 'pack_load', 'led.mood', 'face.emotion', 'face.look'];
// Those of the firmware. A reflex can have others, with names of its own.
export const EVENTS = ['touch.down', 'touch.poke', 'touch.pet', 'touch.hold', 'nfc.tag', 'nfc.text', 'nfc.gone', 'time.synced',
  'timer.done', 'timer.idle', 'timer.active', 'timer.reminder',
  'brain.ask', 'brain.owner', 'brain.thinking', 'brain.reasoned', 'brain.reply', 'brain.error', 'brain.idle',
  'voice.listening', 'voice.thinking', 'voice.idle', 'voice.error',
  'face.emotion', 'face.say', 'face.look', 'face.clock', 'led.mood', 'speech.say', 'speech.line', 'boot.status', 'boot.ready',
  'system.reload', 'config.changed', 'config.setup', 'config.closed', 'pack.changed', 'pack.failed'];
const MODULES = ['string', 'math', 'json', 'time'];
const RESERVED = /^(system\.|config\.|boot\.|pack\.|timer\.|voice\.|touch\.(hold|down)$)/;

const KNOWN = ['id', 'name', 'version', 'api_level', 'author', 'language', 'brain', 'markov', 'pools', 'expressions', 'moods', 'moments', 'phrases', 'voice'];
// In docs/pack-format.md, but nothing reads them yet.
const LATER = ['senses', 'register'];

const bytes = (text) => new TextEncoder().encode(text).length;
const isObject = (x) => typeof x === 'object' && x !== null && !Array.isArray(x);
const nameOk = (n) => n !== '' && bytes(n) <= LIMITS.name && !/[/\\\u0000-\u001f]|\.\./.test(n) && n !== '.';
// Whatever it is: an object with a toString of its own cannot be put in a text.
const show = (x) => '«' + (typeof x === 'string' ? x : JSON.stringify(x)) + '»';
const quoted = (names) => names.map(show).join(', ');

// The file of an expression's sentences, as bank_file() in pack_lines.h. '' if it
// cannot have one.
export function bankFile(name) {
  const plain = name.normalize('NFC').replace(/[\u00c0-\u00ff]/g, (c) =>
    ('ÆÐÞßæðþ×÷'.includes(c) ? c : c === 'Ø' ? 'O' : c === 'ø' ? 'o' : c.normalize('NFD')[0])).replace(/[\u0300-\u036f]/g, '');
  return /^[\u0000-\u007f]+$/.test(plain) ? plain + '.txt' : '';
}

function depthOf(text) {
  let depth = 0;
  let most = 0;
  for (const c of text.replace(/"(?:\\[\s\S]|[^"\\])*"/g, '')) {
    if (c === '[' || c === '{') most = Math.max(most, ++depth);
    else if ((c === ']' || c === '}') && depth > 0) depth--;
  }
  return most;
}

// What the buddy's JSON parser lets by and this one does not: tabs and line ends
// inside a text, and anything after the object.
function lenient(text) {
  let depth = 0;
  let out = '';
  for (const [part] of text.matchAll(/"(?:\\[\s\S]|[^"\\])*"|[^"]/g)) {
    out += part.length > 1 ? part.replace(/[\u0000-\u001f]/g, ' ') : part;
    if (part === '{' || part === '[') depth++;
    else if ((part === '}' || part === ']') && --depth === 0) break;
  }
  return out;
}

// Berry without its comments. Its strings stay, whatever they have inside.
const withoutComments = (code) =>
  code.replace(/"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|#-[\s\S]*?-#|#[^\n]*/g, (m) => (m[0] === '#' ? ' ' : m));

// files: Map(path -> bytes). { errors, warnings }, each a list of { file, text }.
// With an error the buddy refuses the pack or loses a whole part of it. What is said
// about the code of the reflexes is never one: this does not understand Berry.
export function checkPack(files) {
  const errors = [];
  const warnings = [];
  const error = (file, text) => { errors.push({ file, text }); };
  const warn = (file, text) => { warnings.push({ file, text }); };

  // `must`: the buddy does not read the file otherwise.
  function read(path, must = false) {
    if (!files.has(path)) return null;
    let text;
    try {
      text = new TextDecoder('utf-8', { fatal: true, ignoreBOM: true }).decode(files.get(path));
    } catch (err) {
      (must ? error : warn)(path, 'No está guardado en UTF-8. Vuelve a guardarlo eligiendo esa codificación, o las tildes saldrán mal.');
      if (must) return null;
      text = new TextDecoder('latin1').decode(files.get(path));
    }
    if (text.includes('\0')) {
      error(path, 'Tiene un carácter nulo, y el buddy no lee el archivo.');
      return null;
    }
    return text;
  }

  // An object, or null once it is said why not.
  function readObject(path) {
    const text = read(path, true);
    if (text === null) return null;
    let value;
    let half = false;
    const whole = (key, x) => { half ||= [key, x].some((s) => typeof s === 'string' && /\p{Surrogate}/u.test(s)); return x; };
    try {
      // The buddy's parser lets this mark go by.
      value = JSON.parse(text.replace(/^\ufeff/, ''), whole);
    } catch (err) {
      try {
        value = JSON.parse(lenient(text.replace(/^\ufeff/, '')), whole);
      } catch (again) {
        error(path, 'No es JSON válido. En inglés: ' + err.message);
        return null;
      }
      warn(path, 'El buddy lo lee, pero otros programas no: no es JSON válido. En inglés: ' + err.message);
    }
    if (half) error(path, 'Tiene un «\\ud…» suelto, la mitad de un emoji, y el buddy no lee el archivo.');
    else if (!isObject(value)) error(path, 'Tiene que ser un objeto: { … }.');
    else if (depthOf(text) > LIMITS.depth) error(path, 'Tiene demasiados niveles, uno dentro de otro.');
    else return value;
    return null;
  }

  // The fields of `defaults` in `given`: their type, their range and their words.
  function checkFields(file, where, given, defaults, others = []) {
    for (const [key, value] of Object.entries(given)) {
      const at = where + key;
      if (others.includes(key)) continue;
      if (!Object.hasOwn(defaults, key)) { warn(file, at + ': el buddy no conoce este campo.'); continue; }
      const usual = defaults[key];
      if (typeof value !== typeof usual || Array.isArray(value) !== Array.isArray(usual)) {
        const kind = typeof usual === 'number' ? 'un número' : typeof usual === 'boolean' ? 'true o false'
          : Array.isArray(usual) ? 'una lista' : 'un texto';
        warn(file, at + ': tiene que ser ' + kind + '. El buddy usa el valor de fábrica.');
      } else if (RANGES[key]) {
        const [low, high] = RANGES[key];
        if (value < low || value > high) warn(file, `${at}: ${value} se sale de ${low} a ${high}. El buddy usa el límite más cercano.`);
        else if (key !== 'floor' && !Number.isInteger(value)) warn(file, at + ': los decimales se pierden.');
      } else if (WORDS[key] && !WORDS[key].includes(value)) {
        warn(file, `${at}: «${value}» no existe. Puede ser ${WORDS[key].join(', ')}.`);
      } else if (/^color2?$/.test(key) && !colorOf(value)) {
        warn(file, `${at}: «${value}» no es un color. Escríbelo como "#28eb78".`);
      }
    }
  }

  function checkMarkov(file, where, given, pools) {
    if (given === undefined) return;
    if (!isObject(given)) return warn(file, where + ': tiene que ser un objeto: { … }.');
    for (const [key, value] of Object.entries(given)) {
      const range = Object.hasOwn(MARKOV, key) && MARKOV[key];
      if (key === 'pool') {
        if (typeof value !== 'string' || !Object.hasOwn(pools, value)) warn(file, `${where}.pool: ${show(value)} no está en «pools» de pack.json.`);
      } else if (!range) {
        warn(file, `${where}.${key}: el buddy no conoce este campo.`);
      } else if (typeof value !== 'number' || value < range[0] || value > range[1]) {
        warn(file, `${where}.${key}: tiene que ser un número de ${range[0]} a ${range[1]}.`);
      }
    }
  }

  // ===== the files =====

  let total = 0;
  for (const [path, data] of files) {
    total += data.length + bytes(path) + String(data.length).length + 2;
    const parts = path.split('/');
    if (bytes(path) > LIMITS.path || parts.length > LIMITS.levels || /[^\x20-\x7e]|[\\:*?"<>|]/.test(path) ||
        parts.some((p) => p === '' || p[0] === '.' || p.endsWith('.new'))) {
      error(path, 'El buddy no puede guardar un archivo con ese nombre. Usa letras sin tildes, números y guiones.');
    }
    if (/^(sounds|media)\//.test(path) || /^faces\/(sprites\/|.*\.anim\.json$)/.test(path)) {
      warn(path, 'El buddy todavía no usa este archivo: solo ocupa espacio.');
    } else if (path.endsWith('.be') && path !== 'reflexes/main.be') {
      warn(path, 'El buddy solo carga reflexes/main.be.');
    }
  }
  if (files.size > LIMITS.files) error('', `Trae ${files.size} archivos y caben ${LIMITS.files}.`);
  if (total > LIMITS.bytes) error('', `Pesa ${Math.ceil(total / 1024)} KB y caben ${LIMITS.bytes / 1024}.`);

  // ===== pack.json =====

  if (!files.has('pack.json')) {
    error('pack.json', 'Falta este archivo, y sin él no es un pack.');
    return { errors, warnings };
  }
  if (files.get('pack.json').length > LIMITS.file) error('pack.json', 'Pasa de 64 KB.');
  const manifest = readObject('pack.json');
  if (!manifest) return { errors, warnings };

  for (const key of Object.keys(manifest)) {
    if (LATER.includes(key)) warn('pack.json', key + ': el buddy todavía no lo usa.');
    else if (!KNOWN.includes(key)) warn('pack.json', key + ': el buddy no conoce este campo.');
  }
  if (typeof manifest.name !== 'string' || !manifest.name || bytes(manifest.name) > LIMITS.name ||
      /[\u0000-\u001f]|^ | $/.test(manifest.name)) {
    warn('pack.json', `name: falta un nombre de hasta ${LIMITS.name} letras. En la lista saldrá otro.`);
  }
  if (manifest.id !== undefined && !(typeof manifest.id === 'string' && /^[a-z0-9]+(-[a-z0-9]+)*$/.test(manifest.id))) {
    warn('pack.json', 'id: usa minúsculas sin tildes, números y guiones, como "mi-gata".');
  }
  if (typeof manifest.api_level === 'number' && manifest.api_level > LIMITS.api) error('pack.json', `api_level: pide la versión ${manifest.api_level} y este buddy tiene la ${LIMITS.api}.`);

  if (manifest.language !== undefined && !(typeof manifest.language === 'string' && /^[a-z]{2}$/.test(manifest.language))) {
    warn('pack.json', 'language: son las dos letras del idioma en que le hablan, como "es". Así escrito, no se usa.');
  }

  const { voice } = manifest;
  if (voice !== undefined && !isObject(voice)) warn('pack.json', 'voice: tiene que ser un objeto: { … }.');
  for (const [key, id] of Object.entries(isObject(voice) ? voice : {})) {
    if (key === 'mode') warn('pack.json', 'voice.mode: el buddy todavía no lo lee.');
    else if (!VOICES.includes(key)) warn('pack.json', `voice.${key}: solo hay ${VOICES.join(' y ')}.`);
    else if (/^sk[_-]/.test(id)) error('pack.json', `voice.${key}: parece una clave de API. Bórrala antes de compartir el pack, y crea otra si ya lo hiciste.`);
    else if (!isVoice(id)) {
      warn('pack.json', `voice.${key}: ${key === 'openai' ? 'es una palabra, como "marin"' : 'es el «voice ID», letras y números, no el nombre'}. Así escrito, habla con la voz del dueño.`);
    }
  }

  const { brain } = manifest;
  if (brain !== undefined && !isObject(brain)) {
    warn('pack.json', 'brain: tiene que ser un objeto: { … }. Sin él, el buddy usa el carácter de fábrica.');
  } else {
    const said = (brain || {}).system_prompt;
    if (typeof said !== 'string' || !said.trim()) {
      warn('pack.json', 'brain.system_prompt: falta el carácter, y el buddy usa uno de fábrica, en inglés.');
    } else if (bytes(said) > LIMITS.prompt) {
      warn('pack.json', `brain.system_prompt: ocupa ${bytes(said)} bytes y caben ${LIMITS.prompt}. El buddy usa el carácter de fábrica.`);
    } else if (/[\u0000-\u0008\u000b\u000c\u000e-\u001f]/.test(said)) {
      warn('pack.json', 'brain.system_prompt: tiene un carácter que no es texto. El buddy usa el carácter de fábrica.');
    }
    if ((brain || {}).guardrails !== undefined) {
      warn('pack.json', 'brain.guardrails: el buddy todavía no lo lee. Escribe esas reglas en system_prompt.');
    }
  }

  let moods = Object.keys(BUILT_IN);
  if (manifest.moods !== undefined) {
    const all = isObject(manifest.moods) ? Object.entries(manifest.moods) : [];
    moods = all.filter(([name, m]) => isObject(m) && nameOk(name)).map(([name]) => name);
    if (!moods.length) error('pack.json', 'moods: no hay ninguna animación que sirva. Quita la sección para usar las de fábrica.');
    if (moods.length > LIMITS.entries) warn('pack.json', `moods: son ${moods.length} y caben ${LIMITS.entries}.`);
    for (const [name, mood] of all) {
      if (!moods.includes(name)) { warn('pack.json', `moods: «${name}» no se puede usar.`); continue; }
      checkFields('pack.json', `moods.${name}.`, mood, LIGHTS);
      if (!Array.isArray(mood.colors)) continue;
      if (mood.colors.length > LIMITS.colors) warn('pack.json', `moods.${name}.colors: caben ${LIMITS.colors} colores.`);
      for (const c of mood.colors) if (typeof c !== 'string' || !colorOf(c)) warn('pack.json', `moods.${name}.colors: ${show(c)} no es un color.`);
    }
  }

  // ===== the faces =====

  const { expressions } = manifest;
  const given = isObject(expressions) ? expressions.map : undefined;
  const mapPath = typeof given === 'string' && given && given[0] !== '/' && !given.includes('..') && !given.includes('pack.json')
    ? given : 'faces/expressions.json';
  if (given !== undefined && given !== mapPath) warn('pack.json', 'expressions.map: no es una ruta que sirva. El buddy usa ' + mapPath + '.');
  let faces = ['neutral', 'happy', 'curious', 'sleepy', 'surprised', 'angry', 'sad', 'suspicious'];
  let map = {};
  if (!files.has(mapPath)) {
    warn(mapPath, 'Falta este archivo: el buddy usa las caras de fábrica.');
  } else {
    if (files.get(mapPath).length > LIMITS.file) error(mapPath, 'Pasa de 64 KB.');
    map = readObject(mapPath);
    if (!map) return { errors, warnings };
    faces = [];
    for (const [name, face] of Object.entries(map)) {
      if (!isObject(face) || !nameOk(name)) { warn(mapPath, `«${name}» no se puede usar: el nombre o lo que tiene no sirven.`); continue; }
      faces.push(name);
      checkFields(mapPath, name + '.', face, REST, ['eye', 'use_markov', 'use_model', 'markov']);
      if (isObject(face.eye)) checkFields(mapPath, name + '.eye.', face.eye, EYE);
      else if (face.eye !== undefined) warn(mapPath, name + '.eye: tiene que ser un objeto: { … }.');
      if (typeof face.mood === 'string' && face.mood && !moods.includes(face.mood)) {
        warn(mapPath, `${name}.mood: «${face.mood}» no está en «moods» de pack.json. Las luces se quedan como estaban.`);
      }
      if (face.use_markov !== undefined && typeof face.use_markov !== 'boolean') warn(mapPath, name + '.use_markov: tiene que ser true o false.');
      if (face.use_model !== undefined) warn(mapPath, name + '.use_model: el buddy todavía no lo usa.');
    }
    if (faces.length > LIMITS.entries) warn(mapPath, `Son ${faces.length} caras y caben ${LIMITS.entries}: las últimas no están.`);
    faces.length = Math.min(faces.length, LIMITS.entries);
    if (!faces.includes('neutral')) error(mapPath, 'Falta la cara «neutral», y el buddy no usa un pack sin ella.');
    if (faces.reduce((n, f) => n + bytes(f) + 3, 0) > LIMITS.names) {
      warn(mapPath, 'Son muchos nombres para el cerebro: no podrá elegir las últimas caras, aunque los reflejos sí.');
    }
  }

  const { moments } = manifest;
  if (moments !== undefined && !isObject(moments)) warn('pack.json', 'moments: tiene que ser un objeto: { … }.');
  for (const [key, face] of Object.entries(isObject(moments) ? moments : {})) {
    if (!MOMENTS.includes(key)) warn('pack.json', `moments.${key}: solo hay ${MOMENTS.slice(0, -1).join(', ')} y ${MOMENTS.at(-1)}.`);
    else if (!faces.includes(face)) warn('pack.json', `moments.${key}: no hay ninguna cara ${show(face)}. El buddy usa «neutral».`);
  }

  const { phrases } = manifest;
  if (phrases !== undefined && !isObject(phrases)) warn('pack.json', 'phrases: tiene que ser un objeto: { … }.');
  for (const [key, text] of Object.entries(isObject(phrases) ? phrases : {})) {
    if (!PHRASES.includes(key)) warn('pack.json', `phrases.${key}: solo hay ${PHRASES.slice(0, -1).join(', ')} y ${PHRASES.at(-1)}.`);
    else if (typeof text !== 'string' || bytes(text) > LIMITS.line) {
      warn('pack.json', `phrases.${key}: tiene que ser un texto de ${LIMITS.line} bytes como máximo. El buddy usa la suya.`);
    }
  }

  // ===== the sentences =====

  const pools = isObject(manifest.pools) ? manifest.pools : {};
  if (Object.keys(pools).length > LIMITS.pools) warn('pack.json', `pools: caben ${LIMITS.pools}.`);
  for (const [name, members] of Object.entries(pools)) {
    if (!Array.isArray(members)) { warn('pack.json', `pools.${name}: tiene que ser una lista de caras.`); continue; }
    const lost = members.filter((m) => !faces.includes(m));
    if (lost.length) warn('pack.json', `pools.${name}: no hay ninguna cara ${quoted(lost)}.`);
  }
  checkMarkov('pack.json', 'markov', manifest.markov, pools);

  const banks = new Map();
  let said = 0;
  for (const name of faces) {
    checkMarkov(mapPath, name + '.markov', (map[name] || {}).markov, pools);
    const file = bankFile(name);
    if (!file) { warn(mapPath, `«${name}» no puede tener frases propias: su nombre tiene una letra que no cabe en un archivo.`); continue; }
    const path = 'lines/' + file;
    if (banks.has(path)) { warn(path, `Lo comparten ${quoted([banks.get(path), name])}.`); continue; }
    banks.set(path, name);
    if (!files.has(path)) {
      const own = Object.hasOwn(map, name) && map[name].use_markov === true;
      if (own) error(path, `Faltan las frases de «${name}», y tiene use_markov, que las mezcla. Escríbelas o quita use_markov.`);
      else warn(path, `Faltan las frases de «${name}»: el buddy dirá ${name === 'neutral' ? '«...» cuando no tenga otra' : 'las de «neutral»'}.`);
      continue;
    }
    if (files.get(path).length > LIMITS.file) { warn(path, 'Pasa de 64 KB, y el buddy no lo lee.'); continue; }
    const text = read(path);
    if (text === null) continue;
    const lines = text.replace(/^\ufeff/, '').split(/\r?\n/).map((s) => s.trim());
    const long = lines.map((s, i) => (bytes(s) > LIMITS.line ? i + 1 : 0)).filter(Boolean);
    if (long.length) {
      warn(path, `El buddy se salta ${long.length === 1 ? 'la línea' : 'las líneas'} ${long.slice(0, 5).join(', ')}${long.length > 5 ? '…' : ''}: ` +
        `pasa${long.length === 1 ? '' : 'n'} de ${LIMITS.line} bytes. Las tildes y la ñ cuentan doble.`);
    }
    if (!lines.some((s) => s && bytes(s) <= LIMITS.line)) warn(path, `No tiene frases: el buddy dirá ${name === 'neutral' ? '«...»' : 'las de «neutral»'}.`);
    said += bytes(text);
  }
  if (said > LIMITS.lines) warn('lines/', `Son demasiadas frases: caben ${LIMITS.lines / 1024} KB entre todas las caras.`);
  for (const path of files.keys()) {
    if (path.startsWith('lines/') && !banks.has(path) && !errors.some((e) => e.file === path)) warn(path, 'Ninguna cara usa este archivo. Se tiene que llamar como la cara, sin tildes.');
  }

  // ===== the reflexes =====

  const script = 'reflexes/main.be';
  if (!files.has(script)) {
    warn(script, 'Falta este archivo: el buddy no reaccionará a nada.');
    return { errors, warnings };
  }
  if (files.get(script).length > LIMITS.script) {
    // And no more about it: looking for the end of a comment is slow in a big one.
    error(script, 'Pasa de 32 KB, y el buddy no lo carga.');
    return { errors, warnings };
  }
  const code = withoutComments(read(script) || '');
  const literals = (call) => {
    const found = new Set();
    const pattern = new RegExp('\\bbuddy\\.' + call.replace('.', '\\.') + '\\s*\\(\\s*(?:"([^"\\\\\\n]*)"|\'([^\'\\\\\\n]*)\')\\s*[,)]', 'g');
    for (const m of code.matchAll(pattern)) found.add(m[1] ?? m[2]);
    return [...found];
  };
  for (const name of literals('face.emotion')) if (!faces.includes(name)) warn(script, `buddy.face.emotion("${name}"): no hay ninguna cara con ese nombre.`);
  for (const name of literals('line')) if (name && !faces.includes(name)) warn(script, `buddy.line("${name}"): no hay ninguna cara con ese nombre.`);
  for (const name of literals('led.mood')) if (!moods.includes(name)) warn(script, `buddy.led.mood("${name}"): no hay ninguna animación con ese nombre.`);
  for (const name of literals('emit')) if (RESERVED.test(name)) warn(script, `buddy.emit("${name}"): ese evento es del firmware, y un reflejo no lo puede publicar.`);

  const own = literals('emit');
  for (const name of literals('on')) {
    const space = name.split('.')[0] + '.';
    if (name === '*' || EVENTS.includes(name) || own.includes(name) || !EVENTS.some((e) => e.startsWith(space))) continue;
    if (!name.endsWith('.*')) warn(script, `buddy.on("${name}"): el buddy no tiene ese evento, así que nunca pasará.`);
  }

  const bare = code.replace(/"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'/g, '""');
  const calls = new Set([...bare.matchAll(/\bbuddy\.((?:face\.|led\.)?\w+)\s*\(/g)].map((m) => m[1]));
  // A script can add its own.
  for (const call of calls) {
    if (!CALLS.includes(call) && !new RegExp('\\bbuddy\\.' + call.replace('.', '\\.') + '\\s*=[^=]').test(bare)) {
      warn(script, `buddy.${call}() no existe, y el reflejo falla al llegar ahí.`);
    }
  }
  for (const [, name] of bare.matchAll(/^[ \t]*import[ \t]+(\w+)/gm)) if (!MODULES.includes(name)) warn(script, `import ${name}: solo se pueden importar ${MODULES.join(', ')}.`);
  for (const name of ['open', 'bytes']) if (new RegExp('(?<![\\w.])' + name + '\\s*\\(').test(bare)) warn(script, name + '() no está disponible en los reflejos.');
  return { errors, warnings };
}
