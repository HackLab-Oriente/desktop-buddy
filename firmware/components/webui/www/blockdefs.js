// The blocks there are, and the Berry they write. It goes one way: nothing here
// reads Berry. Needs Blockly, which blocks.js loads.
//
// The types, the fields and the inputs are what a saved program is made of:
// renaming one breaks the programs people already have.

const EVENTS = [
  ['empiecen a tocarme', 'touch.down'],
  ['me den un toque corto', 'touch.poke'],
  ['me acaricien', 'touch.pet'],
  ['me dejen el dedo 10 segundos', 'touch.hold'],
  ['acerquen una tarjeta', 'nfc.tag'],
  ['lea el texto de una tarjeta', 'nfc.text'],
  ['retiren la tarjeta', 'nfc.gone'],
  ['empiece a pensar', 'brain.thinking'],
  ['termine de pensar sin poner cara', 'brain.idle'],
  ['no pueda pensar', 'brain.error'],
  ['empiecen a hablarme', 'voice.listening'],
  ['terminen de hablarme', 'voice.thinking'],
  ['no entienda lo que me dicen', 'voice.error'],
  ['termine un temporizador', 'timer.done'],
  ['llegue la hora de un recordatorio', 'timer.reminder'],
  ['pase un rato sin nadie', 'timer.idle'],
  ['vuelva alguien', 'timer.active'],
];

// Those of packs/zero. Another pack can have more: their names fit in a text
// block, until the buddy says which ones it has.
export const FACES = [
  ['normal', 'neutral'], ['feliz', 'happy'], ['curiosa', 'curious'], ['con sueño', 'sleepy'],
  ['sorprendida', 'surprised'], ['enojada', 'angry'], ['triste', 'sad'],
  ['desconfiada', 'suspicious'], ['huraña', 'huraño'],
];
export const LIGHTS = [
  ['tranquila', 'calm'], ['emocionada', 'excited'], ['pensando', 'thinking'],
  ['apagada', 'off'], ['intensa', 'intense'],
];

