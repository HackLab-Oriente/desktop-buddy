// The reflexes as blocks. Only loaded when somebody opens them: Blockly is ten
// times the rest of the page.

import { check, defineBlocks, EXAMPLES, isLoop, memoryMenu, toBerry, TOOLBOX } from './blockdefs.js';

// The version is in the path because the buddy lets browsers keep these files.
const BLOCKLY = '/blockly-13.3.0/';

const phone = matchMedia('(max-width: 820px)');
const night = matchMedia('(prefers-color-scheme: dark)');

// The colours of the wires that go to each piece on the board. The names end as
// Blockly's do: controls_if brings its own, logic_blocks.
const WIRES = {
  event_blocks: ['#a3521c', '#8a4417', '#74380f'],
  action_blocks: ['#1f2629', '#39444a', '#0b0e10'],
  logic_blocks: ['#2c7540', '#235f33', '#1c4d29'],
  data_blocks: ['#8a6410', '#72520b', '#5c4208'],
  memory_blocks: ['#6b46a3', '#573788', '#472c70'],
};

let area = null;
let ws = null;
let themes = null;
let changed = null;   // told of every change somebody makes
let ready = false;    // false while there is no program in them, or only half

function load(tag, props) {
  return new Promise((resolve, reject) => {
    const node = Object.assign(document.createElement(tag), props);
    node.onload = resolve;
    node.onerror = () => { node.remove(); reject(new Error('not loaded: ' + (props.src || props.href))); };
    document.head.append(node);
  });
}

let loading = null;
function loadBlockly() {
  if (!loading) {
    loading = (async () => {
      await load('link', { rel: 'stylesheet', href: '/blocks.css' });
      // In order, and one at a time: the buddy serves one request at once.
      for (const file of ['blockly.js', 'blocks.js', 'es.js']) await load('script', { src: BLOCKLY + file });
      Blockly.Msg.NEW_VARIABLE_TITLE = '¿Cómo se llama?';
      Blockly.Msg.CONTROLS_IF_HELPURL = '';   // a page on GitHub
      defineBlocks();
      themes = { day: createTheme(false), night: createTheme(true) };
    })();
    loading.catch(() => { loading = null; });
  }
  return loading;
}

function createTheme(dark) {
  const wires = dark ? { ...WIRES, action_blocks: ['#38444a', '#4a585f', '#6d7e86'] } : WIRES;
  const style = ([colourPrimary, colourSecondary, colourTertiary]) => ({ colourPrimary, colourSecondary, colourTertiary });
  const ink = dark ? '#eef1ef' : '#15191b';
  const focus = dark ? '#00beff' : '#0077a3';
  return Blockly.Theme.defineTheme(dark ? 'buddy-night' : 'buddy-day', {
    name: dark ? 'buddy-night' : 'buddy-day',
    base: Blockly.Themes.Zelos,
    blockStyles: Object.fromEntries(Object.entries(wires).map(([k, c]) => [k, style(c)])),
    categoryStyles: Object.fromEntries(Object.entries(wires).map(([k, c]) => [k, { colour: c[0] }])),
    fontStyle: { family: 'system-ui, -apple-system, "Segoe UI", Roboto, sans-serif', weight: '600', size: 12 },
    componentStyles: {
      workspaceBackgroundColour: dark ? '#111415' : '#ffffff',
      toolboxBackgroundColour: dark ? '#1b1f20' : '#e8ebe7',
      toolboxForegroundColour: ink,
      flyoutBackgroundColour: dark ? '#23292b' : '#f3f5f2',
      flyoutForegroundColour: ink,
      flyoutOpacity: 1,
      scrollbarColour: dark ? '#5d686b' : '#8f9a9c',
      insertionMarkerColour: focus,
      insertionMarkerOpacity: 0.4,
      selectedGlowColour: focus,
    },
  });
}
const theme = () => (night.matches ? themes.night : themes.day);

