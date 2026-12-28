// The POSIX rule the page gives the buddy, for every zone there is and three years
// of hours, against the browser's own clock.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';

const { knowsZone, posixRule, zones } = await import(new URL('../components/webui/www/zone.js', import.meta.url));

assert(knowsZone('America/Bogota') && !knowsZone('Foo/Bar'));

const now = Date.UTC(2026, 11, 28);
assert.equal(posixRule('America/Bogota', now), '<-05>5');
assert.equal(posixRule('Asia/Kolkata', now), '<+0530>-5:30');
assert.equal(posixRule('UTC', now), '<+00>0');
assert.equal(posixRule('Europe/Madrid', now), '<+01>-1<+02>-2,M3.5.0/2,M10.5.0/3');
assert.equal(posixRule('America/New_York', now), '<-05>5<-04>4,M3.2.0/2,M11.1.0/2');

// The same moments as the browser sees them, and as the C library does with the rule.
// Not with its own list of zones: that one can be older or newer than the browser's.
const moments = [];
for (let at = Date.UTC(2027, 0, 1); at < Date.UTC(2030, 0, 1); at += 7 * 3600e3) moments.push(at);
const input = moments.map((at) => '@' + at / 1000).join('\n');
const library = (TZ) => execFileSync('date', ['-f', '-', '+%F %H:%M'],
  { input, env: { ...process.env, TZ }, encoding: 'utf8', maxBuffer: 1e8 }).trim();
const browser = (timeZone) => {
  const format = new Intl.DateTimeFormat('sv-SE', { timeZone, dateStyle: 'short', timeStyle: 'short' });
  return moments.map((at) => format.format(at)).join('\n');
};

const wrong = [];
for (const zone of zones()) {
  const rule = posixRule(zone, now);
  // What config.cpp takes, and what newlib can read: no negative hours.
  assert.match(rule, /^[A-Za-z0-9<>+\-,./:]{1,64}$/, zone);
  assert.doesNotMatch(rule, /\/-/, zone);
  if (browser(zone) !== library(rule)) wrong.push(zone);
}
// Ramadan moves the clocks of Palestine, and the change in Greenland would need
// negative hours. Those keep the offset of the day they were saved.
console.log('no rule for:', wrong.join(', ') || 'none');
assert(wrong.every((zone) => ['Asia/Gaza', 'Asia/Hebron', 'America/Godthab', 'America/Nuuk', 'America/Scoresbysund'].includes(zone)));
console.log('zone: ok');