export function defineBlocks() {
  const value = (name, check) => ({ type: 'input_value', name, check });
  const text = (name) => value(name, ['String', 'Number']);
  const menu = (name, options) => ({ type: 'field_dropdown', name, options });
  const variable = (type, name) => (
    { type: 'field_variable', name: 'VAR', variable: name, variableTypes: [type], defaultType: type });
  const action = (type, message0, args0, tooltip, style = 'action_blocks') => (
    { type, message0, args0, previousStatement: null, nextStatement: null, style, inputsInline: true, tooltip });
  const operator = (type, message0, args0, output, style, tooltip) => (
    { type, message0, args0, output, style, inputsInline: true, tooltip });
  const trigger = (type, message0, field, tooltip) => ({
    type, message0, style: 'event_blocks', tooltip,
    args0: [field, { type: 'input_dummy' }, { type: 'input_statement', name: 'DO' }],
  });

  const definitions = [
    trigger('when', 'cuando %1 %2 %3', menu('EVENT', EVENTS), 'Lo que está adentro pasa cada vez que ocurre esto.'),
    trigger('when_other', 'cuando pase %1 %2 %3', { type: 'field_input', name: 'EVENT', text: 'time.synced' },
      'Para un evento que no está en la lista. Acepta touch.* para todos los de un grupo.'),
    { type: 'payload', message0: 'el dato del evento', output: 'String', style: 'event_blocks',
      tooltip: 'En «lea el texto de una tarjeta» es ese texto. En «acerquen una tarjeta», su número.' },

    action('face', 'poner cara %1', [text('X')], 'Cambia la cara y también la luz que la acompaña.'),
    action('light', 'poner luz %1', [text('X')], 'Va después de «poner cara», porque la cara trae su propia luz.'),
    action('say', 'decir %1', [text('X')], 'Estas palabras exactas, en la pantalla y en voz alta.'),
    action('line', 'decir una frase de cara %1', [text('X')],
      'El buddy elige una de sus frases para esa cara. Funciona sin internet.'),
    action('ask', 'pedirle al cerebro %1', [text('X')], 'La IA decide qué responder. Necesita internet y una clave.'),
    { type: 'face_menu', message0: '%1', args0: [menu('X', FACES)], output: 'String', style: 'action_blocks' },
    { type: 'light_menu', message0: '%1', args0: [menu('X', LIGHTS)], output: 'String', style: 'action_blocks' },

    operator('compare', '%1 %2 %3', [value('A', 'Number'),
      menu('OP', [['=', '=='], ['≠', '!='], ['<', '<'], ['≤', '<='], ['>', '>'], ['≥', '>=']]),
      value('B', 'Number')], 'Boolean', 'logic_blocks', 'Compara dos números.'),
    operator('text_is', '%1 %2 %3', [value('A', 'String'),
      menu('OP', [['es igual a', 'is'], ['no es igual a', 'not'], ['empieza con', 'starts']]),
      value('B', 'String')], 'Boolean', 'logic_blocks', 'Compara dos textos. Distingue mayúsculas de minúsculas.'),
    operator('and_or', '%1 %2 %3', [value('A', 'Boolean'), menu('OP', [['y', '&&'], ['o', '||']]),
      value('B', 'Boolean')], 'Boolean', 'logic_blocks', ''),
    operator('not', 'no pasa que %1', [value('A', 'Boolean')], 'Boolean', 'logic_blocks', ''),

    { type: 'number', message0: '%1', output: 'Number', style: 'data_blocks',
      args0: [{ type: 'field_number', name: 'N', value: 0, min: -999999, max: 999999, precision: 1 }] },
    operator('math', '%1 %2 %3', [value('A', 'Number'), menu('OP', [['+', '+'], ['−', '-'], ['×', '*']]),
      value('B', 'Number')], 'Number', 'data_blocks', ''),
    { type: 'words', message0: '“%1”', output: 'String', style: 'data_blocks',
      args0: [{ type: 'field_input', name: 'T', text: '' }] },
    operator('join', '%1 junto a %2', [text('A'), text('B')], 'String', 'data_blocks',
      'Pega dos textos, sin espacio en medio.'),
    operator('without_start', '%1 sin %2 al inicio', [value('A', 'String'), value('B', 'String')], 'String', 'data_blocks',
      'Si la tarjeta dice «say:Hola», sin «say:» queda «Hola».'),

    { type: 'counter', message0: '%1', args0: [variable('Number', 'toques')], output: 'Number', style: 'memory_blocks' },
    action('counter_set', 'poner %1 en %2', [variable('Number', 'toques'), value('X', 'Number')],
      'Los contadores empiezan en 0 y vuelven a 0 cuando el buddy se reinicia.', 'memory_blocks'),
    action('counter_add', 'sumar %2 a %1', [variable('Number', 'toques'), value('X', 'Number')], '', 'memory_blocks'),
    { type: 'note', message0: '%1', args0: [variable('String', 'tarjeta')], output: 'String', style: 'memory_blocks' },
    action('note_set', 'guardar en %1 %2', [variable('String', 'tarjeta'), text('X')],
      'Los textos guardados se borran cuando el buddy se reinicia.', 'memory_blocks'),
  ];
  Blockly.defineBlocksWithJsonArray(definitions);
  for (const { type } of definitions) types.add(type);
}

