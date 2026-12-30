// The clocks of clock.style that draw their own screen, as the buddy draws them while nothing happens.
// lab_clocks.h in the firmware draws the same, and more: change both.

const TURN = Math.PI * 2;
const GREEN = '#4dff88';
const two = (n) => String(n).padStart(2, '0');
const mix = (colour, a) => colour + Math.round(Math.max(0, Math.min(1, a)) * 255).toString(16).padStart(2, '0');

function text(c, words, x, y, size, colour, align = 'center', font = 'Mono, ui-monospace, monospace') {
  c.font = `${size}px ${font}`;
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

// ===== the island =====
const SLAB = 'Slab, Rockwell, Georgia, serif';
const HEXES = [...[0, 1, 2].map((i) => [70 + i * 50, 76.65]), ...[0, 1, 2, 3].map((i) => [45 + i * 50, 120]), ...[0, 1, 2].map((i) => [70 + i * 50, 163.35])];
const LANDS = ['wood', 'sheep', 'wheat', 'brick', 'rock', 'wheat', 'wood', 'sheep', 'brick', 'rock'];
const GROUND = { wood: ['#1f7a3d', '#0f5128'], sheep: ['#8fce4a', '#6aa92f'], wheat: ['#f6c22f', '#cf8f12'],
  brick: ['#d9713a', '#a84a1e'], rock: ['#93a0ab', '#64717d'], sand: ['#ecd49a', '#cfae68'] };
// How many ways two dice add up to each digit. Of 7 there are six, and no coin has it.
const WAYS = [0, 0, 1, 2, 3, 4, 5, 0, 5, 4];
const corners = ([x, y], r) => Array.from({ length: 6 }, (_, i) => [x + Math.sin(i / 6 * TURN) * r, y - Math.cos(i / 6 * TURN) * r]);
function shape(c, points, colour) {
  c.fillStyle = colour;
  c.beginPath();
  for (const [x, y] of points) c.lineTo(x, y);
  c.fill();
}
// The sides of the hexagons that look at the sea, clockwise from the top.
const COAST = HEXES.flatMap((at) => corners(at, 28.9).map((a, i, all) => [a, all[(i + 1) % 6]]))
  .map(([a, b]) => ({ a, b, x: (a[0] + b[0]) / 2, y: (a[1] + b[1]) / 2 }))
  .filter(({ x, y }) => HEXES.filter(([hx, hy]) => Math.hypot(hx - x, hy - y) < 28.9).length < 2)
  .map((side) => ({ ...side, turn: (Math.atan2(side.x - 120, 120 - side.y) / TURN + 1) % 1 }))
  .sort((a, b) => a.turn - b.turn);
const LAND = {
  wood(c, x, y) {
    for (const [a, b, s] of [[-11, 2, 1], [10, 1, 1], [0, -6, 1], [-3, 11, 1.1], [12, 12, 0.8], [-14, 12, 0.7]]) {
      const cx = x + a, tip = y + b - 9 * s, foot = y + b + 4 * s;
      rect(c, cx - 1.2, foot, 2.4, 4 * s, '#5b3517');
      shape(c, [[cx, tip], [cx + 6.5 * s, foot], [cx - 6.5 * s, foot]], '#0f5128');
      shape(c, [[cx, tip], [cx + 1, foot], [cx - 6.5 * s, foot]], '#36a35a');
    }
  },
  sheep(c, x, y) {
    for (const [a, b] of [[-8, -7], [9, 0], [-7, 11]]) {
      for (const leg of [-4, 2.5]) rect(c, x + a + leg, y + b + 3, 1.8, 5, '#33261c');
      for (const [p, q] of [[-4, 0], [0, -2], [4, 0], [0, 2]]) dot(c, x + a + p, y + b + q, 4, '#fff');
      dot(c, x + a + 7.5, y + b - 1.5, 2.7, '#33261c');
    }
  },
  wheat(c, x, y) {
    for (let j = 0; j < 3; j++) for (let i = 0; i < 5; i++) {
      const a = x - 15 + i * 7 + j % 2 * 2, b = y - 7 + j * 10;
      line(c, [[a, b + 6], [a, b - 4]], '#a86a0a', 1.5);
      for (let k = 0; k < 3; k++) {
        const at = b - 1 - k * 2.4;
        line(c, [[a, at], [a - 2.6, at - 3]], '#fff0a8', 1.6);
        line(c, [[a, at], [a + 2.6, at - 3]], '#a86a0a', 1.6);
      }
    }
  },
  brick(c, x, y) {
    for (let j = 0; j < 4; j++) for (let i = 0; i < 3; i++) {
      const a = x - 19 + i * 12 + j % 2 * 5, b = y - 13 + j * 7;
      rect(c, a, b, 11, 6.4, '#8d3712');
      rect(c, a, b, 11, 4.4, '#f4a06c');
    }
  },
  rock(c, x, y) {
    for (const [a, b, s] of [[9, -2, 0.85], [-8, 0, 1], [5, 13, 0.9]]) {
      const cx = x + a, cy = y + b, tip = cy - 15 * s, foot = cy + 6 * s;
      shape(c, [[cx, tip], [cx + 13 * s, foot], [cx - 12 * s, foot]], '#525e69');
      shape(c, [[cx, tip], [cx + s, foot], [cx - 12 * s, foot]], '#bcc7d0');
      shape(c, [[cx, tip], [cx + 4 * s, cy - 8.5 * s], [cx, cy - 6 * s], [cx - 4 * s, cy - 8 * s]], '#fff');
    }
  },
  sand(c, x, y) {   // and who stands on it
    line(c, [[x - 15, y + 14], [x - 5, y + 11], [x + 5, y + 14], [x + 15, y + 11]], '#b48f47', 2);
    shape(c, [[x - 4, y - 6], [x + 4, y - 6], [x + 9, y + 13], [x - 9, y + 13]], '#2c2f38');
    shape(c, [[x - 4, y - 6], [x - 1, y - 6], [x - 3, y + 13], [x - 9, y + 13]], '#5a6070');
    dot(c, x, y - 10, 6.5, '#2c2f38');
    dot(c, x - 2, y - 12, 2.2, '#6b7284');
  },
};

// ===== the county =====
const CINZEL = 'Cinzel, Georgia, serif';
// 0..1, always the same for the same two: the landscape of the page is the one of the buddy.
function chance(i, j) {
  let h = (Math.imul(i, 374761393) + Math.imul(j, 668265263)) >>> 0;
  h = Math.imul(h ^ h >>> 13, 1274126177) >>> 0;
  return ((h ^ h >>> 16) & 0xffff) / 65536;
}
const OPEN = Array.from({ length: 80 }, (_, i) => {
  const r = Math.floor(i / 10), q = i % 10, y = r < 4 ? r * 23 + 23 : 148 + (r - 4) * 23, x = q < 5 ? q * 24 + 24 : q * 24;
  return Math.hypot(x - 120, y - 120) < 119;
});
let county = { seed: -1, tiles: [] };
function countyOf(seed) {
  if (county.seed === seed) return county.tiles;
  const edge = (r, q, axis) => {
    const v = chance(seed, r * 32 + q * 2 + axis);
    return v < 0.3 ? 'city' : v < 0.66 ? 'road' : 'field';
  };
  const put = new Set(), tiles = [];
  for (let at = 34; at !== undefined;) {
    const r = Math.floor(at / 10), q = at % 10;
    put.add(at);
    tiles.push({ x: q * 24, y: r < 4 ? r * 23 : 148 + (r - 4) * 23, any: Math.floor(chance(seed, 2000 + r * 32 + q) * 256),
      edges: [r === 4 ? 'field' : edge(r, q, 0), edge(r, q + 1, 1), r === 3 ? 'field' : edge(r + 1, q, 0), edge(r, q, 1)] });
    const could = OPEN.map((_, i) => i).filter((i) => OPEN[i] && !put.has(i)
      && (put.has(i - 10) || put.has(i + 10) || (i % 10 > 0 && put.has(i - 1)) || (i % 10 < 9 && put.has(i + 1))));
    at = could[Math.floor(chance(seed, 3000 + tiles.length) * could.length)];
  }
  county = { seed, tiles };
  return tiles;
}
const SIDES = [[0, -1], [1, 0], [0, 1], [-1, 0]];
function house(c, x, y, s) {
  rect(c, x - 2.2 * s, y, 4.4 * s, 3 * s, '#fff1cf');
  shape(c, [[x - 3.2 * s, y + 0.3 * s], [x, y - 3.2 * s], [x + 3.2 * s, y + 0.3 * s]], '#c4382a');
}
function countyTile(c, { x, y, edges, any }) {
  const of = (kind) => [0, 1, 2, 3].filter((i) => edges[i] === kind);
  const roads = of('road'), cities = of('city'), fields = [0, 1, 2, 3].filter((i) => !cities.includes(i));
  c.save();
  c.translate(x + 12, y + 11.5);
  c.scale(1, 23 / 24);
  c.beginPath();
  c.rect(-12, -12, 24, 24);
  c.clip();
  rect(c, -12, -12, 24, 24, '#86b84c');
  for (let i = 0; i < 4; i++) rect(c, chance(any, i) * 22 - 12, chance(any, i + 4) * 22 - 12, 2.2, 1, '#6fa03a');
  for (const [colour, width] of [['#a08a56', 5], ['#f8edc8', 3.2]]) {
    c.strokeStyle = colour;
    c.lineWidth = width;
    c.lineCap = 'round';
    c.beginPath();
    if (roads.length === 2 && (roads[0] + roads[1]) % 2) {
      const [a, b] = roads.map((i) => SIDES[i]);
      c.arc(12 * (a[0] + b[0]), 12 * (a[1] + b[1]), 12, 0, TURN);
    } else {
      for (const i of roads) {
        c.moveTo(0, 0);
        c.lineTo(SIDES[i][0] * 14, SIDES[i][1] * 14);
      }
    }
    c.stroke();
  }
  // From an arc between the two corners of a side.
  const side = (i, deep) => {
    const r = (144 + deep * deep) / (2 * deep);
    return [SIDES[i][0] * (12 - deep + r), SIDES[i][1] * (12 - deep + r), r];
  };
  const walls = (circles) => {
    for (const [colour, width] of [['#5d3a1c', 3.4], ['#f6e3b4', 1.8]]) {
      for (const [cx, cy, r] of circles) {
        c.strokeStyle = colour;
        c.lineWidth = width;
        c.beginPath();
        c.arc(cx, cy, r, 0, TURN);
        c.stroke();
      }
    }
  };
  if (cities.length === 1 || (cities.length === 2 && (cities[0] + cities[1]) % 2)) {
    const [a, b] = cities.map((i) => SIDES[i]);
    const circle = b ? [14 * (a[0] + b[0]), 14 * (a[1] + b[1]), 26.08] : side(cities[0], 7);
    dot(c, ...circle, '#cf9250');
    walls([circle]);
  } else if (cities.length) {
    const circles = fields.map((i) => side(i, cities.length === 3 ? 6 : 4.5));
    c.save();
    for (const circle of circles) {   // all of it but these
      c.beginPath();
      c.rect(-12, -12, 24, 24);
      c.arc(...circle, 0, TURN);
      c.clip('evenodd');
    }
    rect(c, -12, -12, 24, 24, '#cf9250');
    c.restore();
    walls(circles);
  }
  for (const i of cities) house(c, SIDES[i][0] * 7.4, SIDES[i][1] * 7.4, 0.95);
  if (cities.length > 1) house(c, 0, 0, 1.1);
  if (!cities.length) {
    if (!roads.length && any < 128) {
      house(c, 0, 1, 1.7);
      rect(c, -0.6, -8, 1.2, 4, '#5d3a1c');
    } else if (!roads.length) {
      for (const [a, b] of [[-5, -3], [4, -5], [0, 4], [7, 4]]) {
        dot(c, a, b, 3.2, '#3d7a31');
        dot(c, a - 0.8, b - 0.9, 1.7, '#5fa04a');
      }
    } else if (roads.length !== 2) {
      house(c, 0, -0.5, 1.25);
    }
  }
  c.strokeStyle = 'rgba(40, 30, 10, 0.45)';
  c.lineWidth = 0.8;
  c.strokeRect(-11.6, -11.6, 23.2, 23.2);
  c.restore();
}
// Where the pawn is at each second: clockwise around the strip, from the top.
const TRACK = Array.from({ length: 60 }, (_, i) => i < 12 ? [120 + i * 109 / 11.5, 96] : i < 18 ? [229, 96 + (i - 11.5) * 8]
  : i < 42 ? [229 - (i - 17.5) * 218 / 24, 144] : i < 48 ? [11, 144 - (i - 41.5) * 8] : [11 + (i - 48) * 109 / 12, 96]);
const dated = (t) => [t.date, t.half].filter(Boolean).join('  ');

// ===== the mosaic =====
const JOSEFIN = 'Josefin, Futura, sans-serif';
const MOSAIC = [31599, 11415, 29671, 29647, 23497, 31183, 31215, 29330, 31727, 31695];
const GLAZE = [['#1d5cc0', '#8fc0ff'], ['#f3b324', '#fff0b0'], ['#d63f2c', '#ffc0a4'], ['#1b8f8c', '#a8ecdf'], ['#273349', '#9db2d6']];
function round(c, x, y, w, h, r, colour) {
  c.fillStyle = colour;
  c.beginPath();
  c.roundRect(x, y, w, h, r);
  c.fill();
}
function glaze(c, x, y, s, kind) {
  const [base, over] = GLAZE[kind], g = s * 0.06, m = s / 2;
  c.save();
  c.translate(x, y);
  round(c, g, g * 2, s - 2 * g, s - 2 * g, s * 0.12, 'rgba(10, 25, 60, 0.35)');
  round(c, g, g, s - 2 * g, s - 2 * g, s * 0.12, base);
  const diamond = (r, colour) => shape(c, [[m, m - r], [m + r, m], [m, m + r], [m - r, m]], colour);
  if (kind === 0) {
    diamond(s * 0.3, over);
    diamond(s * 0.14, base);
  } else if (kind === 1) {
    for (const [a, b] of SIDES) dot(c, m + a * s * 0.17, m + b * s * 0.17, s * 0.13, over);
  } else if (kind === 2) {
    line(c, [[s * 0.27, s * 0.27], [s * 0.73, s * 0.73]], over, s * 0.12);
    line(c, [[s * 0.73, s * 0.27], [s * 0.27, s * 0.73]], over, s * 0.12);
  } else if (kind === 3) {
    dot(c, m, m, s * 0.27, over);
    dot(c, m, m, s * 0.14, base);
  } else {
    for (const a of [0.3, 0.7]) for (const b of [0.3, 0.7]) dot(c, s * a, s * b, s * 0.1, over);
  }
  rect(c, s * 0.15, g * 1.6, s * 0.7, s * 0.07, 'rgba(255, 255, 255, 0.45)');
  c.restore();
}

// ===== the outbreak =====
const BARLOW = 'Barlow, "Arial Narrow", sans-serif';
// The land: 72 dots across, each one 5 degrees by 4.
const MAP = [
  '00127ffc0600000000', '006101fc00041f0000', '789d71f80301ffffc0', '7fff95e60fbfffffff', '7ffe20c01bfffffff8',
  '21fe1c0009fffffc00', '01fffe00cffffffa40', '00fffa003ffffffe00', '007ff8003f37fffc00', '007ff000eb3ffff000',
  '007fe000c3f7ffd000', '003fc000707fffc000', '001f4000ffffffc000', '000e0001fff7ffc000', '00040001ffbcff8000',
  '00072001fff8660000', '00008001ffd0432000', '00001c01fff0400000', '00001e00dff0004000', '00003f000fe000c000',
  '00003f800fc0028c00', '00003fe00fc0000200', '00003fe007c0000000', '00001fc00fc0000a00', '00000fc00f90003e04',
  '00000fc00790007f00', '00000f000780007f80', '00000f000700007f80', '00000e000000004300', '00001c000000000304',
  '000018000000000108'];
const CITIES = [[-75.6, 6.2, 1], [-99, 19, 1], [-118, 34, 1], [-74, 41, 0], [-4, 40, 0], [2, 49, 0], [37, 56, 2], [31, 30, 2],
  [77, 28, 2], [100, 14, 3], [140, 36, 3], [151, -33, 3], [28, -26, 1], [3, 7, 1], [-46.6, -23, 1]];
const LINKS = [[0, 1], [1, 2], [1, 3], [3, 4], [3, 5], [4, 5], [5, 6], [6, 7], [4, 7], [7, 8],
  [6, 8], [8, 9], [9, 10], [9, 11], [7, 13], [13, 12], [13, 14], [14, 0], [12, 14], [4, 14]];
const TRIP = [0, 1, 2, 3, 5, 6, 8, 10, 11, 9, 7, 12, 13, 14, 4];
const HUES = ['#46a6ff', '#ffd23e', '#c9d4e2', '#ff5a4d'];
const cityAt = (i) => [13.5 + (CITIES[i][0] + 170) * 0.6, 39.5 + (78 - CITIES[i][1]) * 0.75];
function wayAt(a, b, u) {
  const mx = (a[0] + b[0]) / 2, my = (a[1] + b[1]) / 2 - Math.hypot(a[0] - b[0], a[1] - b[1]) * 0.22, v = 1 - u;
  return [v * v * a[0] + 2 * v * u * mx + u * u * b[0], v * v * a[1] + 2 * v * u * my + u * u * b[1]];
}
const way = (c, a, b, to, colour, width) => line(c, Array.from({ length: 13 }, (_, i) => wayAt(a, b, to * i / 12)), colour, width);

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
  island(c, t) {
    rect(c, 0, 0, 240, 240, '#1b8fc4');
    dot(c, 120, 120, 108, '#2fa9da');
    for (let i = 0; i < 14; i++) {
      const a = i / 14 * TURN + 0.2, r = i % 2 ? 113 : 104, x = 120 + Math.cos(a) * r, y = 120 + Math.sin(a) * r;
      if (i % 2 || Math.abs(Math.cos(a)) >= 0.62) line(c, [[x - 5, y], [x - 2, y - 2], [x + 1, y], [x + 4, y - 2]], '#7fd0ef', 1.4);
    }
    for (const [x, y] of HEXES) shape(c, corners([x, y + 3], 32.9), '#0f6f9e');
    for (const at of HEXES) shape(c, corners(at, 32.4), '#f6e0a8');
    const digits = t.time.replace(':', '').padStart(4, ' ');
    HEXES.forEach(([x, y], i) => {
      const digit = digits[i - 3], coin = digit && digit !== ' ', land = digit === ' ' ? 'sand' : LANDS[i];
      shape(c, corners([x, y], 28.1), GROUND[land][1]);
      shape(c, corners([x, y - 0.8], 26.3), GROUND[land][0]);
      if (!coin) return LAND[land](c, x, y);
      const ways = WAYS[digit], ink = ways === 5 ? '#c4231a' : '#2b1a0d';
      dot(c, x + 1, y + 3, 21, '#1e140a66');
      dot(c, x, y, 21, '#d3b27a');
      dot(c, x, y, 19.4, '#fff3d4');
      text(c, digit, x, ways ? y - 3 : y, 30, ink, 'center', SLAB);
      for (let n = 0; n < ways; n++) dot(c, x + (n - (ways - 1) / 2) * 4.6, y + 14.2, 1.6, ink);
    });
    line(c, [[120, 112], [120, 128]], '#0b3f8a', 6);
    line(c, [[120, 112], [120, 128]], '#3f8cff', 3.6);
    const minute = (t.second + t.part) / 60;
    for (const { a, b, turn } of COAST) {
      if (turn > minute) break;
      const road = [0.24, 0.76].map((u) => [a[0] + (b[0] - a[0]) * u, a[1] + (b[1] - a[1]) * u]);
      line(c, road, '#6d1509', 7);
      line(c, road, '#ef4a2b', 4.6);
    }
    text(c, t.half, 120, 36, 15, '#fff', 'center', SLAB);
    text(c, t.date, 120, 206, 15, '#fff', 'center', SLAB);
    const [x, y] = around(minute, 1, 107), to = y < 120 ? 1 : -1;
    shape(c, [[x - 8 * to, y + 2], [x + 8 * to, y + 2], [x + 5 * to, y + 7], [x - 6 * to, y + 7]], '#6b3b16');
    rect(c, x - 0.8, y - 9, 1.6, 11, '#6b3b16');
    shape(c, [[x + to, y - 9], [x + 8 * to, y - 1], [x + to, y]], '#fff');
    shape(c, [[x - to, y - 7], [x - 6 * to, y], [x - to, y]], '#ffd9c9');
  },
  county(c, t) {
    rect(c, 0, 0, 240, 240, '#4a2f1d');
    for (let i = 1; i < 9; i++) rect(c, 0, i * 28, 240, 1, '#3c2516');
    let seed = 2166136261;
    for (const byte of new TextEncoder().encode(t.date)) seed = Math.imul(seed ^ byte, 16777619);
    const tiles = countyOf((seed + t.hour) >>> 0), put = Math.floor((t.minute + 1) * tiles.length / 60);
    c.lineWidth = 1;
    c.strokeStyle = '#624832';
    for (const { x, y } of tiles) c.strokeRect(x + 1.5, y + 1.5, 21, 20);
    for (const tile of tiles.slice(0, put)) countyTile(c, tile);
    rect(c, 0, 91, 240, 58, '#8a5a2b');
    rect(c, 0, 92.5, 240, 55, '#f4e4bc');
    TRACK.forEach(([x, y], i) => rect(c, x - 3.3, y - 2.6, 6.6, 5.2, i <= t.second ? '#d23a26' : '#d3b981'));
    const [x, y] = TRACK[Math.min(59, t.second)];
    shape(c, [[x - 1.8, y - 5], [x + 1.8, y - 5], [x + 4.4, y + 4], [x - 4.4, y + 4]], '#3a0f08');
    dot(c, x, y - 6.5, 4, '#3a0f08');
    shape(c, [[x - 1.1, y - 5], [x + 1.1, y - 5], [x + 3.2, y + 3], [x - 3.2, y + 3]], '#ff5a3c');
    dot(c, x, y - 6.5, 2.9, '#ff5a3c');
    text(c, t.time, 120, 112, 37, '#33240f', 'center', CINZEL);
    text(c, dated(t), 120, 135, 13, '#7a4a1c', 'center', CINZEL);
  },
  mosaic(c, t) {
    rect(c, 0, 0, 240, 240, '#eef1ee');
    for (let i = 0; i < 18; i++) {
      rect(c, i * 14 - 6, 0, 1, 240, '#d5dee6');
      rect(c, 0, i * 14 - 2, 240, 1, '#d5dee6');
    }
    c.lineWidth = 1;
    c.strokeStyle = '#bcd0e6';
    for (let y = 0; y < 10; y++) for (let x = 0; x < 10; x++) {
      c.beginPath();
      c.arc(x * 28 - 20 + 28, y * 28 + 12, 9, 0, TURN);
      c.stroke();
    }
    round(c, 10, 77, 220, 80, 6, '#c9d3dc');
    round(c, 10, 75, 220, 80, 6, '#fbf8ee');
    [...t.time.replace(':', '').padStart(4, ' ')].forEach((digit, i) => {
      for (let cell = 0; cell < 15; cell++) {
        const x = 15 + i * 56 + cell % 3 * 14, y = 80 + Math.floor(cell / 3) * 14;
        if (digit !== ' ' && MOSAIC[digit] >> (14 - cell) & 1) glaze(c, x, y, 14, i < 2 ? 0 : 2);
        else rect(c, x + 2, y + 2, 10, 10, '#ece7d6');
      }
    });
    for (const y of [94, 122]) glaze(c, 113, y, 14, 1);
    c.font = `15px ${JOSEFIN}`;
    const wide = c.measureText(dated(t)).width + 20;
    round(c, 120 - wide / 2, 48, wide, 21, 4, '#1d5cc0');
    text(c, dated(t), 120, 59, 15, '#fff', 'center', JOSEFIN);
    for (let i = 0; i < 60; i++) {
      const x = 54 + i % 12 * 11, y = 162 + Math.floor(i / 12) * 11, fallen = i === t.second ? Math.min(1, t.part * 4) : 1;
      rect(c, x + 1.5, y + 1.5, 8, 8, '#dde3e2');
      if (i > t.second) continue;
      c.globalAlpha = fallen;
      glaze(c, x, y - (1 - fallen) * 9, 11, Math.floor(i / 12));
      c.globalAlpha = 1;
    }
  },
  outbreak(c, t) {
    rect(c, 0, 0, 240, 240, '#071a30');
    MAP.forEach((row, y) => {
      for (let x = 0; x < 72; x++) if (parseInt(row[x >> 2], 16) >> (3 - x % 4) & 1) rect(c, 13 + x * 3, 39 + y * 3, 2, 2, '#2b5c86');
    });
    for (const [a, b] of LINKS) way(c, cityAt(a), cityAt(b), 1, 'rgba(127, 190, 235, 0.28)', 1);
    const trip = Math.min(14.999, (t.second + t.part) / 4), leg = Math.floor(trip), u = Math.min(1, (trip - leg) / 0.85);
    for (let i = 0; i < leg; i++) way(c, cityAt(TRIP[i]), cityAt(TRIP[i + 1]), 1, 'rgba(255, 255, 255, 0.55)', 1.3);
    TRIP.forEach((city, i) => {
      const [x, y] = cityAt(city), colour = HUES[CITIES[city][2]];
      if (i > leg) return dot(c, x, y, 2.6, '#5d86aa');
      dot(c, x, y, 6.5, mix(colour, 0.27));
      dot(c, x, y, 3.8, colour);
      dot(c, x - 1, y - 1, 1.2, '#fff');
    });
    const a = cityAt(TRIP[leg]), b = cityAt(TRIP[(leg + 1) % 15]);
    way(c, a, b, u, '#fff', 1.8);
    const [x0, y0] = wayAt(a, b, Math.max(0, u - 0.02)), [x1, y1] = wayAt(a, b, Math.min(1, u + 0.02));
    c.save();
    c.translate(...wayAt(a, b, u));
    c.rotate(Math.atan2(y1 - y0, x1 - x0));
    for (const [big, colour] of [[1.35, '#071a30'], [1, '#fff']]) shape(c, [[6.5, 0], [-4.5, -4], [-2, 0], [-4.5, 4]].map((p) => p.map((v) => v * big)), colour);
    c.restore();
    text(c, t.time, 120, 166, 62, '#fff', 'center', BARLOW);
    text(c, dated(t), 120, 204, 18, '#8fe4ff', 'center', BARLOW);
  },
};

// For host_test/test_clocks.mjs.
export { CITIES, DOTS, LINKS, LIT, MAP, MOSAIC, TRIP, WAYS };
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
