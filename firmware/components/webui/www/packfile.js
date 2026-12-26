// A pack as a file: a .zip for people, and for the buddy one body with every
// file in it, its name, its size and its bytes. The buddy knows nothing of zips.

const MAX_BYTES = 256 * 1024;   // kMaxPackBytes in pack.cpp

const encoder = new TextEncoder();
const text = (bytes) => new TextDecoder().decode(bytes);

function join(parts) {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}

export function toImage(files) {
  return join([...files].flatMap(([name, bytes]) => [encoder.encode(name + '\n' + bytes.length + '\n'), bytes]));
}

export function fromImage(image) {
  const files = new Map();
  for (let at = 0; at < image.length;) {
    const name = image.indexOf(10, at);
    const size = image.indexOf(10, name + 1);
    const length = Number(text(image.subarray(name + 1, size)));
    files.set(text(image.subarray(at, name)), image.subarray(size + 1, size + 1 + length));
    at = size + 1 + length;
  }
  return files;
}

function crc32(bytes) {
  let crc = ~0;
  for (const b of bytes) {
    crc ^= b;
    for (let i = 0; i < 8; i++) crc = (crc >>> 1) ^ (crc & 1 ? 0xEDB88320 : 0);
  }
  return ~crc >>> 0;
}

// Little endian, each number in as many bytes as it says.
function numbers(...pairs) {
  const out = [];
  for (const [value, size] of pairs) for (let i = 0; i < size; i++) out.push(Math.floor(value / 256 ** i) & 255);
  return Uint8Array.from(out);
}

// Not compressed: a pack is a few pages of text.
export function toZip(files, folder) {
  const body = [];
  const index = [];
  let at = 0;
  for (const [path, bytes] of files) {
    const name = encoder.encode(folder + '/' + path);
    // Version 2.0, names in UTF-8, stored, 1 January 1980.
    const about = numbers([20, 2], [0x800, 2], [0, 2], [0, 2], [0x21, 2],
      [crc32(bytes), 4], [bytes.length, 4], [bytes.length, 4], [name.length, 2], [0, 2]);
    body.push(numbers([0x04034B50, 4]), about, name, bytes);
    index.push(numbers([0x02014B50, 4], [20, 2]), about, numbers([0, 2], [0, 2], [0, 2], [0, 4], [at, 4]), name);
    at += 30 + name.length + bytes.length;
  }
  const size = index.reduce((n, p) => n + p.length, 0);
  return join([...body, ...index,
    numbers([0x06054B50, 4], [0, 4], [files.size, 2], [files.size, 2], [size, 4], [at, 4], [0, 2])]);
}

// What is wrong with a file, in words for its owner.
export class NotAPack extends Error {}
const TOO_BIG = 'Ese pack es demasiado grande: caben 256 KB.';

// Stops as soon as it is too much: a few KB can unpack into gigabytes.
async function inflate(bytes, room) {
  if (!globalThis.DecompressionStream) throw new NotAPack('Este navegador es muy viejo para abrir un .zip. Prueba con otro.');
  const reader = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate-raw')).getReader();
  const parts = [];
  for (let size = 0;;) {
    const { done, value } = await reader.read();
    if (done) return join(parts);
    size += value.length;
    if (size > room) {
      reader.cancel().catch(() => {});
      throw new NotAPack(TOO_BIG);
    }
    parts.push(value);
  }
}

// Map(path -> bytes), from the folder that has the pack.json.
export async function fromZip(zip) {
  const view = new DataView(zip.buffer, zip.byteOffset, zip.length);
  const files = new Map();
  try {
    let end = zip.length - 22;
    while (view.getUint32(end, true) !== 0x06054B50) end--;   // below 0 it throws
    let at = view.getUint32(end + 16, true);
    let room = MAX_BYTES;
    for (let left = view.getUint16(end + 10, true); left > 0; left--) {
      if (view.getUint32(at, true) !== 0x02014B50) throw new RangeError('no entry');
      const method = view.getUint16(at + 10, true);
      const packed = view.getUint32(at + 20, true);
      const nameSize = view.getUint16(at + 28, true);
      const local = view.getUint32(at + 42, true);
      const name = text(zip.subarray(at + 46, at + 46 + nameSize));
      at += 46 + nameSize + view.getUint16(at + 30, true) + view.getUint16(at + 32, true);
      // Folders, and what computers leave behind.
      if (name.endsWith('/') || name.split('/').some((p) => p.startsWith('.') || p === '__MACOSX' || p === 'Thumbs.db')) continue;
      const from = local + 30 + view.getUint16(local + 26, true) + view.getUint16(local + 28, true);
      const raw = zip.subarray(from, from + packed);
      if (raw.length !== packed || (method !== 0 && method !== 8)) throw new RangeError('entry');
      const bytes = method === 0 ? raw : await inflate(raw, room);
      room -= bytes.length;
      if (room < 0) throw new NotAPack(TOO_BIG);
      files.set(name, bytes);
    }
  } catch (err) {
    if (err instanceof NotAPack) throw err;
    console.error(err);
    throw new NotAPack('Ese archivo no es un .zip, o está dañado.');
  }
  const manifests = [...files.keys()].filter((n) => /(^|\/)pack\.json$/.test(n));
  if (!manifests.length) throw new NotAPack('Ese .zip no es un pack: le falta el archivo pack.json.');
  if (manifests.length > 1) throw new NotAPack('Ese .zip trae varios packs. Sube uno a la vez.');
  const root = manifests[0].slice(0, -'pack.json'.length);
  return new Map([...files].filter(([n]) => n.startsWith(root)).map(([n, bytes]) => [n.slice(root.length), bytes]));
}

// { faces, sentences, reflexes }: what somebody who downloads one wants to know.
export function whatIsIn(files) {
  const read = (path) => (files.has(path) ? text(files.get(path)) : '');
  let faces = 0;
  let sentences = 0;
  try { faces = Object.keys(JSON.parse(read('faces/expressions.json') || '{}')).length; } catch (err) { /* the buddy says it */ }
  for (const path of files.keys()) {
    if (path.startsWith('lines/')) sentences += read(path).split('\n').filter((s) => s.trim()).length;
  }
  return { faces, sentences, reflexes: /^\s*[^#\s]/m.test(read('reflexes/main.be')) };
}
