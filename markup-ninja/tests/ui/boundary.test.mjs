// Architecture test (issue #40): Markup Ninja depends on nothing outside its own folder, and never
// again on the frozen single-file editor. tools/check-resources.mjs is run on this folder, and on disposable copies
// into which one dependency at a time is put back; each must be found. No browser is needed.
import test from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { pathToFileURL } from 'node:url';
import { ROOT } from '../../tools/stage-ui.mjs';
import { checkResources } from '../../tools/check-resources.mjs';

// A copy of this folder (sources, interface, tools and tests; no build output), with a folder of the frozen editor's
// name next to it, as in the repository. `change(root)` puts one problem into the copy.
function copyWith(change) {
  const top = fs.mkdtempSync(path.join(os.tmpdir(), 'mn-boundary-'));
  const root = path.join(top, 'markup-ninja');
  const skip = new Set(['.stage', 'build', 'build-test', 'out', 'third_party', 'node_modules', '.git']);
  fs.cpSync(ROOT, root, { recursive: true, filter: (src) => !skip.has(path.basename(src)) });
  fs.mkdirSync(path.join(top, 'html-school-editor', 'src', 'js'), { recursive: true });
  fs.writeFileSync(path.join(top, 'html-school-editor', 'src', 'js', 'util.js'), 'export const x = 1;\n');
  change(root);
  return { top, root };
}
const manifest = (root) => path.join(root, 'ui', 'resources.json');
function editManifest(root, edit) {
  const m = JSON.parse(fs.readFileSync(manifest(root), 'utf8'));
  edit(m.files);
  fs.writeFileSync(manifest(root), JSON.stringify(m, null, 2));
}
const has = (problems, re) => problems.some((p) => re.test(p));
// The path into the frozen editor is put together here, so that this file does not name it itself.
const OLD = ['..', 'html-school-editor'].join('/');

test('this folder: every resource lies inside Markup Ninja, every import and named file is served', () => {
  assert.deepEqual(checkResources(ROOT), []);
  const files = JSON.parse(fs.readFileSync(manifest(ROOT), 'utf8')).files;
  for (const source of Object.values(files)) assert.ok(!source.startsWith('..') && !path.isAbsolute(source), source);
});

test('a dependency put back into the frozen editor is found: manifest, symbolic link, tools and build', () => {
  // the manifest names a module of the frozen editor again
  const a = copyWith((root) => editManifest(root, (f) => { f['/js/shared/util.js'] = OLD + '/src/js/util.js'; }));
  const pa = checkResources(a.root);
  assert.ok(has(pa, /\/js\/shared\/util\.js: \.\.\/html-school-editor\/src\/js\/util\.js lies outside Markup Ninja/), pa.join('\n'));
  assert.ok(has(pa, /ui[\\/]resources\.json:\d+: names a path to the frozen html-school-editor/), pa.join('\n'));
  // a file inside the folder that is a link to the outside (where the system allows links)
  let linked = true;  // Windows may refuse symbolic links without developer mode; the case is then left out
  const b = copyWith((root) => {
    const link = path.join(root, 'ui', 'js', 'shared', 'util.js');
    fs.rmSync(link);
    try { fs.symlinkSync(path.join(root, '..', 'html-school-editor', 'src', 'js', 'util.js'), link, 'file'); } catch { linked = false; }
  });
  if (linked) {
    const pb = checkResources(b.root);
    assert.ok(has(pb, /\/js\/shared\/util\.js: ui\/js\/shared\/util\.js leads outside Markup Ninja/), pb.join('\n'));
  }
  // a test or tool that imports from the frozen editor, and a build file that names it
  const c = copyWith((root) => {
    fs.writeFileSync(path.join(root, 'tests', 'ui', 'old.test.mjs'), `import { x } from '../../${OLD}/src/js/util.js';\n`);
    fs.appendFileSync(path.join(root, 'CMakeLists.txt'), `\n# set(OLD "\${CMAKE_SOURCE_DIR}/${OLD}/src/js")\n`);
  });
  const pc = checkResources(c.root);
  assert.ok(has(pc, /tests[\\/]ui[\\/]old\.test\.mjs: imports "\.\.\/\.\.\/\.\.\/html-school-editor\/src\/js\/util\.js", which lies outside Markup Ninja/), pc.join('\n'));
  assert.ok(has(pc, /CMakeLists\.txt:\d+: names a path to the frozen html-school-editor/), pc.join('\n'));
  // documentation may name the frozen editor as history
  const d = copyWith((root) => fs.appendFileSync(path.join(root, 'docs', 'STATUS.md'), `\nHistory: ${OLD}/src/js/util.js\n`));
  assert.deepEqual(checkResources(d.root), []);
  for (const x of [a, b, c, d]) fs.rmSync(x.top, { recursive: true, force: true });
});

