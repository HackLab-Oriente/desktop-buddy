// The sounds of voice.cues, to hear them before choosing: the same notes as chirp.h in
// voice, which host_test/test_clocks.mjs compares. Each is [from Hz, to Hz, ms, level].
export const CUES = {
  drop: ['soft', [[620, 1240, 110, 0.2]], [[1050, 620, 140, 0.1]]],
  marimba: ['wood', [[587, 587, 70, 0.2], [880, 880, 130, 0.2]], [[988, 988, 80, 0.1], [659, 659, 150, 0.1]]],
  bubbles: ['soft', [[520, 900, 60, 0.2], [600, 600, 20, 0], [800, 1450, 70, 0.2]],
    [[1200, 800, 70, 0.1], [600, 600, 25, 0], [900, 610, 90, 0.1]]],
  console: ['square', [[523, 523, 45, 0.13], [659, 659, 45, 0.13], [1047, 1047, 75, 0.13]],
    [[988, 988, 55, 0.065], [659, 659, 95, 0.065]]],
};
const RATE = 24000;
const { sin, min, exp, PI } = Math;
const SHAPES = {
  soft: (angle, at) => sin(PI * at) ** 2 * sin(angle),
  wood: (angle, at, s) => 1.25 * min(1, s / 0.003, 8 * (1 - at)) * exp(-4 * at) * (sin(angle) + 0.3 * exp(-8 * at) * sin(4 * angle)),
  square: (angle, at, s, left) => min(1, s / 0.004, left / 0.008) * (sin(angle) + sin(3 * angle) / 3 + sin(5 * angle) / 5),
};

function samples([shape, ...both]) {
  const out = [];
  both.forEach((notes, i) => {
    if (i) out.push(...Array(RATE / 2).fill(0));
    for (const [from, to, ms, level] of notes) {
      const n = RATE * ms / 1000;
      for (let k = 0; k < n; k++) {
        const s = k / RATE;
        out.push(level * SHAPES[shape](2 * PI * s * (from + (to - from) * k / n / 2), k / n, s, ms / 1000 - s));
      }
    }
  });
  return out;
}

let audio = null;
let playing = null;
export function playCue(name) {
  audio ||= new AudioContext();
  audio.resume();
  if (playing) playing.stop();
  const sound = samples(CUES[name]);
  const buffer = audio.createBuffer(1, sound.length, RATE);
  buffer.getChannelData(0).set(sound.map((y) => y * 2.5));   // alone, and not after a voice
  playing = audio.createBufferSource();
  playing.buffer = buffer;
  playing.connect(audio.destination);
  playing.start();
}
