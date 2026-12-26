// The programs people saved with blocks have to keep opening, and to keep
// writing the same Berry: the page refuses to show blocks that say something
// else than the code they came with. Run from anywhere: node test_blocks.mjs
//
// The files in test_blocks/ are such programs, and between them have every block
// there is: v1.be the first ones, and a file for those added later. If this fails
// after changing a block, people's programs broke too: do not rewrite a file to
// make it pass. A new block goes in a file of its own.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { createRequire } from 'node:module';

const www = new URL('../components/webui/www/', import.meta.url);
const require = createRequire(import.meta.url);
globalThis.Blockly = require(new URL('blockly/blockly_compressed.js', www).pathname);
require(new URL('blockly/blocks_compressed.js', www).pathname);
Blockly.setLocale(require(new URL('blockly/es.js', www).pathname));
const { check, defineBlocks, EXAMPLES, toBerry } = await import(new URL('blockdefs.js', www));
const { digest, join, split } = await import(new URL('program.js', www));
defineBlocks();

function berry(program) {
  check(program);
  const ws = new Blockly.Workspace();
  try {
    Blockly.serialization.workspaces.load(program, ws);
    return toBerry(ws);
  } finally {
    ws.dispose();
  }
}
const program = (...blocks) => ({ blocks: { languageVersion: 0, blocks } });
const when = (EVENT, block, type = 'when') => ({ type, fields: { EVENT }, inputs: { DO: { block } } });
const words = (T) => ({ type: 'words', fields: { T } });
const put = (type, block) => ({ type, inputs: { X: { block } } });
const two = (type, a, b, fields) => ({ type, fields, inputs: { A: { block: a }, B: { block: b } } });
const line = (p, i) => berry(p).trimEnd().split('\n').at(-1 - i).trim();

// A saved program
const saved = readFileSync(new URL('test_blocks/v1.be', import.meta.url), 'utf8');
const read = split(saved);
assert.equal(berry(read.program.blocks), read.code);
assert.equal(join(read.program), saved);
assert.equal(join({ code: read.code, blocks: read.program.blocks }), saved);
const added = readFileSync(new URL('test_blocks/line.be', import.meta.url), 'utf8');
assert.equal(berry(split(added).program.blocks), split(added).code);
assert.equal(join(split(added).program), added);
const known = (type) => { try { check(program({ type })); return true; } catch { return false; } };
for (const type of Object.keys(Blockly.Blocks).filter(known)) {
  assert((saved + added).includes(`"type":"${type}"`), 'not in test_blocks/: ' + type);
}

// v1.be has one choice of each menu; these are all the others of version 1
const menus = {
  when: ['EVENT', 'touch.down touch.poke touch.pet touch.hold nfc.tag nfc.text nfc.gone brain.thinking brain.idle brain.error'],
  face_menu: ['X', 'neutral happy curious sleepy surprised angry sad suspicious huraño'],
  light_menu: ['X', 'calm excited thinking off intense'],
  compare: ['OP', '== != < <= > >='],
  text_is: ['OP', 'is not starts'],
  and_or: ['OP', '&& ||'],
  math: ['OP', '+ - *'],
};
for (const [type, [field, values]] of Object.entries(menus)) {
  const there = new Blockly.Workspace().newBlock(type).getField(field).getOptions().map(([, value]) => value);
  for (const value of values.split(' ')) assert(there.includes(value), type + ' lost ' + value);
}

// The code does not depend on what was connected first, which is not saved
{
  const ws = new Blockly.Workspace();
  const [low, high] = ['meta', 'cuenta'].map((name) => ws.getVariableMap().createVariable(name, 'Number'));
  const counter = (v) => { const b = ws.newBlock('counter'); b.setFieldValue(v.getId(), 'VAR'); return b; };
  const top = ws.newBlock('when');
  const branch = ws.newBlock('controls_if');
  const compare = ws.newBlock('compare');
  top.getInput('DO').connection.connect(branch.previousConnection);
  branch.getInput('IF0').connection.connect(compare.outputConnection);
  compare.getInput('B').connection.connect(counter(high).outputConnection);
  compare.getInput('A').connection.connect(counter(low).outputConnection);
  assert.equal(berry(Blockly.serialization.workspaces.save(ws)), toBerry(ws));
}

// Edited by hand: the blocks no longer tell the truth
assert.equal(split(saved.replace('happy', 'sad')).program, null);
// From a page newer than this one: kept, and not opened
const newer = 'x = 1\n# blocks:2:whatever it is\n';
assert.equal(split(newer).code, 'x = 1\n');
assert.equal(split(newer).program.blocks, null);
assert.equal(join(split(newer).program), newer);

// Right digest, and not a program
for (const json of ['null', '[]', '7', '{"blocks":null}', '{"blocks":{"blocks":{}}}', '{"blocks":{"blocks":[]},"variables":{}}', '{oops']) {
  const text = 'x = 1\n# blocks:1:' + digest('x = 1\n') + ':' + json + '\n';
  assert.equal(split(text).program.blocks, null, json);
  assert.equal(join(split(text).program), text);
}

// A face this page does not have must not pass for another one: the code differs
const proud = when('touch.pet', put('face', { type: 'face_menu', fields: { X: 'orgulloso' } }));
assert(!berry(program(proud)).includes('orgulloso'));

// What a script from somebody else could bring
assert.throws(() => check(program({ type: 'controls_if', extraState: { elseIfCount: 1e9 } })), /branches/);
const some = { type: 'controls_if', extraState: { elseIfCount: 400 } };
check(program(some));
assert.throws(() => check(program(some, some)), /branches/);
assert.throws(() => check(program(when('touch.pet', { type: 'procedures_callnoreturn' }))), /unknown block/);

// Berry gives up after a dozen parentheses one inside another
let long = words('a');
for (let i = 0; i < 30; i++) long = two('join', words('b'), long);
assert(!/\("/.test(line(program(when('touch.pet', put('say', long))), 1).slice('buddy.say('.length)));
let all = { type: 'not' };
for (let i = 0; i < 30; i++) all = two('and_or', { type: 'not' }, all, { OP: '&&' });
assert(!berry(program(when('touch.pet', { type: 'controls_if', inputs: { IF0: { block: all } } }))).includes('('.repeat(2)));

// What a card says goes to the brain as data
const card = program(when('nfc.text', put('ask', two('join', words('Dice: '), { type: 'payload' }))));
assert.equal(line(card, 1), `buddy.ask("Dice: " + dato(ev['payload']))`);

// A reflex that causes its own event would never end
for (const [event, block, type] of [['brain.error', 'ask'], ['brain.idle', 'ask'],
  ['*', 'say', 'when_other'], ['speech.*', 'say', 'when_other'], ['speech.line', 'line', 'when_other'], ['face.say', 'line', 'when_other'], ['face.emotion', 'face', 'when_other']]) {
  assert(!berry(program(when(event, put(block, words('x')), type))).includes('buddy.' + block), event);
}
assert(berry(program(when('brain.error', put('say', words('x'))))).includes('buddy.say("x")'));

// Without its shadows, which Blockly only knows how to load in a browser
const solid = (v) => (Array.isArray(v) ? v.map(solid) : !v || typeof v !== 'object' ? v
  : Object.fromEntries(Object.entries(v).filter(([k]) => k !== 'shadow' || !v.block)
    .map(([k, it]) => [k === 'shadow' ? 'block' : k, solid(it)])));
for (const example of Object.values(EXAMPLES)) assert(berry(solid(example)).startsWith('# Hecho'));
console.log('blocks: all good');
