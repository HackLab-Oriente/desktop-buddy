// The check of a pack, in the page and in tools/validar-pack.mjs: what it finds,
// and that its limits are still the firmware's. Run from anywhere.

import assert from 'node:assert/strict';
import { readdirSync, readFileSync } from 'node:fs';

const firmware = new URL('../', import.meta.url);
const www = new URL('components/webui/www/', firmware);
const { bankFile, CALLS, checkPack, EVENTS, LIMITS, MARKOV, MOMENTS, PHRASES } = await import(new URL('packcheck.js', www));
const { RANGES, WORDS } = await import(new URL('face.js', www));
const { fromZip, toZip } = await import(new URL('packfile.js', www));
const source = (path) => readFileSync(new URL(path, firmware), 'utf8');

// ===== the firmware's own numbers =====
const parse = source('components/pack/pack_parse.h');
const ranges = [...parse.matchAll(/get_(?:int|float)\((?:eye|it), "(\w+)", [\w.]+, ([\w.-]+), ([\w.-]+)\)/g)];
assert.equal(ranges.length, Object.keys(RANGES).length);
for (const [, key, low, high] of ranges) {
  assert.equal(RANGES[key][1], parseFloat(high), key);
  if (key !== 'period_ms') assert.equal(RANGES[key][0], parseFloat(low), key);   // kMinPeriodMs
}
for (const [name, key] of [['kShapes', 'shape'], ['kFills', 'fill'], ['kMouths', 'mouth'], ['kPupils', 'pupil'], ['kAnims', 'anim']]) {
  const list = parse.match(new RegExp(name + '\\[\\] = \\{([^}]*)\\}'))[1];
  assert.deepEqual(WORDS[key], [...list.matchAll(/"(\w+)"/g)].map((m) => m[1]), name);
}
const number = (path, name) => {
  const found = source(path).match(new RegExp('\\b' + name + ' = ([\\d *]+);'));
  assert(found, name + ' is not in ' + path);
  return found[1].split('*').reduce((n, x) => n * Number(x), 1);
};
const lines = 'components/lines/include/lines.h';
for (const [limit, path, name] of [
  ['entries', 'components/pack/pack_parse.h', 'kMaxEntries'], ['colors', 'components/pack/pack_parse.h', 'kMaxColors'],
  ['name', 'components/pack/pack_parse.h', 'kMaxName'], ['depth', 'components/pack/pack_parse.h', 'kMaxDepth'],
  ['prompt', 'components/pack/pack_parse.h', 'kMaxSystemPrompt'], ['pools', 'components/pack/pack_lines.h', 'kMaxPools'],
  ['lines', 'components/pack/pack_lines.h', 'kMaxLinesBytes'], ['line', lines, 'kMaxLineBytes'],
  ['api', 'components/pack/pack_edit.h', 'kApiLevel'], ['file', 'components/pack/pack.cpp', 'kMaxFileBytes'],
  ['bytes', 'components/pack/pack.cpp', 'kMaxPackBytes'], ['files', 'components/pack/pack_store.h', 'kMaxFiles'],
  ['levels', 'components/pack/pack_store.cpp', 'kMaxLevels'], ['names', 'components/brain/brain_request.h', 'kMaxFacesBytes'],
  ['script', 'components/berry_host/include/berry_host.h', 'kMaxScriptBytes'],
]) assert.equal(LIMITS[limit], number(path, name), limit);
assert.equal(MARKOV.max_words[1], number(lines, 'kMaxWords'));
assert.equal(MARKOV.no_repeat_last[1], number(lines, 'kMaxNoRepeat'));
assert(parse.includes(`kPhrases[] = {${PHRASES.map((p) => `"${p}"`).join(', ')}}`), 'phrases');
for (const moment of MOMENTS) assert(parse.includes(`get_string(moments, "${moment}"`), moment);

