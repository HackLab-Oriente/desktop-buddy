// Colours for Berry, behind a transparent textarea: the text is still the
// browser's own, with its undo, its keyboard and its selection.

const TOKEN = new RegExp([
  /(?<string>"(?:[^"\\]|\\.)*"?|'(?:[^'\\]|\\.)*'?)/,
  /(?<block>#-)/,
  /(?<comment>#.*)/,
  /(?<keyword>\b(?:if|elif|else|while|for|def|end|class|break|continue|return|true|false|nil|var|do|import|as|try|except|raise|static)\b)/,
  /(?<buddy>\bbuddy(?:\.\w+)*)/,
  /(?<number>\b(?:0x[\da-fA-F]+|\d+(?:\.\d+)?)\b)/,
].map((r) => r.source).join('|'), 'g');

function span(className, text) {
  const node = document.createElement('span');
  node.className = className;
  node.textContent = text;
  return node;
}

// `inBlock`: the line starts inside a #- ... -# comment. Returns whether the
// next one does.
function paintLine(row, line, inBlock) {
  let at = 0;
  if (inBlock) {
    const close = line.indexOf('-#');
    at = close < 0 ? line.length : close + 2;
    row.append(span('comment', line.slice(0, at)));
    if (close < 0) return true;
  }
  TOKEN.lastIndex = at;
  for (let m = TOKEN.exec(line); m; m = TOKEN.exec(line)) {
    row.append(line.slice(at, m.index));
    const kind = Object.keys(m.groups).find((k) => m.groups[k] !== undefined);
    if (kind === 'block') {
      const close = line.indexOf('-#', m.index + 2);
      at = close < 0 ? line.length : close + 2;
      row.append(span('comment', line.slice(m.index, at)));
      if (close < 0) return true;
      TOKEN.lastIndex = at;
    } else {
      at = m.index + m[0].length;
      row.append(span(kind, m[0]));
    }
  }
  row.append(line.slice(at));
  return false;
}

// `wrongLine` counts from 1, as Berry does; 0 is none.
export function paint(target, text, wrongLine) {
  let inBlock = false;
  target.replaceChildren(...text.split('\n').map((line, i) => {
    const row = document.createElement('div');
    if (i + 1 === wrongLine) row.className = 'wrong';
    inBlock = paintLine(row, line, inBlock);
    return row;
  }));
}
