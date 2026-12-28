// The time zone, as the buddy needs it: it has no list of zones, only the C
// library, which takes a POSIX rule such as "<-05>5" or
// "<+01>-1<+02>-2,M3.5.0/2,M10.5.0/3". The browser has the list but not the rule, so
// it is worked out from when the browser's own clock changes.
//
// Apart from the page so that host_test/test_zone.mjs can run it.

const MINUTE = 60000;
const DAY = 24 * 60 * MINUTE;
const YEARS = 5;   // a rule has to be right for this long

// Minutes ahead of UTC.
function offsets(zone) {
  const format = new Intl.DateTimeFormat('en-US', {
    timeZone: zone, hourCycle: 'h23', year: 'numeric', month: 'numeric', day: 'numeric', hour: 'numeric', minute: 'numeric',
  });
  return (at) => {
    const p = Object.fromEntries(format.formatToParts(at).map(({ type, value }) => [type, Number(value)]));
    return Math.round((Date.UTC(p.year, p.month - 1, p.day, p.hour, p.minute) - Math.floor(at / MINUTE) * MINUTE) / MINUTE);
  };
}

function changes(offset, from, to) {
  const found = [];
  for (let at = from; at < to; at += 7 * DAY) {
    let low = at;
    let high = Math.min(at + 7 * DAY, to);
    if (offset(low) === offset(high)) continue;
    while (high - low > MINUTE) {
      const middle = low + Math.floor((high - low) / 2 / MINUTE) * MINUTE;
      if (offset(middle) === offset(low)) low = middle;
      else high = middle;
    }
    found.push({ at: high, before: offset(low), after: offset(high) });
  }
  return found;
}

// "Mm.w.d/time" for the same change in several years, or null if no rule fits.
function rule(times) {
  // Midnight can be 24:00 of the day before, which falls in another week.
  for (const back of [0, 1]) {
    const days = times.map(({ at, before }) => {
      const wall = new Date(at + before * MINUTE);
      const day = new Date(Date.UTC(wall.getUTCFullYear(), wall.getUTCMonth(), wall.getUTCDate() - back));
      const last = new Date(Date.UTC(day.getUTCFullYear(), day.getUTCMonth() + 1, 0)).getUTCDate();
      return {
        month: day.getUTCMonth() + 1, week: Math.ceil(day.getUTCDate() / 7), last: day.getUTCDate() + 7 > last,
        weekday: day.getUTCDay(), minutes: (wall - day) / MINUTE,
      };
    });
    const [first] = days;
    if (days.some((d) => d.month !== first.month || d.weekday !== first.weekday || d.minutes !== first.minutes)) continue;
    const week = days.every((d) => d.last) ? 5 : days.every((d) => d.week === first.week) ? first.week : 0;
    if (!week) continue;
    const minutes = first.minutes % 60;
    return `M${first.month}.${week}.${first.weekday}/${Math.floor(first.minutes / 60)}` +
      (minutes ? ':' + String(minutes).padStart(2, '0') : '');
  }
  return null;
}

const two = (n) => String(n).padStart(2, '0');

// The name is the offset, and what POSIX counts is how far behind UTC it is.
function side(minutes) {
  const size = Math.abs(minutes);
  const rest = size % 60;
  return '<' + (minutes < 0 ? '-' : '+') + two(Math.floor(size / 60)) + (rest ? two(rest) : '') + '>' +
    (minutes > 0 ? '-' : '') + Math.floor(size / 60) + (rest ? ':' + two(rest) : '');
}

// Where no rule fits, today's offset: right until the clocks there change.
export function posixRule(zone, now = Date.now()) {
  const offset = offsets(zone);
  const fixed = side(offset(now));
  const year = new Date(now).getUTCFullYear();
  const starts = [];
  const ends = [];
  for (let y = year; y < year + YEARS; y++) {
    const found = changes(offset, Date.UTC(y, 0, 1), Date.UTC(y + 1, 0, 1));
    if (found.length !== 2) return fixed;
    for (const c of found) (c.after > c.before ? starts : ends).push(c);
  }
  if (starts.length !== YEARS || ends.length !== YEARS) return fixed;
  const [start, end] = [rule(starts), rule(ends)];
  return start && end ? `${side(starts[0].before)}${side(starts[0].after)},${start},${end}` : fixed;
}

export function browserZone() {
  return Intl.DateTimeFormat().resolvedOptions().timeZone || 'UTC';
}

export function knowsZone(zone) {
  try {
    return Boolean(new Intl.DateTimeFormat('en-US', { timeZone: zone }));
  } catch (err) {
    return false;
  }
}

// Old phones have no list: then, the browser's and the one that is saved.
export function zones(saved) {
  const all = Intl.supportedValuesOf ? Intl.supportedValuesOf('timeZone') : [];
  return [...new Set([...all, browserZone(), ...(saved ? [saved] : [])])].sort();
}