test('staging and tool or test imports follow directory links when checking the boundary', async (t) => {
  const { top, root } = copyWith(() => {});
  t.after(() => fs.rmSync(top, { recursive: true, force: true }));

  const shared = path.join(root, 'ui', 'js', 'shared');
  const external = path.join(top, 'html-school-editor', 'src', 'js');
  const type = process.platform === 'win32' ? 'junction' : 'dir';
  try {
    fs.symlinkSync(shared, path.join(root, 'tools', 'local-link'), type);
    fs.symlinkSync(external, path.join(root, 'tools', 'external-link'), type);
  } catch (error) {
    if (process.platform !== 'win32' || !['EPERM', 'EACCES'].includes(error.code)) throw error;
    t.skip('Windows denied creation of directory links');
    return;
  }

  const { stageUi } = await import(pathToFileURL(path.join(root, 'tools', 'stage-ui.mjs')).href);
  const probe = path.join(root, 'tests', 'ui', 'linked-import.mjs');
  const served = '/js/shared/util.js';
  editManifest(root, (files) => { files[served] = 'tools/local-link/util.js'; });
  fs.writeFileSync(probe, "import '../../tools/local-link/util.js?probe=1';\n");
  assert.deepEqual(checkResources(root), []);
  const staged = stageUi(path.join(top, 'staged'));
  const stagedUtil = path.join(staged, served);
  const expectedUtil = fs.readFileSync(path.join(shared, 'util.js'));
  assert.deepEqual(fs.readFileSync(stagedUtil), expectedUtil);

  editManifest(root, (files) => { files[served] = 'tools/external-link/util.js'; });
  fs.writeFileSync(probe, "import '../../tools/external-link/util.js';\n");
  assert.throws(() => stageUi(staged), /\/js\/shared\/util\.js leads outside Markup Ninja/);
  assert.deepEqual(fs.readFileSync(stagedUtil), expectedUtil);
  const problems = checkResources(root);
  assert.ok(has(problems, /\/js\/shared\/util\.js: tools\/external-link\/util\.js leads outside Markup Ninja/), problems.join('\n'));
  assert.ok(has(problems, /linked-import\.mjs: imports "\.\.\/\.\.\/tools\/external-link\/util\.js", which leads outside Markup Ninja/), problems.join('\n'));
});

test('a served script, page or style sheet that needs a file that is not served is found', () => {
  const e = copyWith((root) => {
    fs.writeFileSync(path.join(root, 'ui', 'js', 'extra.js'), [
      "import { a } from './missing.js';",
      "import {\n  b,\n  c,\n} from './shared/nowhere.js';",
      "export * from '../outside.js';",
      "import 'some-package';",
      "const pic = 'assets/nope.png';",
      "const s = '@import' && 1;  // a string, not an import",
    ].join('\n') + '\n');
    fs.appendFileSync(path.join(root, 'ui', 'edit-frame.html'), '\n<link rel="stylesheet" href="fehlt.css">\n');
    fs.appendFileSync(path.join(root, 'ui', 'style.css'), '\n.x { background: url("assets/fehlt.png"); }\n');
    editManifest(root, (f) => { f['/js/extra.js'] = 'ui/js/extra.js'; f['/js/gone.js'] = 'ui/js/gone.js'; f['/../x.js'] = 'ui/js/main.js'; });
  });
  const pe = checkResources(e.root);
  for (const re of [
    /\/js\/extra\.js: imports "\.\/missing\.js" \(\/js\/missing\.js\), which is not served/,
    /\/js\/extra\.js: imports "\.\/shared\/nowhere\.js"/,
    /\/js\/extra\.js: imports "\.\.\/outside\.js"/,
    /\/js\/extra\.js: imports "some-package", which is not a file of the interface/,
    /\/js\/extra\.js: names "assets\/nope\.png"/,
    /\/edit-frame\.html: names "fehlt\.css"/,
    /\/style\.css: names "assets\/fehlt\.png"/,
    /\/js\/gone\.js: ui\/js\/gone\.js is missing/,
    /\/\.\.\/x\.js: the served path is not a clean absolute path/,
  ]) assert.ok(has(pe, re), re + '\n' + pe.join('\n'));
  assert.ok(!has(pe, /@import/), 'a string is not an import');
  fs.rmSync(e.top, { recursive: true, force: true });
});
