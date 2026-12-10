// Builds the SCORM 1.2 package of Markup Ninja for the browser and the separate sample project (markup-ninja-web).
//
//   node tools/build.mjs            -> dist/markup-ninja-scorm-<version>.zip, dist/markup-ninja-beispielprojekt-<version>.zip,
//                                      dist/package/ (the same files unpacked), dist/samples/*.zip, dist/SHA256SUMS
//
// Reproducible: the same checkout gives the same bytes (sorted entries, a fixed file date, pictures drawn by
// tools/make-images.mjs, DEFLATE by the pinned fflate). Nothing is downloaded. Read from outside this folder: only the
// licence file of Markup Ninja (../markup-ninja/LICENSE), whose copyright notice the MIT licence asks to ship.
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { zipSync, strToU8 } from '../media/vendor/fflate/browser.js';
import { PICTURES } from './make-images.mjs';

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const pkg = JSON.parse(fs.readFileSync(path.join(ROOT, 'package.json'), 'utf8'));
export const VERSION = pkg.version;
// The date written into every ZIP entry, built from local fields so the DOS time is the same in every time zone.
export const MTIME = new Date(2026, 11, 10, 12, 0, 0);
const DIST = path.join(ROOT, 'dist');

const sha256 = (bytes) => crypto.createHash('sha256').update(bytes).digest('hex');
const byPath = (a, b) => (a < b ? -1 : a > b ? 1 : 0);

function walk(dir, base = dir) {
  const out = [];
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isSymbolicLink()) throw new Error('symbolic link in the sources: ' + full);
    if (entry.isDirectory()) out.push(...walk(full, base));
    else out.push(path.relative(base, full).split(path.sep).join('/'));
  }
  return out.sort(byPath);
}

// A zip of { path: bytes } with sorted entries and the fixed date. Pictures are stored, text deflated.
export function zipFiles(files) {
  const input = {};
  for (const name of Object.keys(files).sort(byPath)) {
    input[name] = [files[name], { level: /\.(png|jpe?g|gif|webp)$/i.test(name) ? 0 : 9, mtime: MTIME }];
  }
  return zipSync(input);
}

// The files of a sample project: its text files from samples/<name>/ and its pictures from make-images.mjs.
export function sampleFiles(name) {
  const files = {};
  const dir = path.join(ROOT, 'samples', name);
  for (const rel of walk(dir)) files[rel.normalize('NFC')] = fs.readFileSync(path.join(dir, rel));
  for (const [rel, draw] of Object.entries(PICTURES[name])) files[rel.normalize('NFC')] = draw();
  return files;
}

const xml = (s) => s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;');

export function manifest(files) {
  const list = files.filter((f) => f !== 'imsmanifest.xml').map((f) => '      <file href="' + xml(f) + '"/>').join('\n');
  return `<?xml version="1.0" encoding="UTF-8"?>
<manifest identifier="markup-ninja-web-${VERSION}" version="${VERSION}"
  xmlns="http://www.imsproject.org/xsd/imscp_rootv1p1p2"
  xmlns:adlcp="http://www.adlnet.org/xsd/adlcp_rootv1p2">
  <metadata>
    <schema>ADL SCORM</schema>
    <schemaversion>1.2</schemaversion>
  </metadata>
  <organizations default="org-markup-ninja">
    <organization identifier="org-markup-ninja">
      <title>Markup Ninja – HTML üben</title>
      <item identifier="item-markup-ninja" identifierref="res-markup-ninja" isvisible="true">
        <title>Markup Ninja – HTML üben</title>
      </item>
    </organization>
  </organizations>
  <resources>
    <resource identifier="res-markup-ninja" type="webcontent" adlcp:scormtype="sco" href="index.html">
${list}
    </resource>
  </resources>
</manifest>
`;
}