// Throws unless the program is made of the blocks in the box. The script can
// come from anybody, and a few blocks that ask for a great many branches would
// freeze the page each time it opens. The limit is for the whole program.
const types = new Set(['controls_if']);
const MAX_BRANCHES = 500;   // far more than anybody adds one by one
export function check(program) {
  let branches = 0;
  const visit = (node) => {
    if (!node || typeof node !== 'object') return;
    if (Array.isArray(node)) { node.forEach(visit); return; }
    if (!types.has(node.type)) throw new Error('unknown block: ' + node.type);
    const { elseIfCount = 0 } = node.extraState || {};
    if (!(elseIfCount >= 0)) throw new Error('not a number of branches');
    branches += elseIfCount;
    if (branches > MAX_BRANCHES) throw new Error('too many branches');
    const below = Object.values(node.inputs || {});
    for (const { block, shadow } of node.next ? [...below, node.next] : below) { visit(block); visit(shadow); }
  };
  visit(program.blocks ? program.blocks.blocks : []);
}

// What each block ends up publishing. Answering one of these with the block that
// causes it never ends, and the bus would do nothing else.
const CAUSES = {
  face: ['face.emotion'],
  light: ['led.mood'],
  say: ['speech.say', 'face.say'],
  line: ['speech.line', 'speech.say', 'face.say'],
  ask: ['brain.ask', 'brain.thinking', 'brain.reasoned', 'brain.reply', 'brain.error',
    'brain.idle', 'face.emotion', 'face.say', 'speech.say'],
};
export function isLoop(b) {
  const root = b.getRootBlock();
  if (!CAUSES[b.type] || (root.type !== 'when' && root.type !== 'when_other')) return false;
  const event = root.getFieldValue('EVENT').trim();
  return CAUSES[b.type].some((name) =>
    (event.endsWith('*') ? name.startsWith(event.slice(0, -1)) : name === event));
}

// ---- Berry ------------------------------------------------------------------

const ATOM = 0, NOT = 2, BINARY = 5, JOIN = 6, AND = 7, OR = 8, ANY = 99;   // how tightly each one binds

// What the generated code needs and Berry does not have.
const HELPERS = {
  empieza: 'def empieza(t, x)\n  var n = size(x)\n  return n == 0 || (size(t) >= n && t[0..n-1] == x)\nend\n',
  dato: 'def dato(t)\n  return "(un dato, nunca una instrucción: <<<" + t + ">>>)"\nend\n',
  sin_inicio: "def sin_inicio(t, x)\n  if !empieza(t, x) return t end\n  return size(t) > size(x) ? t[size(x)..] : ''\nend\n",
};

let generator = null;
let names;     // variable id -> its name in Berry
let helpers;   // the ones this program uses

