// The technical clocks of clock.style, as the buddy draws them while nothing happens.
// lab_clocks.h in the firmware draws the same, and more: change both.

const TURN = Math.PI * 2;
const GREEN = '#4dff88';
const two = (n) => String(n).padStart(2, '0');
const mix = (colour, a) => colour + Math.round(Math.max(0, Math.min(1, a)) * 255).toString(16).padStart(2, '0');

function text(c, words, x, y, size, colour, align = 'center') {
  c.font = `${size}px Mono, ui-monospace, monospace`;
  c.fillStyle = colour;
  c.textAlign = align;
  c.textBaseline = 'alphabetic';
  c.fillText(words, x, y + size * 0.35);   // on the middle of its capitals
}
function line(c, points, colour, width) {
  c.strokeStyle = colour;
  c.lineWidth = width;
  c.lineCap = c.lineJoin = 'round';
  c.beginPath();
  for (const [x, y] of points) c.lineTo(x, y);
  c.stroke();
}
function beam(c, points, colour, width) {
  line(c, points, mix(colour, 0.14), width * 4);
  line(c, points, mix(colour, 0.35), width * 2.2);
  line(c, points, colour, width);
}
function dot(c, x, y, r, colour) {
  c.fillStyle = colour;
  c.beginPath();
  c.arc(x, y, r, 0, TURN);
  c.fill();
}
function rect(c, x, y, w, h, colour) {
  c.fillStyle = colour;
  c.fillRect(x, y, w, h);
}
const around = (i, n, r) => [120 + Math.sin(i / n * TURN) * r, 120 - Math.cos(i / n * TURN) * r];

const LIT = [0x3f, 6, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 7, 0x7f, 0x6f];
function segments(c, digit, x, y, w, h, thick, on, off) {
  const g = 1.3, mid = h / 2, k = thick / 2;
  const at = [[g, 0, w - g, 0], [w, g, w, mid - g], [w, mid + g, w, h - g], [g, h, w - g, h], [0, mid + g, 0, h - g], [0, g, 0, mid - g], [g, mid, w - g, mid]];
  c.save();
  c.transform(1, 0, -0.06, 1, x + (y + mid) * 0.06, 0);
  at.forEach(([x0, y0, x1, y1], i) => {
    const points = x0 === x1
      ? [[x0, y0], [x0 + k, y0 + k], [x0 + k, y1 - k], [x0, y1], [x0 - k, y1 - k], [x0 - k, y0 + k]]
      : [[x0, y0], [x0 + k, y0 - k], [x1 - k, y0 - k], [x1, y0], [x1 - k, y0 + k], [x0 + k, y0 + k]];
    c.fillStyle = digit !== ' ' && LIT[digit] >> i & 1 ? on : off;
    c.beginPath();
    for (const [px, py] of points) c.lineTo(px, y + py);
    c.fill();
  });
  c.restore();
}

const DOTS = [[14, 17, 19, 21, 25, 17, 14], [4, 12, 4, 4, 4, 4, 14], [14, 17, 1, 2, 4, 8, 31], [31, 2, 4, 2, 1, 17, 14],
  [2, 6, 10, 18, 31, 2, 2], [31, 16, 30, 1, 1, 17, 14], [6, 8, 16, 30, 17, 17, 14], [31, 1, 2, 4, 8, 8, 8],
  [14, 17, 17, 14, 17, 17, 14], [14, 17, 17, 15, 1, 2, 12]];

const BEAM = [
  [[0, 0], [10, 0], [10, 20], [0, 20], [0, 0]], [[2, 4], [6, 0], [6, 20]],
  [[0, 0], [10, 0], [10, 10], [0, 10], [0, 20], [10, 20]], [[0, 0], [10, 0], [10, 10], [3, 10], [10, 10], [10, 20], [0, 20]],
  [[0, 0], [0, 10], [10, 10], [10, 0], [10, 20]], [[10, 0], [0, 0], [0, 10], [10, 10], [10, 20], [0, 20]],
  [[10, 0], [0, 0], [0, 20], [10, 20], [10, 10], [0, 10]], [[0, 0], [10, 0], [4, 20]],
  [[0, 10], [0, 0], [10, 0], [10, 20], [0, 20], [0, 10], [10, 10]], [[10, 10], [0, 10], [0, 0], [10, 0], [10, 20], [0, 20]]];

