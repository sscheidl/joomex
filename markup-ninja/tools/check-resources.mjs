// Resource boundary check of Markup Ninja (issue #40). Markup Ninja builds, tests and runs on its own:
// nothing it serves, imports or builds may come from outside this folder, and in particular nothing from the frozen
// single-file editor (the folder html-school-editor next to this one, owner's decision of 2026-11-30). The check finds:
//
//  1. a source in ui/resources.json that is missing, is not a file, or lies outside this folder, by its written path
//     or by its real path (links and junctions followed);
//  2. a served path that is not a clean absolute path;
//  3. a relative import or re-export in a served script (also over several lines, also `import()`) that names no
//     served file, and any import that is not relative (a package, another host);
//  4. a local file that a served page or script names (src and href of the pages, url() of the style sheet,
//     "assets/…" and "js/…" strings of the scripts) and that is not served;
//  5. a relative import of the tools and tests that cannot be resolved or leaves this folder by its written or real path;
//  6. a relative path into the frozen editor's folder (".." then html-school-editor, with / or \) in a source, script, test, manifest or build
//     file of this folder. Documentation (*.md) may name it as history.
//
// Usage: node tools/check-resources.mjs [--root <folder>]. Prints every problem and exits with 1 if there is one.
// The tests in tests/ui/boundary.test.mjs give it folders with such problems; CMake runs it as the test
// `resource_boundary` on every platform when Node is found.
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const HERE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const FROZEN = /\.\.(?:[\\/]+\.\.)*[\\/]+html-school-editor\b/;
const CODE = new Set(['.js', '.mjs', '.cjs', '.json', '.html', '.css', '.cpp', '.hpp', '.h', '.in', '.ps1', '.cmake', '.txt', '.rc', '.manifest']);
const SKIP = new Set(['.git', 'node_modules', 'third_party', 'build', 'build-test', 'out', '.stage']);

const inside = (root, p) => p === root || p.startsWith(root + path.sep);

// The static and dynamic imports and re-exports of a script: their specifiers.
function importsOf(text) {
  const out = [];
  const patterns = [
    // at the start of a statement only, so that a string such as '@import' is not taken for one
    /(?:^|[;}])\s*import\s*(?:[\w*$\s{},]*?\bfrom\s*)?['"]([^'"\n]+)['"]/gm,  // import x from '…', import { a,\n b } from '…', import '…'
    /(?:^|[;}])\s*export\s*(?:\*|\{[^}]*\})\s*(?:as\s+[\w$]+\s*)?from\s*['"]([^'"\n]+)['"]/gm,
    /\bimport\s*\(\s*['"]([^'"\n]+)['"]\s*\)/g,
  ];
  for (const re of patterns) for (const m of text.matchAll(re)) out.push(m[1]);
  return out;
}

