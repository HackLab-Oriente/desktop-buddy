// A face and its lights, drawn as the buddy draws them: face_paint.h and
// led_ring.cpp have the originals. Also their format, docs/pack-format.md.

const SCALE = 2.6;
const OFF = '#101214';

export const EYE = {
  width: 26, height: 30, openness: 100, lift: 0, brow: 0, shape: 'round',
  corner: 42, count: 2, gap: 42, y: 0, tilt: 0, second: 100,
};
export const REST = {
  blink_ms: 3800, color: '#00beff', color2: '#b14dff', fill: 'shade', flow: false,
  mouth: 'none', cheeks: false, pupil: 'none', pupil_size: 45, gesture: 'auto', mood: '',
};
export const LIGHTS = { anim: 'breathe', period_ms: 3200, floor: 0.06, dir: 'cw', spread: false, colors: [] };

// The moods of a buddy whose pack declares none.
export const BUILT_IN = {
  calm: {}, excited: { period_ms: 700, floor: 0.18 }, thinking: { anim: 'spin', period_ms: 480, floor: 0 }, off: { anim: 'off' },
};

// What the firmware does with a pack that was written by hand: pack_parse.h.
export const RANGES = {
  width: [1, 120], height: [1, 120], openness: [1, 100], lift: [0, 60], brow: [-1, 1],
  corner: [0, 50], count: [1, 2], gap: [0, 90], y: [-60, 60], tilt: [-45, 45], second: [20, 200],
  blink_ms: [200, 60000], pupil_size: [10, 90], period_ms: [80, 600000], floor: [0, 1],
};
export const WORDS = {
  shape: ['round', 'heart', 'star', 'cross', 'arc'],
  fill: ['shade', 'two', 'rainbow'],
  mouth: ['none', 'smile', 'sad', 'flat', 'open', 'cat', 'teeth'],
  pupil: ['none', 'round', 'slit', 'shine'],
  gesture: ['auto', 'none', 'hop', 'shake', 'sink', 'jump', 'lean', 'doze', 'sweep', 'away', 'roll', 'stare', 'beat', 'drop', 'waddle'],
  anim: ['solid', 'breathe', 'spin', 'pulse', 'flow', 'off'],
  dir: ['cw', 'ccw'],
};
export const colorOf = (c) => (/^#?[0-9a-f]{6}$/i.test(c) ? '#' + c.slice(-6).toLowerCase() : null);

// What is there and makes sense, over the defaults.
function fill(defaults, given) {
  const out = { ...defaults };
  for (const key in defaults) {
    let value = (given || {})[key];
    if (typeof value !== typeof defaults[key]) continue;
    if (key === 'color' || key === 'color2') value = colorOf(value);
    if (WORDS[key] && !WORDS[key].includes(value)) continue;
    if (RANGES[key]) {
      value = Math.min(RANGES[key][1], Math.max(RANGES[key][0], value));
      if (key !== 'floor') value = Math.trunc(value);
    }
    if (value !== null) out[key] = value;
  }
  return out;
}

// An entry of the expressions file as one flat object, and back.
export function readFace(entry) {
  const face = { ...fill(EYE, (entry || {}).eye), ...fill(REST, entry) };
  if (face.fill === 'two' && !colorOf(entry.color2)) face.color2 = '#000000';   // the buddy's own default
  return face;
}
export function writeFace(face) {
  const pick = (keys) => Object.fromEntries(Object.keys(keys).map((k) => [k, face[k]]));
  return { eye: pick(EYE), ...pick(REST) };
}
export function readLights(mood) {
  const lights = fill(LIGHTS, mood);
  return { ...lights, colors: Array.isArray(lights.colors) ? lights.colors.map(colorOf).filter(Boolean).slice(0, 8) : [] };
}

const parts = (hex) => [1, 3, 5].map((i) => parseInt(hex.slice(i, i + 2), 16));
const hex = (rgb) => '#' + rgb.map((v) => Math.round(v).toString(16).padStart(2, '0')).join('');
const mix = (a, b, f) => hex(parts(a).map((v, i) => v + (parts(b)[i] - v) * f));
const turnOf = (x) => x - Math.floor(x);
const rainbow = (turn) => `hsl(${turnOf(turn) * 360} 95% 60%)`;

// ===== the lights =====

function walk(colors, at) {
  const x = turnOf(at) * colors.length;
  const i = Math.floor(x) % colors.length;
  return mix(colors[i], colors[(i + 1) % colors.length], x - Math.floor(x));
}

function eyesColor(face, at) {
  if (face.fill === 'rainbow') return rainbow(at);
  return face.fill === 'two' ? mix(face.color, face.color2, 1 - Math.abs(2 * turnOf(at) - 1)) : face.color;
}

function drawRing(c, face, lights, now) {
  const phase = turnOf(now / lights.period_ms);
  const moved = lights.anim !== 'flow' ? 0 : lights.dir === 'ccw' ? phase : -phase;
  const drift = face.fill === 'rainbow' && face.flow ? now / 14400 : 0;
  const beat = phase < 0.12 ? phase / 0.12 : Math.exp(-(phase - 0.12) * 4.5);
  const breath = (Math.sin(phase * 2 * Math.PI) + 1) / 2;
  c.lineWidth = 8;
  for (let i = 0; i < 12; i++) {
    const at = i / 12 + moved;
    const color = !lights.colors.length ? eyesColor(face, at + drift)
      : walk(lights.colors, lights.spread || lights.anim === 'flow' ? at : phase);
    let level = 1;
    if (lights.anim === 'off') level = 0;
    if (lights.anim === 'breathe') level = lights.floor + breath * (1 - lights.floor);
    if (lights.anim === 'pulse') level = lights.floor + beat * (1 - lights.floor);
    if (lights.anim === 'spin') {
      const far = Math.abs(i - (lights.dir === 'ccw' ? 1 - phase : phase) * 12);
      level = Math.max(0, 1 - Math.min(far, 12 - far) * 0.55);
    }
    const start = (i - 0.42) * Math.PI / 6 - Math.PI / 2;
    c.beginPath();
    c.arc(140, 140, 131, start, start + 0.84 * Math.PI / 6);
    c.globalAlpha = 1;
    c.strokeStyle = '#566065';      // an LED that is off
    c.stroke();
    c.globalAlpha = level;
    c.strokeStyle = color;
    c.stroke();
  }
  c.globalAlpha = 1;
}

// ===== the face =====

const hasLids = (shape) => shape !== 'cross' && shape !== 'arc';

function outline(c, face, w, h) {
  c.beginPath();
  if (face.shape === 'heart') {
    c.moveTo(0, h / 2);
    c.bezierCurveTo(-w * 0.75, -h * 0.02, -w * 0.5, -h * 0.72, 0, -h * 0.22);
    c.bezierCurveTo(w * 0.5, -h * 0.72, w * 0.75, -h * 0.02, 0, h / 2);
  } else if (face.shape === 'star') {
    for (let i = 0; i < 10; i++) {
      const a = Math.PI * (i / 5 - 0.5);
      const q = i % 2 ? 0.25 : 0.55;
      c.lineTo(Math.cos(a) * w * q, Math.sin(a) * h * q);
    }
    c.closePath();
  } else if (face.shape === 'cross') {
    c.moveTo(-w / 2.6, -h / 2.6); c.lineTo(w / 2.6, h / 2.6);
    c.moveTo(w / 2.6, -h / 2.6); c.lineTo(-w / 2.6, h / 2.6);
  } else if (face.shape === 'arc') {
    c.moveTo(-w / 2, h / 3);
    c.quadraticCurveTo(0, -h * 0.95, w / 2, h / 3);
  } else {
    c.roundRect(-w / 2, -h / 2, w, h, Math.min(w * face.corner / 100, h / 2, w / 2));
  }
}

function drawEye(c, face, side, pose, turn) {
  const k = SCALE * (side ? face.second / 100 : 1);
  const w = face.width * k;
  const full = face.height * k * face.openness / 100;
  const h = Math.max(6, full * pose.open);
  const x = 120 + pose.x + (face.count === 1 ? 0 : side ? face.gap : -face.gap);
  const y = 120 + face.y + full / 2 - h / 2;
  const angle = (face.count === 1 ? 0 : side ? -face.tilt : face.tilt) * Math.PI / 180;
  c.save();
  c.translate(x, y);
  c.rotate(angle);
  if (hasLids(face.shape)) {
    const cut = face.brow ? h * 0.24 : 0;
    const right = (face.brow > 0) === (side === 0);   // which end of the lid is lower
    const top = [-h / 2 + (right ? 0 : cut), -h / 2 + (right ? cut : 0)];
    const bottom = h / 2 - face.lift * k * (full ? h / full : 0);
    c.beginPath();
    c.moveTo(-w, top[0] - (cut ? 0 : 20));
    c.lineTo(-w / 2, top[0] - (cut ? 0 : 20));
    c.lineTo(w / 2, top[1] - (cut ? 0 : 20));
    c.lineTo(w, top[1] - (cut ? 0 : 20));
    c.lineTo(w, bottom + (face.lift ? 0 : 20));
    c.lineTo(-w, bottom + (face.lift ? 0 : 20));
    c.clip();
  }
  let paint;
  if (face.fill === 'rainbow') {
    paint = c.createLinearGradient(-w / 2, 0, w / 2, 0);
    for (let i = 0; i <= 8; i++) paint.addColorStop(i / 8, rainbow((x - 120 + (i / 8 - 0.5) * w) / 200 + turn));
  } else {
    paint = c.createLinearGradient(0, -h / 2, 0, h / 2);
    paint.addColorStop(0, face.color);
    paint.addColorStop(1, face.fill === 'two' ? face.color2 : mix('#000000', face.color, 0.45));
  }
  c.shadowColor = face.fill === 'rainbow' ? '#ffffff55' : face.color + '66';
  c.shadowBlur = 8 * c.canvas.width / 280;
  c.fillStyle = c.strokeStyle = paint;
  outline(c, face, w, h);
  if (hasLids(face.shape)) {
    c.fill();
  } else {
    c.lineWidth = Math.max(6, w * 0.17);
    c.lineCap = 'round';
    c.stroke();
  }
  c.shadowBlur = 0;
  if (face.pupil !== 'none' && hasLids(face.shape)) {
    outline(c, face, w, h);
    c.clip();
    c.rotate(-angle);
    const q = Math.min(w, full) * face.pupil_size / 100;
    const rx = Math.max(1, face.pupil === 'slit' ? q * 0.2 : q / 2);
    const ry = Math.max(1, face.pupil === 'slit' ? full * 0.42 : q / 2);
    const far = Math.max(0, w / 2 - rx);
    c.translate(Math.max(-far, Math.min(far, pose.x * 0.9)), h / 2 - full / 2);
    c.fillStyle = OFF;
    c.beginPath();
    c.ellipse(0, 0, rx, ry, 0, 0, 7);
    c.fill();
    if (face.pupil === 'shine') {
      c.fillStyle = '#fff';
      c.beginPath();
      c.arc(-q * 0.16, -q * 0.18, q * 0.13, 0, 7);
      c.fill();
    }
  }
  c.restore();
}

function drawMouth(c, face, y, turn) {
  c.save();
  c.translate(0, y);
  if (face.fill === 'rainbow') {
    const paint = c.createLinearGradient(-24, 0, 24, 0);
    for (const at of [0, 0.5, 1]) paint.addColorStop(at, rainbow((at - 0.5) * 48 / 200 + turn));
    c.fillStyle = c.strokeStyle = paint;
  } else {
    c.fillStyle = c.strokeStyle = face.color;
  }
  c.lineWidth = 5;
  c.lineCap = 'round';
  c.beginPath();
  if (face.mouth === 'smile') { c.moveTo(-18, -3); c.quadraticCurveTo(0, 16, 18, -3); }
  if (face.mouth === 'sad') { c.moveTo(-16, 7); c.quadraticCurveTo(0, -10, 16, 7); }
  if (face.mouth === 'flat') { c.moveTo(-15, 0); c.lineTo(15, 0); }
  if (face.mouth === 'cat') { c.moveTo(-17, -2); c.quadraticCurveTo(-9, 12, 0, -3); c.quadraticCurveTo(9, 12, 17, -2); }
  c.stroke();
  c.beginPath();
  if (face.mouth === 'open') c.ellipse(0, 2, 9, 11, 0, 0, 7);
  if (face.mouth === 'teeth') c.roundRect(-24, -8, 48, 18, 6);
  c.fill();
  if (face.mouth === 'teeth') {
    c.strokeStyle = OFF;
    c.lineWidth = 2.5;
    c.beginPath();
    for (const x of [-12, 0, 12]) { c.moveTo(x, -8); c.lineTo(x, 10); }
    c.stroke();
  }
  c.restore();
}

// The whole screen on a square canvas, and the ring around it if there are
// `lights`. `pose` is { open: 0..1, x: pixels, now: ms }.
export function drawFace(canvas, face, lights, pose) {
  const c = canvas.getContext('2d');
  const turn = face.flow ? pose.now / 14400 : 0;
  c.setTransform(canvas.width / 280, 0, 0, canvas.width / 280, 0, 0);
  c.clearRect(0, 0, 280, 280);
  if (lights) drawRing(c, face, lights, pose.now);
  c.save();
  c.beginPath();
  c.arc(140, 140, 120, 0, 7);
  c.fillStyle = OFF;
  c.fill();
  c.clip();
  c.translate(20, 20);
  for (let side = 0; side < (face.count === 1 ? 1 : 2); side++) drawEye(c, face, side, pose, turn);
  const under = 120 + face.y + face.height * SCALE / 2 + 20;
  c.translate(120 + pose.x, 0);
  if (face.mouth !== 'none') drawMouth(c, face, Math.min(under + 6, 212), turn);
  if (face.cheeks) {
    c.fillStyle = '#ff6f9166';
    const apart = Math.max(face.count === 1 ? 0 : face.gap, 30) + 30;
    for (const x of [-apart, apart]) {
      c.beginPath();
      c.ellipse(x, under - 4, 13, 8, 0, 0, 7);
      c.fill();
    }
  }
  c.restore();
}

// Keeps a canvas alive: it blinks, it looks around and its lights move. `what`
// says what to draw each time, or null for nothing.
export function animate(canvas, what) {
  const still = matchMedia('(prefers-reduced-motion: reduce)');
  const pose = { open: 1, x: 0, now: 0 };
  let last = 0, blink = 2500, look = 1500, target = 0;
  const frame = (now) => {
    requestAnimationFrame(frame);
    const shown = what();
    if (!shown || now - last < 33) return;
    last = now;
    pose.now = still.matches ? 800 : now;   // 800 is a quarter of a slow breath: all lit
    if (!still.matches) {
      const t = (now - blink) / 260;
      pose.open = t < 0 ? 1 : Math.max(0.12, Math.abs(1 - 2 * t));
      if (t >= 1) {
        pose.open = 1;
        blink = now + shown.face.blink_ms * (0.5 + Math.random());
      }
      // So that a change of rhythm shows without waiting for the old one.
      blink = Math.min(blink, now + shown.face.blink_ms * 1.5);
      if (now > look) {
        target = Math.random() * 20 - 10;
        look = now + 800 + Math.random() * 2500;
      }
      pose.x += (target - pose.x) * 0.4;
    }
    drawFace(canvas, shown.face, shown.lights, pose);
  };
  requestAnimationFrame(frame);
}
