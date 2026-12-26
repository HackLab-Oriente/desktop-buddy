// The buddy with its lid off, drawn once: the settings show it whole, and the
// lists take single pieces out of it with <use>. Presentation attributes and
// no style="": the page's Content-Security-Policy blocks those.

const SVG_NS = 'http://www.w3.org/2000/svg';

function range(n, fn) {
  return Array.from({ length: n }, (_, i) => fn(i)).join('');
}

const WIRES = ['#c8372d', '#23282a', '#e0a21b', '#3f8f4e', '#2f6fb5', '#8a5aa8', '#e8e4da', '#d8702a'];

const BOARD = `
    <defs>
    <linearGradient id="metal" x1="0" y1="0" x2="1" y2="1"><stop stop-color="#dfe3e4"/><stop offset="1" stop-color="#a9b1b4"/></linearGradient>
    <linearGradient id="glass" x1="0" y1="0" x2="1" y2="1"><stop stop-color="#1d2326"/><stop offset=".5" stop-color="#050708"/></linearGradient>
    <linearGradient id="copper" x1="0" y1="0" x2="1" y2="1"><stop stop-color="#eab37e"/><stop offset="1" stop-color="#b9713d"/></linearGradient>
    </defs>
    <g class="wires" fill="none" stroke-width="5" stroke-linecap="round" id="wires"></g>
    <g id="piece-base" data-piece="base"><rect x="56" y="46" width="196" height="520" rx="8" fill="#0a0c0d" opacity=".28"/><rect x="48" y="36" width="196" height="520" rx="8" fill="#23292c"/><path d="M48 44a8 8 0 0 1 8-8h180a8 8 0 0 1 8 8" fill="none" stroke="#4d575b" stroke-width="2"/><g id="pins"></g>
    <g fill="#15181a"><rect x="86" y="356" width="34" height="26"/><rect x="172" y="350" width="30" height="40"/><rect x="132" y="400" width="24" height="16"/></g><g fill="#c9a266"><rect x="92" y="334" width="12" height="7"/><rect x="112" y="334" width="12" height="7"/><rect x="132" y="334" width="12" height="7"/><rect x="152" y="334" width="12" height="7"/><rect x="132" y="430" width="12" height="7"/></g>
    </g>
    <g id="piece-wifi" data-piece="wifi"><path d="M72 20h148v78H72z" fill="#14181a"/><path d="M84 86V34h20v40h20V34h20v40h20V34h20v40h22" fill="none" stroke="#d9b36c" stroke-width="7" stroke-linejoin="round"/><circle data-end="wifi" cx="84" cy="58" r="1" fill="none"/></g>
    <g id="piece-brain" data-piece="brain"><path d="M72 98h148v216H72z" fill="#14181a"/><rect x="82" y="108" width="128" height="196" rx="5" fill="url(#metal)"/><path d="M82 113a5 5 0 0 1 5-5h118" fill="none" stroke="#fff" stroke-width="2" opacity=".7"/><rect x="97" y="126" width="98" height="98" rx="2" fill="none" stroke="#8d979a" stroke-width="1.5"/><g fill="#4b5558" font-family="ui-monospace,monospace"><text x="97" y="250" font-size="15" font-weight="700">ESP32-S3</text><text x="97" y="270" font-size="12">N16R8</text></g><circle data-end="brain" cx="96" cy="206" r="1" fill="none"/></g>
    <g id="piece-boot" data-piece="boot"><rect x="80" y="444" width="36" height="30" rx="3" fill="url(#metal)"/><circle cx="98" cy="459" r="9" fill="#101315"/><text x="80" y="488" fill="#c4ccce" font-family="ui-monospace,monospace" font-size="11">BOOT</text><circle data-end="boot" cx="86" cy="459" r="1" fill="none"/></g>
    <g id="piece-auth" data-piece="auth"><rect x="88" y="494" width="46" height="50" rx="6" fill="url(#metal)"/><rect x="96" y="534" width="30" height="16" rx="6" fill="#7d8689"/><rect x="158" y="494" width="46" height="50" rx="6" fill="url(#metal)"/><rect x="166" y="534" width="30" height="16" rx="6" fill="#7d8689"/><circle data-end="auth" cx="96" cy="520" r="1" fill="none"/></g>
    <g id="piece-leds" data-piece="leds"><circle cx="506" cy="208" r="178" fill="#0a0c0d" opacity=".25"/><circle cx="498" cy="196" r="178" fill="#23292c"/><circle cx="498" cy="196" r="177" fill="none" stroke="#4d575b" stroke-width="2"/><g id="lamps"></g><circle data-end="leds" cx="652" cy="282" r="1" fill="none"/></g>
    <g id="piece-device" data-piece="device"><circle cx="498" cy="196" r="134" fill="#15191b"/><circle cx="498" cy="196" r="122" fill="url(#glass)"/><g fill="#00beff"><rect x="438" y="166" width="42" height="56" rx="20"/><rect x="516" y="166" width="42" height="56" rx="20"/></g><path d="M408 140a108 108 0 0 1 70-50" stroke="#fff" stroke-width="5" stroke-linecap="round" fill="none" opacity=".13"/><circle data-end="device" cx="606" cy="150" r="1" fill="none"/></g>
    <g id="piece-voice" data-piece="voice" transform="translate(-214 12)"><circle cx="634" cy="502" r="62" fill="#0a0c0d" opacity=".25"/><circle cx="626" cy="490" r="62" fill="#3a4245"/><circle cx="626" cy="490" r="50" fill="#1a1e20"/><circle cx="626" cy="490" r="22" fill="#4a5457"/><path d="M611 482a18 18 0 0 1 16-10" stroke="#8d989c" stroke-width="3" fill="none"/><circle data-end="voice" cx="634" cy="550" r="1" fill="none"/></g>
    <g id="piece-reflexes" data-piece="reflexes" transform="translate(186 -8)"><rect x="342" y="452" width="150" height="112" rx="10" fill="#0a0c0d" opacity=".25"/><rect x="334" y="442" width="150" height="112" rx="10" fill="url(#copper)"/><path d="M334 452a10 10 0 0 1 10-10h130" stroke="#ffe0bf" stroke-width="2" fill="none"/><path d="M392 528c-10-14-20-18-14-26 5-6 13 1 17 6v-34c0-10 14-10 14 0v20l20 5c8 2 9 8 8 14l-4 20" fill="none" stroke="#6e3d1a" stroke-width="4" stroke-linejoin="round" stroke-linecap="round"/><circle data-end="reflexes" cx="472" cy="470" r="1" fill="none"/></g>`
  .replace('<g id="pins"></g>', '<g>' + range(22, (i) => [52, 232].map((x) =>
    `<rect x="${x}" y="${50 + i * 22.6}" width="8" height="12" rx="2" fill="#d9b36c"/>`).join('')) + '</g>')
  .replace('<g id="lamps"></g>', '<g>' + range(12, (i) =>
    `<g transform="rotate(${i * 30 + 15} 498 196)"><rect x="488" y="30" width="20" height="20" rx="3" fill="#eef1f0"/><circle cx="498" cy="40" r="6.5" fill="#7fdcff"/></g>`) + '</g>')
  .replace(' id="wires"></g>', '>' + range(WIRES.length, (i) =>
    `<path stroke="${WIRES[i]}" d="M238 ${190 + i * 22.6}C${300 + i * 5} ${190 + i * 22.6} ${286 + i * 9} ${330 - i * 3} ${440 + i * 14} ${338 + i % 2}"/>`) +
    '<path stroke="#d8702a" d="M238 416C420 380 440 480 524 488"/>' +
    '<path stroke="#c8372d" d="M238 438C300 438 300 484 354 488"/>' +
    '<path stroke="#23282a" d="M238 461C290 461 300 504 352 508"/></g>');

// Where each piece is in the drawing, to show it alone.
const PIECE_BOX = {
  wifi: '68 14 156 92',
  brain: '82 108 128 128',
  boot: '78 439 40 40',
  auth: '82 460 128 128',
  device: '362 60 272 272',
  leds: '316 14 370 370',
  voice: '344 434 142 142',
  reflexes: '514 428 166 126',
};

export function drawBoard(svg) {
  svg.setAttribute('viewBox', '0 0 720 610');
  svg.innerHTML = BOARD;
}

export function drawPiece(piece) {
  const svg = document.createElementNS(SVG_NS, 'svg');
  svg.setAttribute('viewBox', PIECE_BOX[piece]);
  svg.setAttribute('aria-hidden', 'true');
  svg.setAttribute('class', 'icon');
  svg.innerHTML = `<use href="#piece-${piece}"/>`;
  return svg;
}
