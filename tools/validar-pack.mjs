#!/usr/bin/env node
// Revisa packs sin el buddy: node tools/validar-pack.mjs packs/zero mi-gata.zip
// Sale con 1 si alguno tiene errores. Los avisos no cuentan. Hace falta Node 22.
//
// It is the same check as the page «Personalidad». The syntax of main.be is not in
// it: the buddy looks at that when the pack is put in use.

import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join } from 'node:path';

const www = new URL('../firmware/components/webui/www/', import.meta.url);
const { checkPack } = await import(new URL('packcheck.js', www));
const { fromZip } = await import(new URL('packfile.js', www));

function fromFolder(folder) {
  const files = new Map();
  const walk = (under) => {
    for (const entry of readdirSync(join(folder, under), { withFileTypes: true })) {
      if (entry.name.startsWith('.')) continue;
      const path = under + entry.name;
      if (entry.isDirectory()) walk(path + '/');
      else files.set(path, readFileSync(join(folder, path)));
    }
  };
  walk('');
  return files;
}

const wanted = process.argv.slice(2);
if (!wanted.length) {
  console.error('Uso: node tools/validar-pack.mjs <carpeta o .zip>…');
  process.exit(2);
}
let failed = false;
for (const path of wanted) {
  try {
    const files = statSync(path).isDirectory() ? fromFolder(path) : await fromZip(new Uint8Array(readFileSync(path)));
    const { errors, warnings } = checkPack(files);
    failed ||= errors.length > 0;
    console.log(`${path}: ${errors.length} errores, ${warnings.length} avisos`);
    for (const [word, list] of [['error', errors], ['aviso', warnings]]) {
      for (const { file, text } of list) console.log(`  ${word}  ${file ? file + ': ' : ''}${text}`);
    }
  } catch (err) {
    failed = true;
    console.log(`${path}: ${err.message}`);
  }
}
process.exit(failed ? 1 : 0);