const prelude = source('components/berry_host/berry_host.cpp');
assert.deepEqual([...prelude.matchAll(/^buddy\.([\w.]+) = def/gm)].map((m) => m[1]).sort(), [...CALLS].sort());
const registry = source('../docs/event-registry.md').split('## Eventos actuales')[1].split('## Eventos propuestos')[0];
// Both ways: one that nobody publishes yet is one that a reflex waits for in vain.
assert.deepEqual([...registry.matchAll(/^\| `([\w.]+)`/gm)].map((m) => m[1]).sort(), [...EVENTS].sort());

// ===== the packs of the repository =====
function folder(path) {
  const root = new URL('../' + path + '/', firmware);
  const files = new Map();
  for (const entry of readdirSync(root, { recursive: true, withFileTypes: true })) {
    if (!entry.isFile() || entry.name.startsWith('.')) continue;
    const full = (entry.parentPath ?? entry.path).replace(/\/?$/, '/') + entry.name;
    files.set(full.slice(root.pathname.length), readFileSync(full));
  }
  return files;
}
const zero = folder('packs/zero');
assert(zero.has('lines/hurano.txt'));
assert.deepEqual(checkPack(zero), { errors: [], warnings: [] });
assert.deepEqual(checkPack(await fromZip(toZip(zero, 'zero'))), { errors: [], warnings: [] });

// The example that people give to their AI.
const example = source('../packs/crear-con-ia.md').match(/```berry\n([\s\S]*?)```/)[1];
assert.deepEqual(checkPack(new Map([...zero, ['reflexes/main.be', Buffer.from(example)]])), { errors: [], warnings: [] });

// ===== what it finds =====
const json = (path, edit) => {
  const value = JSON.parse(zero.get(path));
  edit(value);
  return { [path]: JSON.stringify(value) };
};
const pack = (edit) => json('pack.json', edit);
const faces = (edit) => json('faces/expressions.json', edit);
const be = (code) => ({ 'reflexes/main.be': code });

function check(changes) {
  const files = new Map(zero);
  for (const [path, text] of Object.entries(changes)) {
    if (text === null) files.delete(path);
    else files.set(path, typeof text === 'string' ? Buffer.from(text) : text);
  }
  return checkPack(files);
}
// One thing wrong is one line said, and it is about that.
function finds(kind, changes, file, words) {
  const { errors, warnings } = check(changes);
  const found = kind === 'error' ? errors : warnings;
  const all = JSON.stringify([errors, warnings]);
  assert.equal(errors.length + warnings.length, 1, words + ': ' + all);
  assert(found[0] && found[0].file === file && found[0].text.includes(words), words + ': ' + all);
}
const map = 'faces/expressions.json';
const main = 'reflexes/main.be';

finds('error', { 'pack.json': null }, 'pack.json', 'Falta');
finds('error', { 'pack.json': '{' }, 'pack.json', 'JSON');
finds('error', { 'pack.json': '[]' }, 'pack.json', 'objeto');
finds('error', { 'pack.json': Buffer.from('{"name":"\xf1"}', 'latin1') }, 'pack.json', 'UTF-8');
finds('error', { 'pack.json': '{"a":' + '['.repeat(21) + ']'.repeat(21) + '}' }, 'pack.json', 'niveles');
finds('error', pack((p) => { p.api_level = 2; }), 'pack.json', 'api_level');
finds('error', { [map]: '{"neutral":' }, map, 'JSON');
finds('error', { [map]: '{"neutral":{}}\0' }, map, 'nulo');
finds('error', { 'lines/ñ.txt': 'Hola.', 'lines/happy.txt': zero.get('lines/happy.txt') }, 'lines/ñ.txt', 'nombre');
finds('warning', be('buddy.dance()'), main, 'buddy.dance()');
finds('warning', be('import os'), main, 'import os');
finds('warning', be("open('/x')"), main, 'open()');
finds('error', be('# ' + 'x'.repeat(33 * 1024)), main, '32 KB');
const nobody = check(faces((f) => { delete f.neutral; }));
assert(nobody.errors.length === 1 && nobody.errors[0].text.includes('neutral'));