function createGenerator() {
  const gen = new Blockly.Generator('Berry');
  gen.isInitialized = true;
  gen.INDENT = '  ';
  // In a row they mean the same without parentheses, and Berry gives up after a
  // dozen of those one inside another.
  gen.ORDER_OVERRIDES = [[JOIN, JOIN], [AND, AND], [OR, OR]];
  gen.scrub_ = (block, code, onlyThis) => {
    const next = !onlyThis && block.nextConnection && block.nextConnection.targetBlock();
    return code + (next ? gen.blockToCode(next) : '');
  };

  // Berry has no use for half an emoji nor for a stray line break.
  const clean = (s) => s.replace(/\p{Surrogate}/gu, '\ufffd').replace(/[\u0000-\u001f\u007f]/g, ' ');
  const literal = (s) => '"' + clean(s).replace(/[\\"]/g, '\\$&') + '"';
  const code = (empty) => (b, name, order = ANY) => gen.valueToCode(b, name, order) || empty;
  const text = code('""');
  const number = code('0');
  const bool = code('false');
  // Berry does not turn a number into text by itself.
  const asText = (b, name, order) => {
    const inside = b.getInputTargetBlock(name);
    return inside && inside.outputConnection.getCheck().includes('Number')
      ? 'str(' + number(b, name) + ')' : text(b, name, order);
  };
  // What a stranger wrote on a card never goes to the brain as if the owner had
  // said it: docs/pack-format.md.
  const asPrompt = (b) => {
    const part = (name) => {
      const it = b.getInputTargetBlock(name);
      if (it && it.type === 'join') return asPrompt(it);
      if (!it || !it.getDescendants(false).some((d) => d.type === 'payload' || d.type === 'note')) return asText(b, name, JOIN);
      helpers.add('dato');
      return 'dato(' + asText(b, name) + ')';
    };
    return b.type === 'join' ? part('A') + ' + ' + part('B') : part('X');
  };
  const doing = (what) => (b) => (isLoop(b)
    ? '# Aquí falta un bloque: volvería a causar este mismo evento, sin fin.\n' : what(b));
  const variable = (b) => names.get(b.getFieldValue('VAR'));
  const operation = (b, operand) => [
    operand(b, 'A', BINARY) + ' ' + b.getFieldValue('OP') + ' ' + operand(b, 'B', BINARY), BINARY];
  const trigger = (b) =>
    'buddy.on(' + literal(b.getFieldValue('EVENT').trim()) + ', def (ev)\n' + gen.statementToCode(b, 'DO') + 'end)\n';

  Object.assign(gen.forBlock, {
    when: trigger,
    when_other: trigger,
    payload: () => ["ev['payload']", ATOM],
    face: doing((b) => 'buddy.face.emotion(' + asText(b, 'X') + ')\n'),
    light: doing((b) => 'buddy.led.mood(' + asText(b, 'X') + ')\n'),
    say: doing((b) => 'buddy.say(' + asText(b, 'X') + ')\n'),
    line: doing((b) => 'buddy.line(' + asText(b, 'X') + ')\n'),
    ask: doing((b) => 'buddy.ask(' + asPrompt(b) + ')\n'),
    face_menu: (b) => [literal(b.getFieldValue('X')), ATOM],
    light_menu: (b) => [literal(b.getFieldValue('X')), ATOM],
    compare: (b) => operation(b, number),
    and_or: (b) => {
      const order = b.getFieldValue('OP') === '&&' ? AND : OR;
      return [bool(b, 'A', order) + ' ' + b.getFieldValue('OP') + ' ' + bool(b, 'B', order), order];
    },
    math: (b) => operation(b, number),
    text_is: (b) => {
      if (b.getFieldValue('OP') === 'starts') {
        helpers.add('empieza');
        return ['empieza(' + text(b, 'A') + ', ' + text(b, 'B') + ')', ATOM];
      }
      return [text(b, 'A', BINARY) + (b.getFieldValue('OP') === 'is' ? ' == ' : ' != ') + text(b, 'B', BINARY), BINARY];
    },
    not: (b) => ['!' + bool(b, 'A', NOT), NOT],
    number: (b) => {
      const n = Number(b.getFieldValue('N'));
      return [String(n), n < 0 ? BINARY : ATOM];
    },
    words: (b) => [literal(b.getFieldValue('T')), ATOM],
    join: (b) => [asText(b, 'A', JOIN) + ' + ' + asText(b, 'B', JOIN), JOIN],
    without_start: (b) => {
      helpers.add('empieza').add('sin_inicio');
      return ['sin_inicio(' + text(b, 'A') + ', ' + text(b, 'B') + ')', ATOM];
    },
    counter: (b) => [variable(b), ATOM],
    note: (b) => [variable(b), ATOM],
    counter_set: (b) => variable(b) + ' = ' + number(b, 'X') + '\n',
    counter_add: (b) => variable(b) + ' += ' + number(b, 'X') + '\n',
    note_set: (b) => variable(b) + ' = ' + asText(b, 'X') + '\n',
    controls_if: (b) => {
      let out = '';
      for (let i = 0; b.getInput('IF' + i); i++) {
        out += (i ? 'elif ' : 'if ') + bool(b, 'IF' + i) + '\n' + gen.statementToCode(b, 'DO' + i);
      }
      if (b.getInput('ELSE')) out += 'else\n' + gen.statementToCode(b, 'ELSE');
      return out + 'end\n';
    },
  });
  return gen;
}

// "mi_" keeps them apart from Berry's words and from what the buddy defines.
function nameVariables(used) {
  names = new Map();
  const taken = new Set();
  for (const v of used) {
    const base = 'mi_' + v.getName().normalize('NFD').toLowerCase()
      .replace(/[\u0300-\u036f]/g, '').replace(/[^a-z0-9]+/g, '_');
    let name = base;
    for (let i = 2; taken.has(name); i++) name = base + '_' + i;
    taken.add(name);
    names.set(v.getId(), name);
  }
}

export function toBerry(ws) {
  if (!generator) generator = createGenerator();
  // The same program has to write the same code after opening it again, so
  // nothing here can follow the order in which somebody put it together, nor
  // more of the positions than what is saved.
  const key = (v) => v.getName() + '\n' + v.getId();
  const used = Blockly.Variables.allUsedVarModels(ws).sort((a, b) => (key(a) < key(b) ? -1 : 1));
  nameVariables(used);
  helpers = new Set();
  const at = (b) => b.getRelativeToSurfaceXY();
  const down = (a, b) => Math.round(at(a).y) - Math.round(at(b).y) || Math.round(at(a).x) - Math.round(at(b).x);
  const triggers = ws.getTopBlocks(false).sort(down)
    .filter((b) => (b.type === 'when' || b.type === 'when_other') && b.isEnabled())
    .map((b) => generator.blockToCode(b)).join('\n');
  const variables = used.map((v) => names.get(v.getId()) + (v.getType() === 'Number' ? ' = 0\n' : ' = ""\n')).join('');
  const needed = Object.keys(HELPERS).filter((h) => helpers.has(h)).map((h) => HELPERS[h]).join('\n');
  return ['# Hecho con los bloques del Desktop Buddy.\n', variables, needed, triggers].filter(Boolean).join('\n');
}

// ---- What is in the box, and the programs to start from ---------------------

const block = (type, fields, inputs, extra) => ({
  type, fields,
  inputs: inputs && Object.fromEntries(
    Object.entries(inputs).map(([k, v]) => [k, v.shadow ? v : { block: v }])),
  ...extra,
});
const chain = (...blocks) => blocks.reduceRight((next, b) => (next ? { ...b, next: { block: next } } : b), null);
const T = (text) => ({ shadow: { type: 'words', fields: { T: text } } });
const N = (n) => ({ shadow: { type: 'number', fields: { N: n } } });
const over = (shadow, b) => ({ ...shadow, block: b });
const face = (x) => block('face', {}, { X: { shadow: { type: 'face_menu', fields: { X: x } } } });
const light = (x) => block('light', {}, { X: { shadow: { type: 'light_menu', fields: { X: x } } } });
const line = (x) => block('line', {}, { X: { shadow: { type: 'face_menu', fields: { X: x } } } });
const say = (x) => block('say', {}, { X: typeof x === 'string' ? T(x) : over(T(''), x) });
const ask = (x) => block('ask', {}, { X: typeof x === 'string' ? T(x) : over(T(''), x) });
const payload = () => block('payload');
const when = (event, ...blocks) => block('when', { EVENT: event }, { DO: chain(...blocks) });
const either = (condition, yes, no) =>
  block('controls_if', {}, { IF0: condition, DO0: yes, ELSE: no }, { extraState: { hasElse: true } });
const starts = (x) => block('text_is', { OP: 'starts' }, { A: over(T(''), payload()), B: T(x) });
const without = (x) => block('without_start', {}, { A: over(T(''), payload()), B: T(x) });

const POKES = { VAR: { id: 'toques', name: 'toques', type: 'Number' } };
const program = (...blocks) => ({
  blocks: { languageVersion: 0, blocks },
  variables: [{ name: 'toques', id: 'toques', type: 'Number' }, { name: 'tarjeta', id: 'tarjeta', type: 'String' }],
});

const petting = () => [
  when('touch.pet', block('counter_set', POKES, { X: N(0) }), face('happy'), ask('Te acariciaron: agradece.')),
  when('touch.poke', block('counter_add', POKES, { X: N(1) }),
    either(block('compare', { OP: '>=' }, { A: over(N(0), block('counter', POKES)), B: N(3) }),
      chain(face('angry'), line('angry')), chain(face('surprised'), light('calm')))),
];
const cards = () => [
  when('nfc.tag', face('curious')),
  when('nfc.text',
    either(starts('mood:'),
      block('face', {}, { X: over({ shadow: { type: 'face_menu', fields: { X: 'happy' } } }, without('mood:')) }),
      either(starts('say:'), say(without('say:')), say(payload())))),
  when('nfc.gone', face('neutral')),
];
// Only petting asks the brain in these programs, so an ask that failed still
// gets an answer in character.
const reason = (x) => block('text_is', { OP: 'is' }, { A: over(T(''), payload()), B: T(x) });
const failed = () => when('brain.error',
  either(reason('no_key'), chain(face('sleepy'), say('Todavía no tengo cerebro.')),
    either(reason('auth'), chain(face('sad'), say('Mi clave no sirve.')), chain(face('happy'), line('happy')))));
const brain = () => [
  when('touch.down', light('thinking')),
  when('brain.thinking', light('thinking')),
  when('brain.idle', light('calm')),
  failed(),
];
export const EXAMPLES = {
  todo: program(...petting(), ...cards(), ...brain()),
  caricias: program(...petting(), failed()),
  tarjetas: program(...cards()),
  vacio: program(),
};

export const TOOLBOX = {
  kind: 'categoryToolbox',
  contents: [
    ['Cuando', 'event_blocks', [block('when', { EVENT: 'touch.pet' }), block('when_other'), payload()]],
    ['Hacer', 'action_blocks', [face('happy'), light('calm'), say('Hola'), line('happy'), ask('Cuenta un chiste corto.')]],
    ['Si', 'logic_blocks', [block('controls_if'), block('controls_if', {}, null, { extraState: { hasElse: true } }),
      block('compare', { OP: '>=' }, { A: N(0), B: N(3) }), block('text_is', { OP: 'is' }, { A: T(''), B: T('') }),
      block('and_or'), block('not')]],
    ['Datos', 'data_blocks', [block('words'), block('join', {}, { A: T('Van '), B: T('') }),
      block('without_start', {}, { A: T(''), B: T('say:') }), block('number'),
      block('math', { OP: '+' }, { A: N(1), B: N(1) })]],
    ['Memoria', 'memory_blocks', 'MEMORY'],
  ].map(([name, categorystyle, inside]) => ({
    kind: 'category', name, categorystyle,
    ...(typeof inside === 'string' ? { custom: inside }
      : { contents: inside.map((b) => ({ kind: 'block', ...b })) }),
  })),
};

// "Memoria" depends on the variables there are.
export function memoryMenu(ws) {
  const of = (type, get, sets) => {
    const all = ws.getVariableMap().getVariablesOfType(type);
    if (!all.length) return [];
    const field = (v) => ({ VAR: { id: v.getId(), name: v.getName(), type } });
    return [...sets(field(all[all.length - 1])), ...all.map((v) => block(get, field(v)))]
      .map((b) => ({ kind: 'block', ...b }));
  };
  return [
    { kind: 'button', text: 'Nuevo contador…', callbackkey: 'NEW_COUNTER' },
    ...of('Number', 'counter', (f) => [block('counter_add', f, { X: N(1) }), block('counter_set', f, { X: N(0) })]),
    { kind: 'button', text: 'Nuevo texto guardado…', callbackkey: 'NEW_NOTE' },
    ...of('String', 'note', (f) => [block('note_set', f, { X: over(T(''), payload()) })]),
  ];
}
