// Copies the files of the user interface, as listed in ui/resources.json, into a folder with the layout
// the program serves (for tests). Usage: node tools/stage-ui.mjs <target folder>
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');

export function uiFiles() {
  return JSON.parse(fs.readFileSync(path.join(ROOT, 'ui', 'resources.json'), 'utf8')).files;
}

function isInside(root, file) {
  const relative = path.relative(root, file);
  return relative !== '..' && !relative.startsWith('..' + path.sep) && !path.isAbsolute(relative);
}

export function stageUi(target) {
  const realRoot = fs.realpathSync(ROOT);
  const files = Object.entries(uiFiles()).map(([served, source]) => {
    // Markup Ninja stages only its own files (issue #40; tools/check-resources.mjs checks more)
    const written = path.resolve(ROOT, source);
    if (!isInside(ROOT, written)) {
      throw new Error(`ui/resources.json: ${served} lies outside Markup Ninja: ${source}`);
    }
    const from = fs.realpathSync(written);
    if (!isInside(realRoot, from)) {
      throw new Error(`ui/resources.json: ${served} leads outside Markup Ninja: ${source}`);
    }
    return [served, from];
  });

  fs.rmSync(target, { recursive: true, force: true });
  for (const [served, from] of files) {
    const to = path.join(target, served);
    fs.mkdirSync(path.dirname(to), { recursive: true });
    fs.copyFileSync(from, to);
  }
  return target;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  console.log(stageUi(path.resolve(process.argv[2] || path.join(ROOT, 'tests', '.stage', 'ui'))));
}