// Local addresses a page, a style sheet or a script of the interface names ('' entries are left out).
function localRefsOf(served, text) {
  const ext = path.posix.extname(served);
  const refs = [];
  if (ext === '.html') for (const m of text.matchAll(/\b(?:src|href)\s*=\s*["']([^"']*)["']/gi)) refs.push(m[1]);
  if (ext === '.css') for (const m of text.matchAll(/url\(\s*["']?([^"')]+)["']?\s*\)/gi)) refs.push(m[1]);
  if (ext === '.js') for (const m of text.matchAll(/['"`]((?:assets|js)\/[^'"`\s${}]+\.[a-z0-9]+)['"`]/gi)) refs.push(m[1]);
  return refs.filter((r) => r && !/^(?:[a-z][a-z0-9+.-]*:|#|\/\/)/i.test(r));
}

function* filesBelow(dir) {
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    if (SKIP.has(entry.name)) continue;
    const p = path.join(dir, entry.name);
    if (entry.isDirectory()) yield* filesBelow(p);
    else if (entry.isFile()) yield p;
  }
}

export function checkResources(root = HERE) {
  const problems = [];
  const writtenRoot = path.resolve(root);
  const realRoot = fs.realpathSync(writtenRoot);
  const manifestFile = path.join(root, 'ui', 'resources.json');
  let files;
  try { files = JSON.parse(fs.readFileSync(manifestFile, 'utf8')).files; } catch (e) { return [`ui/resources.json cannot be read: ${e.message}`]; }
  if (!files || typeof files !== 'object') return ['ui/resources.json has no "files"'];

  const served = new Map();  // served path -> real file
  for (const [key, source] of Object.entries(files)) {
    if (typeof source !== 'string' || !source) { problems.push(`${key}: no source`); continue; }
    if (!/^\/[A-Za-z0-9._\-/]+$/.test(key) || key.split('/').some((s) => s === '..' || s === '.')) problems.push(`${key}: the served path is not a clean absolute path`);
    const written = path.resolve(root, source);
    if (path.isAbsolute(source) || !inside(writtenRoot, written)) { problems.push(`${key}: ${source} lies outside Markup Ninja`); continue; }
    let real;
    try { real = fs.realpathSync(written); } catch { problems.push(`${key}: ${source} is missing`); continue; }
    if (!inside(realRoot, real)) { problems.push(`${key}: ${source} leads outside Markup Ninja (${real})`); continue; }
    if (!fs.statSync(real).isFile()) { problems.push(`${key}: ${source} is not a file`); continue; }
    served.set(key, real);
  }

  for (const [key, real] of served) {
    const ext = path.posix.extname(key);
    if (!['.js', '.html', '.css'].includes(ext)) continue;
    const text = fs.readFileSync(real, 'utf8');
    const dir = path.posix.dirname(key);
    if (ext === '.js') {
      for (const spec of importsOf(text)) {
        if (!/^\.\.?\//.test(spec)) { problems.push(`${key}: imports "${spec}", which is not a file of the interface`); continue; }
        const target = path.posix.normalize(path.posix.join(dir, spec));
        if (!served.has(target)) problems.push(`${key}: imports "${spec}" (${target}), which is not served`);
      }
    }
    for (const ref of localRefsOf(key, text)) {
      const clean = ref.split(/[?#]/)[0];
      const target = ext === '.js' ? '/' + clean : path.posix.normalize(path.posix.join(dir, clean));
      if (!served.has(target)) problems.push(`${key}: names "${ref}" (${target}), which is not served`);
    }
  }

  for (const file of filesBelow(root)) {
    const rel = path.relative(root, file);
    const ext = path.extname(file).toLowerCase();
    if (ext === '.md' || !(CODE.has(ext) || path.basename(file) === 'CMakeLists.txt')) continue;
    const text = fs.readFileSync(file, 'utf8');
    const top = rel.split(path.sep)[0];
    if ((top === 'tools' || top === 'tests') && (ext === '.mjs' || ext === '.js')) {
      const importer = pathToFileURL(file);
      for (const spec of importsOf(text)) {
        if (!/^\.\.?\//.test(spec)) continue;
        const label = `${rel}: imports "${spec}"`;
        try {
          const written = fileURLToPath(new URL(spec, importer));
          if (!inside(writtenRoot, written)) {
            problems.push(`${label}, which lies outside Markup Ninja`);
            continue;
          }
          if (!inside(realRoot, fs.realpathSync(written))) problems.push(`${label}, which leads outside Markup Ninja`);
        } catch {
          problems.push(`${label}, which cannot be resolved`);
        }
      }
    }
    text.split(/\r?\n/).forEach((line, i) => {
      if (FROZEN.test(line)) problems.push(`${rel}:${i + 1}: names a path to the frozen html-school-editor`);
    });
  }
  return problems;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const at = process.argv.indexOf('--root');
  const root = path.resolve(at > 0 && process.argv[at + 1] ? process.argv[at + 1] : HERE);
  const problems = checkResources(root);
  for (const p of problems) console.log('FAIL ' + p);
  console.log(problems.length ? `resource boundary: ${problems.length} problem(s)` : 'resource boundary: ok');
  process.exit(problems.length ? 1 : 0);
}