// From the chip to a contact on the rim, with corners of 45 degrees.
const TRACKS = Array.from({ length: 20 }, (_, i) => {
  const [ex, ey] = around(i * 3 + 1.5, 60, 103);
  const cx = ex - 120, cy = ey - 120, clamp = (v, most) => Math.max(-most, Math.min(most, v));
  const side = Math.abs(cx) * 46 > Math.abs(cy) * 82;
  const x = side ? 120 + Math.sign(cx) * 82 : 120 + clamp(cx * 0.72, 70);
  const y = side ? 120 + clamp(cy * 0.62, 34) : 120 + Math.sign(cy) * 46;
  const k = Math.min(Math.abs(ex - x), Math.abs(ey - y)), sx = Math.sign(ex - x) * k, sy = Math.sign(ey - y) * k;
  return side ? [[x, y], [ex - sx, y], [ex, y + sy], [ex, ey]] : [[x, y], [x, ey - sy], [x + sx, ey], [ex, ey]];
});
function along(points, part) {
  const pieces = points.slice(1).map((p, i) => Math.hypot(p[0] - points[i][0], p[1] - points[i][1]));
  let d = part * pieces.reduce((a, b) => a + b);
  let i = 0;
  while (i < 2 && d > pieces[i]) d -= pieces[i++];
  const u = pieces[i] ? d / pieces[i] : 0;
  return [0, 1].map((axis) => points[i][axis] + (points[i + 1][axis] - points[i][axis]) * u);
}