export function build({ quiet = false } = {}) {
  const files = {};
  const src = path.join(ROOT, 'src');
  for (const rel of walk(src)) files[rel] = fs.readFileSync(path.join(src, rel));
  // in the package under lib/, not vendor/: Moodle's recommended web server rules refuse every address with /vendor/
  files['lib/fflate/browser.js'] = fs.readFileSync(path.join(ROOT, 'media/vendor/fflate/browser.js'));
  files['lib/fflate/LICENSE'] = fs.readFileSync(path.join(ROOT, 'media/vendor/fflate/LICENSE'));

  // the pinned library must match dependencies.json
  const deps = JSON.parse(fs.readFileSync(path.join(ROOT, 'dependencies.json'), 'utf8'));
  for (const f of deps.fflate.files) {
    const have = sha256(fs.readFileSync(path.join(ROOT, 'media/vendor/fflate', f.shipped_as || f.path)));
    if (have !== f.sha256) throw new Error('fflate ' + f.path + ': SHA-256 ' + have + ' does not match dependencies.json');
  }

  const mnLicense = fs.readFileSync(path.join(ROOT, '..', 'markup-ninja', 'LICENSE'), 'utf8');
  const fflateLicense = fs.readFileSync(path.join(ROOT, 'media/vendor/fflate/LICENSE'), 'utf8');
  files['LICENSE.txt'] = strToU8(mnLicense);
  files['THIRD-PARTY-NOTICES.txt'] = strToU8('Markup Ninja für den Browser ' + VERSION + ' enthält:\n\nfflate ' + deps.fflate.version + ' (' + deps.fflate.license + '), ' + deps.fflate.homepage + '\n\n' + fflateLicense);
  files['js/version.js'] = strToU8('// Generated by tools/build.mjs.\nexport const VERSION = ' + JSON.stringify(VERSION) + ';\n');
  files['js/notices.js'] = strToU8('// Generated by tools/build.mjs from the licence files.\nexport const NOTICES = ' + JSON.stringify([
    { title: 'Markup Ninja (MIT-Lizenz):', text: mnLicense.trim() },
    { title: 'fflate ' + deps.fflate.version + ' (MIT-Lizenz), für ZIP-Dateien:', text: fflateLicense.trim() },
  ], null, 1) + ';\n');

  const weltraum = zipFiles(sampleFiles('weltraum'));
  const schulgarten = zipFiles(sampleFiles('schulgarten'));
  files['js/sample-project.js'] = strToU8('// Generated by tools/build.mjs: the practice project "Weltraum" as a ZIP (base64), opened through the same\n// checks as any imported project.\nexport const SAMPLE_NAME = \'Weltraum\';\nexport const SAMPLE_PROJECT = \'' + Buffer.from(weltraum).toString('base64') + '\';\n');

  // the start check learns the program's module files and the version
  const boot = Buffer.from(files['js/boot.js']).toString('utf8');
  const modules = Object.keys(files).filter((n) => n.endsWith('.js') && n !== 'js/boot.js' && n !== 'js/app.js').sort(byPath);
  if (!boot.includes('  var FILES = [];\n') || !boot.includes("  var VERSION = '';\n")) throw new Error('js/boot.js: FILES or VERSION placeholder missing');
  files['js/boot.js'] = strToU8(boot.replace('  var FILES = [];\n', '  var FILES = ' + JSON.stringify(modules) + ';\n').replace("  var VERSION = '';\n", '  var VERSION = ' + JSON.stringify(VERSION) + ';\n'));

  const names = Object.keys(files).concat('imsmanifest.xml').sort(byPath);
  files['imsmanifest.xml'] = strToU8(manifest(names));
  const scormZip = zipFiles(files);

  fs.rmSync(DIST, { recursive: true, force: true });
  for (const [rel, bytes] of Object.entries(files)) {
    const to = path.join(DIST, 'package', rel);
    fs.mkdirSync(path.dirname(to), { recursive: true });
    fs.writeFileSync(to, bytes);
  }
  fs.mkdirSync(path.join(DIST, 'samples'), { recursive: true });
  fs.writeFileSync(path.join(DIST, 'samples', 'weltraum.zip'), weltraum);
  const out = {
    [`markup-ninja-scorm-${VERSION}.zip`]: scormZip,
    [`markup-ninja-beispielprojekt-${VERSION}.zip`]: schulgarten,
  };
  const sums = [];
  for (const [name, bytes] of Object.entries(out)) {
    fs.writeFileSync(path.join(DIST, name), bytes);
    sums.push(sha256(bytes) + '  ' + name);
  }
  fs.writeFileSync(path.join(DIST, 'SHA256SUMS'), sums.join('\n') + '\n');
  if (!quiet) { console.log('Markup Ninja (browser) ' + VERSION); for (const s of sums) console.log(s); }
  return { files, out, sums };
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) build();