finds('warning', pack((p) => { p.mood = p.moods; }), 'pack.json', 'mood:');
finds('warning', pack((p) => { p.senses = {}; }), 'pack.json', 'todavía');
assert.deepEqual(check(pack((p) => { p.voice = { elevenlabs: 'AbCdEf0123456789wxYZ', openai: 'marin' }; })), { errors: [], warnings: [] });
finds('warning', pack((p) => { p.voice = { elevenlabs: 'Mi voz' }; }), 'pack.json', 'voice.elevenlabs');
finds('error', pack((p) => { p.voice = { elevenlabs: 'sk_0123' }; }), 'pack.json', 'clave de API');
finds('warning', pack((p) => { p.voice = { mode: 'live' }; }), 'pack.json', 'todavía');
finds('warning', pack((p) => { p.voice = { voice_id: 'x' }; }), 'pack.json', 'voice.voice_id');
finds('warning', pack((p) => { p.id = 'Mi Gata'; }), 'pack.json', 'id:');
finds('warning', pack((p) => { p.language = 'es-CO'; }), 'pack.json', 'language:');
assert.deepEqual(check(pack((p) => { delete p.language; })), { errors: [], warnings: [] });   // it guesses
finds('warning', pack((p) => { delete p.name; }), 'pack.json', 'name:');
finds('warning', pack((p) => { delete p.brain; }), 'pack.json', 'carácter');
finds('warning', pack((p) => { p.brain.system_prompt = 'ñ'.repeat(513); }), 'pack.json', '1026');
finds('warning', pack((p) => { p.moments.thinking = 'pensativo'; }), 'pack.json', 'moments.thinking');
finds('warning', pack((p) => { p.moments.sleeping = 'sad'; }), 'pack.json', 'moments.sleeping');
finds('warning', pack((p) => { p.moods.calm.anim = 'toString'; }), 'pack.json', 'toString');
finds('warning', pack((p) => { p.moods.calm.period_ms = '3200'; }), 'pack.json', 'un número');
finds('warning', pack((p) => { p.moods.calm.colors = ['rojo']; }), 'pack.json', 'rojo');
finds('warning', pack((p) => { p.markov.order = 9; }), 'pack.json', 'markov.order');
finds('warning', pack((p) => { p.pools = { a: ['nadie'] }; }), 'pack.json', 'nadie');
finds('warning', faces((f) => { f.happy.eye.width = 9000; }), map, 'happy.eye.width');
finds('warning', faces((f) => { f.happy.eye = 7; }), map, 'happy.eye');
finds('warning', faces((f) => { f.happy.colour = '#fff'; }), map, 'happy.colour');
finds('warning', faces((f) => { f.happy.color = '#fff'; }), map, '#fff');
finds('warning', faces((f) => { f.happy.mood = 'fiesta'; }), map, 'fiesta');
finds('error', { 'lines/happy.txt': null }, 'lines/happy.txt', 'use_markov');
const plain = faces((f) => { for (const face of Object.values(f)) delete face.use_markov; });
finds('warning', { ...plain, 'lines/happy.txt': null }, 'lines/happy.txt', 'las de «neutral»');
finds('warning', { ...plain, 'lines/neutral.txt': null }, 'lines/neutral.txt', '«...»');
// The buddy takes these, so they must not stop an upload.
finds('warning', { 'lines/happy.txt': Buffer.from('Ma\xf1ana.', 'latin1') }, 'lines/happy.txt', 'UTF-8');
finds('warning', { [main]: Buffer.from('# \xf1\n', 'latin1') }, main, 'UTF-8');
finds('warning', { [map]: zero.get(map) + ' ,' }, map, 'JSON');
finds('warning', { [map]: String(zero.get(map)).replace('{', '{ "a\tb": {"use_markov": false},') .replace('"a\tb"', '"happy"').replace('"use_markov": false', '"mood": "ca\tlm"') }, map, 'JSON');
// And these it does not.
finds('error', pack((p) => { p.name = '\ud800'; }), 'pack.json', 'emoji');
const crowd = Object.fromEntries([...Array(64).keys()].map((i) => ['f' + i, {}]));
assert(check({ [map]: JSON.stringify({ ...crowd, neutral: {} }) }).errors.some((e) => e.text.includes('neutral')));
// It threw, and the page blamed the connection.
const odd = { toString: 1, valueOf: 1 };
checkPack(new Map(Object.entries({
  'pack.json': { name: odd, id: odd, api_level: odd, brain: odd, voice: odd, markov: { pool: odd, order: odd }, pools: { a: [odd] },
    moods: { calm: { colors: [odd], anim: odd } }, moments: { thinking: odd }, expressions: { map: odd } },
  [map]: { neutral: { mood: odd, color: odd, eye: { shape: odd }, markov: { pool: odd } }, happy: odd },
}).map(([path, value]) => [path, Buffer.from(JSON.stringify(value))])));
// 9 s of a frozen tab, and 0.5 s with the size it may have.
const slow = performance.now();
check(be('#-\n'.repeat(80000)));
check(be('\n'.repeat(32 * 1024)));
assert(performance.now() - slow < 400, 'too slow');
finds('warning', { 'lines/happy.txt': '\n \n' }, 'lines/happy.txt', 'No tiene frases');
finds('warning', { 'lines/happy.txt': 'Hola.\n' + 'ñ'.repeat(61) }, 'lines/happy.txt', 'línea 2');
finds('warning', { 'lines/hapy.txt': 'Hola.' }, 'lines/hapy.txt', 'Ninguna cara');
finds('warning', { 'sounds/a.wav': 'x' }, 'sounds/a.wav', 'todavía');
finds('warning', { [main]: null }, main, 'no reaccionará');
finds('warning', be("buddy.face.emotion('triste')"), main, 'triste');
finds('warning', be('buddy.led.mood("fiesta")'), main, 'fiesta');
finds('warning', be("buddy.emit('pack.changed', 'x')"), main, 'pack.changed');
for (const name of ['touch.down', 'touch.hold', 'voice.idle', 'timer.reminder'])
  finds('warning', be(`buddy.emit('${name}', '')`), main, name);