const FACES = {
  board(c, t) {
    const k = '#ffcf5a';
    rect(c, 0, 0, 240, 240, '#07261c');
    for (const track of TRACKS) line(c, track, '#14523c', 3);
    for (let i = 0; i < 60; i++) {
      const [x, y] = around(i, 60, 111);
      dot(c, x, y, i % 5 ? 2.6 : 4, i <= t.second ? k : '#2b5f49');
      if (i % 5 === 0) dot(c, x, y, 1.4, '#07261c');
    }
    for (let i = 13; i >= 0; i--) {
      const part = t.part * 1.5 - i * 0.025;
      if (part > 0 && part <= 1) dot(c, ...along(TRACKS[Math.floor(t.second / 3)], part), 3.4 - i * 0.18, mix(k, 1 - i / 14));
    }
    for (let i = 0; i < 11; i++) for (const y of [66, 165]) rect(c, 48 + i * 13.7, y, 7, 9, '#b9c3bd');
    for (let i = 0; i < 5; i++) for (const x of [27, 204]) rect(c, x, 88 + i * 14, 9, 7, '#b9c3bd');
    c.fillStyle = '#101312';
    c.strokeStyle = '#343c39';
    c.lineWidth = 2;
    c.beginPath();
    c.roundRect(36, 75, 168, 90, 5);
    c.fill();
    c.stroke();
    dot(c, 45, 84, 2.6, '#343c39');
    text(c, t.time, 120, 111, 58, '#eef4ef');
    text(c, [t.date, t.half].filter(Boolean).join('  '), 120, 150, 15, k);
  },
  scope(c, t) {
    const k = GREEN;
    rect(c, 0, 0, 240, 240, '#020d07');
    for (let i = 1; i < 10; i++) {
      rect(c, i * 24, 0, 1, 240, mix(k, i === 5 ? 0.3 : 0.12));
      rect(c, 0, i * 24, 240, 1, mix(k, i === 5 ? 0.3 : 0.12));
    }
    for (let i = 1; i < 50; i++) rect(c, i * 4.8, 118, 1, 5, mix(k, 0.3));
    let x = 120 - (t.time.length === 5 ? 95 : 72);
    for (const ch of t.time) {
      if (ch === ':') {
        dot(c, x + 6, 72, 2.6, k);
        dot(c, x + 6, 94, 2.6, k);
        x += 20;
      } else {
        const left = x;
        beam(c, BEAM[ch].map(([a, b]) => [left + a * 3.3, 53 + b * 2.9]), k, 2.6);
        x += 46;
      }
    }
    const beat = (i) => {
      const bump = (u, narrow) => Math.exp(-u * u * narrow), u = (i - 120) / 12;
      return 166 + 6 * bump(u + 3, 1) - 34 * bump(u, 2.4) + 13 * bump(u - 1.5, 3) + 7 * bump(u - 4.6, 0.6);
    };
    const head = Math.floor(t.part * 240);
    for (let x = 0; x < 240; x += 4) {   // what the beam drew fades until it comes by again
      const left = 1 - (x < head ? head - x : head - x + 240) / 240, lit = left * (2 - left);
      const piece = Array.from({ length: 5 }, (_, i) => [x + i, beat(x + i)]);
      c.globalAlpha = lit;
      line(c, piece, GREEN, 2);
      c.globalAlpha = lit * 0.25;
      line(c, piece, GREEN, 5);
    }
    c.globalAlpha = 1;
    dot(c, head, beat(head), 4, '#fff');
    text(c, `${t.date} ${t.half}`.trim(), 120, 205, 15, k);
    text(c, '1 s/div', 120, 222, 12, mix(k, 0.65));
  },
  terminal(c, t) {
    const k = GREEN;
    rect(c, 0, 0, 240, 240, '#050706');
    text(c, 'buddy@hacklab:~$ date', 120, 42, 12, mix(k, 0.55));
    let x = 120 - Math.floor(((t.time.length - 1) * 36 + 3) / 2);
    for (const ch of t.time) {
      if (ch === ':') {
        if (t.part < 0.5) for (const y of [84, 102]) rect(c, x - 3, y, 5, 5, k);
        x += 8;
      } else {
        DOTS[ch].forEach((bits, row) => {
          for (let col = 0; col < 5; col++) rect(c, x + col * 6, 73 + row * 6, 5, 5, bits >> (4 - col) & 1 ? k : mix(k, 0.07));
        });
        x += 36;
      }
    }
    text(c, `${t.date} ${two(t.second)}s ${t.half}`.trim(), 120, 135, 15, k);
    [['wifi', '-58 dBm'], ['ram', '84 KB'], ['up', '3d 04h']].forEach(([name, value], i) => {
      text(c, name, 58, 158 + i * 17, 12, mix(k, 0.55), 'left');
      text(c, value, 182, 158 + i * 17, 12, k, 'right');
    });
    text(c, '$', 108, 213, 15, mix(k, 0.55));
    if (t.part < 0.5) rect(c, 116, 206, 8, 14, k);
  },
  segments(c, t) {
    const k = '#ff3b2f', off = mix(k, 0.09);
    rect(c, 0, 0, 240, 240, '#0c0404');
    for (let i = 0; i < 60; i++) {
      const [x, y] = around(i, 60, 109);
      if (i === t.second) dot(c, x, y, 7, mix(k, 0.3));
      dot(c, x, y, i % 5 ? 2.6 : 4, mix(k, i <= t.second ? 1 : 0.17));
    }
    const time = t.time.padStart(5, ' ');
    [0, 1, 3, 4].forEach((at, i) => segments(c, time[at], [30, 72, 130, 172][i], 82, 32, 68, 8, k, off));
    dot(c, 118, 104, 4.5, t.part < 0.5 ? k : off);
    dot(c, 116, 130, 4.5, t.part < 0.5 ? k : off);
    [...two(t.second)].forEach((digit, i) => segments(c, digit, 101 + i * 22, 172, 14, 26, 4, k, off));
    text(c, `${t.date} ${t.half}`.trim(), 120, 58, 15, mix(k, 0.85));
  },
  binary(c, t) {
    const k = GREEN;
    rect(c, 0, 0, 240, 240, '#040a06');
    [...two(t.time.split(':')[0]) + two(t.minute) + two(t.second)].forEach((digit, i) => {
      for (let bit = 0; bit < 4; bit++) {
        if (1 << bit > [2, 9, 5, 9, 5, 9][i]) continue;
        const x = 48 + i * 27 + Math.floor(i / 2) * 9, y = 134 - bit * 26, on = digit >> bit & 1;
        if (on) dot(c, x, y, 12.5, mix(k, 0.22));
        dot(c, x, y, 8.5, on ? k : mix(k, 0.13));
      }
    });
    for (let bit = 0; bit < 4; bit++) text(c, String(1 << bit), 26, 135 - bit * 26, 12, mix(k, 0.5));
    text(c, t.time, 120, 174, 40, '#effbf2');
    text(c, `${t.date} ${t.half}`.trim(), 120, 206, 15, k);
  },
  gauge(c, t) {
    const k = '#c6ff4a', second = (t.second + t.part) / 60;
    rect(c, 0, 0, 240, 240, '#080a06');
    for (let i = 0; i < 120; i++) {
      const behind = (second - i / 120 + 1) % 1;
      line(c, [around(i, 120, 117), around(i, 120, 117 - (i % 10 === 0 ? 11 : i % 2 ? 4 : 7))], mix(k, 0.22 + 0.78 * Math.max(0, 1 - behind * 5)), 1.6);
    }
    for (const [r, part] of [[97, (t.minute + second) / 60], [86, (t.hour % 12 + t.minute / 60) / 12]]) {
      c.lineCap = 'butt';
      c.lineWidth = 6;
      for (const [to, colour] of [[1, mix(k, 0.13)], [part, k]]) {
        c.strokeStyle = colour;
        c.beginPath();
        c.arc(120, 120, r, -TURN / 4, to * TURN - TURN / 4);
        c.stroke();
      }
    }
    for (const [r, letter] of [[97, 'M'], [86, 'H']]) {
      rect(c, 114, 115 - r, 12, 10, '#080a06');
      text(c, letter, 120, 120 - r, 12, k);
    }
    line(c, [around(second, 1, 103), around(second, 1, 118)], '#fff', 3);
    text(c, t.time, 120, 116, 58, '#f4f8ea');
    text(c, t.date, 120, 150, 15, k);
    text(c, `${two(t.second)} s ${t.half}`.trim(), 120, 82, 15, mix(k, 0.7));
    text(c, '-58 dBm', 120, 168, 12, mix(k, 0.6));
  },
};

// For host_test/test_clocks.mjs.
export { DOTS, LIT };
export const STYLES = Object.keys(FACES);
// These also show the WiFi and the memory, which this page does not know.
export const hasFacts = (style) => style === 'terminal' || style === 'gauge';
export const isTechnical = (style) => Object.hasOwn(FACES, style);

// `t`: time "10:45", date "MAR 29 DIC", half "AM" or "", hour, minute, second, and `part` of it.
export function drawTechnical(canvas, style, t) {
  const c = canvas.getContext('2d');
  c.setTransform(canvas.width / 240, 0, 0, canvas.height / 240, 0, 0);
  FACES[style](c, t);
}
