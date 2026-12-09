/*
 * Build simulator/index.html: one file, no server needed.
 *   node tools/build.mjs [firmware.bin]   (default ../firmware/build/kcusb.bin)
 *
 * The page is the KC-USB's: board.json and its stock image (its pin map); KC Studio's simulator is this page,
 * copied.
 *
 * The ES modules in src/ are wrapped one by one (each in its own scope,
 * imports turned into reads of the module objects), then the board
 * (board.json) and the firmware are inlined.
 */
import { readFileSync, writeFileSync } from 'fs';
import { dirname, join, basename } from 'path';
import { fileURLToPath } from 'url';

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '..');
const fwPath = process.argv[2] ?? join(root, '..', 'firmware', 'build', 'kcusb.bin');
const ORDER = ['rv32', 'loader', 'usb', 'ch592', 'board', 'sim', 'kc-game', 'board-art', 'script', 'ui'];
// modules that live elsewhere: the game file reader, and the board's drawing KC Studio's upload pictures use too
const FROM = { 'kc-game': join(root, '..', 'web', 'src'), 'board-art': join(root, '..', 'web', 'src') };

let bundle = '"use strict";\n';
for (const name of ORDER) {
  let src = readFileSync(join(FROM[name] ?? join(root, 'src'), `${name}.mjs`), 'utf8');
  const exported = [...src.matchAll(/^export\s+(?:class|function|const|let)\s+([A-Za-z_$][\w$]*)/gm)].map((m) => m[1]);
  src = src.replace(/^import\s*\{([^}]*)\}\s*from\s*'\.\/([\w-]+)\.mjs';?$/gm,
    (_, names, mod) => `const {${names}} = __m_${mod.replace(/-/g, '_')};`);
  src = src.replace(/^export\s+(class|function|const|let)\s/gm, '$1 ');
  if (/^\s*(import|export)\b/m.test(src)) throw new Error(`${name}.mjs: an import/export the bundler doesn't handle`);
  bundle += `const __m_${name.replace(/-/g, '_')} = (() => {\n${src}\nreturn { ${exported.join(', ')} };\n})();\n`;
}
const fw = readFileSync(fwPath);
const board = JSON.parse(readFileSync(join(root, 'board.json'), 'utf8'));
bundle += `__m_ui.start({ board: ${JSON.stringify(board)}, firmware: ${JSON.stringify(fw.toString('base64'))}, ` +
  `firmwareName: ${JSON.stringify(basename(fwPath))} });\n`;
const html = readFileSync(join(root, 'src', 'template.html'), 'utf8')
  .replace('__BUNDLE__', () => bundle.split('</script>').join('<\\/script>'));
writeFileSync(join(root, 'index.html'), html);
console.log(`index.html: ${(html.length / 1024).toFixed(0)} KB (the KC-USB, firmware ${fwPath.split('/').slice(-2).join('/')}, ${(fw.length / 1024).toFixed(1)} KB)`);