function inject() {
  ws = Blockly.inject(area, {
    toolbox: TOOLBOX, theme: theme(), renderer: 'zelos', rendererOverrides: { CORNER_RADIUS: 3 },
    media: BLOCKLY,   // or it asks Blockly's own server
    sounds: false, trashcan: false,
    horizontalLayout: phone.matches, toolboxPosition: phone.matches ? 'end' : 'start',
    zoom: { wheel: true, pinch: true, startScale: phone.matches ? 0.75 : 0.85, minScale: 0.4, maxScale: 1.6 },
    move: { scrollbars: true, drag: true, wheel: false },
  });
  area.querySelectorAll('.blocklyToolboxCategoryContainer').forEach((row, i) => {
    row.style.setProperty('--wire', WIRES[TOOLBOX.contents[i].categorystyle][0]);
  });
  ws.registerToolboxCategoryCallback('MEMORY', memoryMenu);
  const create = (type) => () =>
    Blockly.Variables.createVariableButtonHandler(ws, () => ws.refreshToolboxSelection(), type);
  ws.registerButtonCallback('NEW_COUNTER', create('Number'));
  ws.registerButtonCallback('NEW_NOTE', create('String'));
  ws.addChangeListener(Blockly.Events.disableOrphans);   // a loose block does nothing: let it show
  ws.addChangeListener((ev) => {
    if (ev.isUiEvent || ws.isDragging()) return;
    warn();
    if (ready) changed();
  });
}

function warn() {
  for (const b of ws.getAllBlocks()) {
    b.setWarningText(isLoop(b) ? 'Aquí no hace nada: volvería a causar este mismo evento, sin fin.' : null);
  }
}

export const isReady = () => ready;
export const getCode = () => toBerry(ws);

// What it takes to open it again. Without the ids, which say nothing and are a
// third of it.
export function getProgram() {
  return JSON.parse(JSON.stringify(Blockly.serialization.workspaces.save(ws),
    (key, value) => {
      if (!value || typeof value !== 'object' || !value.type || value.name !== undefined) return value;
      const { id, x, y, ...rest } = value;
      return x === undefined ? rest : { ...rest, x: Math.round(x), y: Math.round(y) };
    }));
}

// Throws when it is not a program these blocks can open.
export function openProgram(program, canUndo) {
  check(program);
  ready = false;
  if (canUndo) Blockly.Events.setGroup(true);
  else Blockly.Events.disable();
  try {
    Blockly.serialization.workspaces.load(program, ws, { recordUndo: canUndo });
    if (program.blocks && program.blocks.blocks.some((b) => b.x === undefined)) tidy();
    warn();
    ready = true;
  } finally {
    if (!ready) ws.clear();
    if (canUndo) Blockly.Events.setGroup(false);
    else Blockly.Events.enable();
  }
  if (!canUndo) ws.clearUndo();
  ws.scroll(0, 0);
}

export function openExample(name, canUndo) {
  openProgram(EXAMPLES[name], canUndo);
}

function tidy() {
  let y = 20;
  for (const b of ws.getTopBlocks(true)) {
    const at = b.getRelativeToSurfaceXY();
    b.moveBy(20 - at.x, y - at.y);
    y += b.getHeightWidth().height + 24;
  }
}

export const undo = () => ws.undo(false);
export const redo = () => ws.undo(true);

// To call when they come into sight or leave it.
export function resize() {
  if (ws) Blockly.svgResize(ws);
}
export function putAway() {
  if (ws) Blockly.hideChaff();
}

// `onChange` hears of every change, also of where a block is, but not of the
// programs opened without undo.
export async function start(node, onChange) {
  await loadBlockly();
  if (ws) return;
  area = node;
  changed = onChange;
  inject();
  night.addEventListener('change', () => ws.setTheme(theme()));
  // The toolbox goes to the bottom or to the side, and only when injecting.
  phone.addEventListener('change', () => {
    const program = ready ? getProgram() : null;
    ready = false;
    ws.dispose();
    inject();
    if (!program) return;
    openProgram(program, false);
    changed();   // what was being typed went with the old ones, untold
  });
}