finds('warning', be("buddy.on('touch.pett', def (ev) end)"), main, 'touch.pett');

// What is right, or nobody can know from here.
const fine = [
  '# buddy.dance() and open()\n#- import os -#\nbuddy.say("buddy.dance() open() # no")',
  "buddy.on('*', def (ev) end)\nbuddy.on('touch.*', def (ev) end)\nbuddy.on('gato.siesta', def (ev) end)",
  "buddy.emit('touch.doble', '')\nbuddy.on('touch.doble', def (ev) end)",
  "var x = 'happy'\nbuddy.face.emotion(x)\nbuddy.face.emotion('hap' + 'py')\nbuddy.line()",
  'buddy.saluda = def () buddy.say("Hola.") end\nbuddy.saluda()',
  "import string\nimport math\nvar reopen = def () end\nreopen()",
];
for (const code of fine) assert.deepEqual(check(be(code)), { errors: [], warnings: [] }, code);
// With nothing but a manifest the buddy still has a face.
assert.deepEqual(checkPack(new Map([['pack.json', Buffer.from('{}')]])).errors, []);
// Names that every object has.
for (const name of ['constructor', '__proto__', 'toString']) {
  assert.equal(check({ 'pack.json': `{"name":"a","brain":{"system_prompt":"b"},"${name}":1}`, [map]: '{"neutral":{}}' })
    .warnings.filter((w) => w.text.startsWith(name + ':')).length, 1, name);
  assert(check({ [map]: `{"neutral":{"${name}":1}}` }).warnings.some((w) => w.text.includes(`neutral.${name}: el buddy no conoce`)), name);
}

assert.equal(bankFile('huraño'), 'hurano.txt');
assert.equal(bankFile('huran\u0303o'), 'hurano.txt');
assert.equal(bankFile('Áüÿ'), 'Auy.txt');
for (const name of ['ß', '日', '\u0303']) assert.equal(bankFile(name), '', name);

console.log('pack check: all tests passed');
