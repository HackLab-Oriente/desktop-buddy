// The technical clocks are drawn twice, in the firmware and for the preview of the page:
// the same names everywhere, and the same digits.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const at = (path) => new URL('../components/' + path, import.meta.url);
const read = (path) => readFileSync(at(path), 'utf8');
const { DOTS, LIT, STYLES, WAYS } = await import(at('webui/www/clocks.js'));
const words = (text) => [...text.matchAll(/"([a-z]+)"/g)].map((m) => m[1]);
const numbers = (text) => [...text.matchAll(/0x[0-9A-F]+|\d+/g)].map((m) => Number(m[0]));
const part = (text, from, to) => {
  const start = text.indexOf(from) + from.length;
  assert(start >= from.length, 'there is no ' + from);
  return text.slice(start, text.indexOf(to, start));
};

const drawn = read('expressions/lab_clocks.h');
assert.deepEqual(words(part(drawn, 'kNames[kStyles] = {', '}')), STYLES);
assert.deepEqual(words(part(read('config/config.cpp'), 'const char* style : {', '}')), ['line', 'stack', ...STYLES]);
const options = part(read('webui/www/actions.html'), '<select id="style"', '</select>');
assert.deepEqual([...options.matchAll(/value="([a-z]+)"/g)].map((m) => m[1]), ['line', 'stack', ...STYLES]);

assert.deepEqual(numbers(part(drawn, 'kDots[10][7] = {', ';')), DOTS.flat());
assert.deepEqual(numbers(part(drawn, 'kLit[10] = {', '}')), LIT);
assert.deepEqual(numbers(part(drawn, 'kWays[10] = {', '}')), WAYS);
console.log(`clocks: ${STYLES.length} styles OK`);
