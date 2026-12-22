// Copia los .md del repositorio a Starlight, sin tocar los originales: pone el
// título y el estado, y convierte los enlaces entre archivos en enlaces del
// sitio. Un enlace a algo que no es una página va a GitHub.
import { readFileSync, writeFileSync, mkdirSync, rmSync, existsSync, statSync, readdirSync } from 'node:fs';
import { dirname, join, posix } from 'node:path';
import { fileURLToPath } from 'node:url';
import GithubSlugger from 'github-slugger';
import { todas, secciones } from '../paginas.mjs';

const SITIO = dirname(dirname(fileURLToPath(import.meta.url)));
const REPO = dirname(SITIO);
const GH = 'https://github.com/HackLab-Oriente/desktop-buddy';
const BASE = '/desktop-buddy';
const DOCS = join(SITIO, 'src/content/docs');
const PUBLICO = join(SITIO, 'public');

rmSync(DOCS, { recursive: true, force: true });
rmSync(PUBLICO, { recursive: true, force: true });
const leer = (f) => readFileSync(join(REPO, f), 'utf8');
const escribir = (f, t) => { mkdirSync(dirname(f), { recursive: true }); writeFileSync(f, t); };

// Las cercas de código no llevan enlaces ni encabezados.
const fuera = (t, fn) => t.split(/(^[ \t]*```[\s\S]*?^[ \t]*```[ \t]*$)/m).map((x, i) => (i % 2 ? x : fn(x))).join('');
const anclas = (t) => { const s = new GithubSlugger(); const r = new Set(); fuera(t, (x) => { for (const m of x.matchAll(/^#{1,6}\s+(.+)$/gm)) r.add(s.slug(m[1].replace(/[`*]/g, '').replace(/\[([^\]]*)\]\([^)]*\)/g, '$1'))); return x; }); return r; };

function secciones_de(t, h2) {
  const partes = t.split(/^(?=## )/m);
  return h2.map((h) => { const p = partes.find((x) => x.startsWith(`## ${h}\n`)); if (!p) throw new Error(`falta «${h}»`); return h2.length === 1 ? p.replace(/^## .*\n/, '').replace(/^###/gm, '##') : p; }).join('\n');
}
for (const p of todas) {
  if (!p.fuente) continue;
  const t = leer(p.fuente).replace(/^# .*\n/, '');
  p.texto = p.h2 ? secciones_de(t, p.h2) : t;
  p.anclas = anclas(p.texto);
  // Con una sola sección, su encabezado pasa a ser el título de la página.
  if (p.h2?.length === 1) p.inicio = [...anclas(`## ${p.h2[0]}`)][0];
}
const url = (p, a = '') => `${BASE}/${p.ruta}.html${a ? '#' + a : ''}`;
const rotos = [];
function enlace(desde, dest) {
  if (/^(https?:|mailto:)/.test(dest)) return dest;
  let [ruta, a = ''] = dest.split('#');
  a = decodeURIComponent(a);
  const f = ruta ? posix.normalize(posix.join(posix.dirname(desde.fuente), ruta)).replace(/\/$/, '') : desde.fuente;
  const c = todas.filter((p) => p.fuente === f || p.html === f);
  if (a) { const i = c.find((p) => p.inicio === a); if (i) return url(i); const q = c.find((p) => p.anclas?.has(a)); if (q) return q === desde ? `#${a}` : url(q, a); }
  if (c.length) { if (a && c[0].fuente) rotos.push(`${desde.fuente}: ${dest}`); return url(c[0]); }
  if (!existsSync(join(REPO, f))) { rotos.push(`${desde.fuente}: ${dest}`); return dest; }
  return `${GH}/${statSync(join(REPO, f)).isDirectory() ? 'tree' : 'blob'}/main/${f}${a ? '#' + a : ''}`;
}
const AVISOS = {
  propuesta: ':::caution[Propuesta]\nEsta página describe un diseño acordado o en discusión. No todo existe en el firmware.\n:::\n\n',
  historico: ':::note[Histórico]\nSe conserva como registro. Puede no coincidir con el buddy de hoy.\n:::\n\n',
  vigente: '',
  nfc: ':::caution[El lector NFC va a cambiar]\nEl grupo reemplaza el RC522 por el **PN532**. El firmware actual todavía solo maneja el RC522, así que un PN532 no funcionará hasta que exista su driver.\n:::\n\n',
};
for (const p of todas) {
  if (p.html) continue;
  const cuerpo = fuera(p.texto, (x) => x
    .replace(/(\]\()([^)\s]+)(\))/g, (_, a, d, b) => a + enlace(p, d) + b));
  const fm = { title: p.titulo, description: p.desc, editUrl: `${GH}/edit/main/${p.fuente}` };
  escribir(join(DOCS, `${p.ruta}.md`), `---\n${Object.entries(fm).map(([k, v]) => `${k}: ${JSON.stringify(v)}`).join('\n')}\n---\n\n${AVISOS[p.estado]}${p.aviso ? AVISOS[p.aviso] : ''}${cuerpo}`);
}

// Las páginas interactivas se publican igual, con una barra para volver y lo
// que les falta para verse bien en un teléfono.
for (const p of todas) {
  if (!p.html) continue;
  let t = leer(p.html);
  const falta = [
    /<meta charset/i.test(t) ? '' : '<meta charset="utf-8">',
    /name="viewport"/i.test(t) ? '' : '<meta name="viewport" content="width=device-width, initial-scale=1">',
  ].join('');
  const estado = p.estado === 'historico' ? 'Histórico: puede no coincidir con el buddy de hoy' : p.estado === 'propuesta' ? 'Propuesta: no todo existe en el firmware' : '';
  const barra = `<nav class="db-barra" data-pagefind-ignore><a href="${BASE}/index.html">Desktop Buddy</a><span aria-hidden="true">/</span><a href="${BASE}/index.html#${p.seccion.id}">${p.seccion.titulo}</a>${estado ? `<em>${estado}</em>` : ''}</nav>`;
  const css = '<style>.db-barra{all:initial;display:flex;flex-wrap:wrap;gap:4px 10px;align-items:center;box-sizing:border-box;padding:12px 16px;margin:0 0 20px;font:15px/1.4 system-ui,sans-serif;background:#0b1512;color:#b9cbc4;border-radius:10px}.db-barra a{all:unset;cursor:pointer;color:#5be7be;padding:4px 0}.db-barra a:hover{text-decoration:underline}.db-barra a:focus-visible{outline:2px solid #5be7be;outline-offset:2px}.db-barra em{font-style:normal;margin-inline-start:auto;color:#ffd48a}</style>';
  if (!/<!doctype/i.test(t)) t = `<!DOCTYPE html>\n<html lang="es">\n<head>${falta}\n${t.replace(/(<\/style>)(?![\s\S]*<\/style>)/, `$1</head>\n<body>`)}\n</body>\n</html>`;
  else if (falta) t = t.replace(/<head[^>]*>/i, (m) => m + falta);
  t = t.replace(/href="index\.html"/g, `href="${BASE}/index.html"`);
  t = t.replace(/href="([\w-]+\.html)"/g, (m, f) => { const q = todas.find((x) => x.html === `docs/${f}`); return q ? `href="${url(q)}"` : m; });
  t = t.replace(/<body([^>]*)>/i, (_, a) => `<body${a} data-pagefind-body>${css}${barra}`);
  escribir(join(PUBLICO, `${p.ruta}.html`), t);
  // La dirección de antes sigue funcionando.
  escribir(join(PUBLICO, p.html.replace(/^docs\//, '')), `<!DOCTYPE html><html lang="es"><meta charset="utf-8"><title>${p.titulo}</title><meta name="robots" content="noindex"><link rel="canonical" href="${url(p)}"><meta http-equiv="refresh" content="0;url=${url(p)}"><a href="${url(p)}">${p.titulo}</a></html>`);
}

// Portada
const tarjetas = secciones.map((s) => {
  const ps = todas.filter((p) => p.seccion === s);
  return `<section id="${s.id}"><h2>${s.titulo}</h2><ul>${ps.map((p) => `<li><a href="${url(p)}">${p.titulo}</a><span>${p.desc}</span></li>`).join('')}</ul></section>`;
}).join('\n');
escribir(join(DOCS, 'index.mdx'), readFileSync(join(SITIO, 'paginas/portada.mdx'), 'utf8').replace('{/* SECCIONES */}', tarjetas));
// Un documento nuevo que nadie puso en el mapa no saldría en el sitio.
for (const f of readdirSync(join(REPO, 'docs'))) {
  if (!/\.(md|html)$/.test(f) || ['README.md', 'index.html'].includes(f)) continue;
  if (!todas.some((p) => p.fuente === `docs/${f}` || p.html === `docs/${f}`)) rotos.push(`docs/${f}: falta en site/paginas.mjs`);
}
if (rotos.length) { console.error('Por corregir:\n' + rotos.join('\n')); process.exitCode = 1; }
console.log(`${todas.length} páginas (${todas.filter((p) => p.html).length} interactivas)`);
