// How a program made with blocks travels: in the last line of the script, as a
// comment. With nothing else to store it cannot get lost nor belong to another
// script. The format is in docs/pack-format.md.
//
//   # blocks:<version>:<digest of the code above>:<the program, as JSON>
//
// The blocks only write Berry, so the digest says which code they wrote: if that
// is not what is above, somebody edited it by hand.

const LINE = /(?:^|\n)(# blocks:(\d+):([^\n]*))\n*$/;
const VERSION = '1';

export function digest(text) {   // FNV-1a
  let h = 0x811c9dc5;
  for (let i = 0; i < text.length; i++) h = Math.imul(h ^ text.charCodeAt(i), 0x01000193);
  return (h >>> 0).toString(16).padStart(8, '0');
}

// The code, and the program when it belongs to it: { code, blocks, line }. Its
// `blocks` are null when they come from a version this page does not know, or are
// not a program.
export function split(text) {
  const at = LINE.exec(text);
  if (!at) return { code: text, program: null };
  const [, line, version, rest] = at;
  const code = text.slice(0, at.index) + (at.index ? '\n' : '');
  if (version !== VERSION) return { code, program: { code, blocks: null, line } };
  if (rest.slice(0, 9) !== digest(code) + ':') return { code, program: null };
  let blocks = null;
  try {
    blocks = JSON.parse(rest.slice(9));
  } catch (err) {
    console.error(err);
  }
  return { code, program: { code, blocks: looksRight(blocks) ? blocks : null, line } };
}

// { blocks: { blocks: [] }, variables: [] }, either of them optional. What is
// in the lists is for blockdefs.js to check.
function looksRight(it) {
  const isObject = (v) => v !== null && typeof v === 'object' && !Array.isArray(v);
  if (!isObject(it)) return false;
  const { blocks = { blocks: [] }, variables = [] } = it;
  return isObject(blocks) && Array.isArray(blocks.blocks) && Array.isArray(variables);
}

// What split() takes apart. A line that came with the program goes back as it was.
export function join({ code, blocks, line }) {
  return code + (line || '# blocks:' + VERSION + ':' + digest(code) + ':' + JSON.stringify(blocks)) + '\n';
}
