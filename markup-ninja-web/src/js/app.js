// User interface of Markup Ninja in the browser (markup-ninja-web, SCORM package). Derived from ui/js/main.js of
// Markup Ninja (see docs/MODULE_ORIGINS.md): the code pane, the editable page pane, the dialogs that take turns and
// the guards against late answers stay. The messages to the C++ core are replaced by direct calls:
//   project-store.js  the working project in memory (the one source of truth)
//   browser-host.js   file dialog and download
//   preview.js        managed addresses, read-only page view, notes about addresses
//   project-zip.js    ZIP import and export
//   scorm12.js        start and confirmed completion in the learning platform
import { createCodeEditor } from './editor/editor.js';
import { createVisualEditor } from './editor/visual.js';
import { createPalette } from './editor/palette.js';
import { nearestZoom, nextZoom, ZOOM_DEFAULT } from './editor/zoom.js';
import { addressProblems, PROBLEM_TEXT } from './editor/checks.js';
import { breaksOfRaw, createBreaks, lfOf } from './editor/breaks.js';
import { NO_BODY, PROBE, pictureTag, placeFor } from './editor/insertplace.js';
import { createProjectStore, LIMITS } from './project-store.js';
import { readProjectZip, exportProjectZip } from './project-zip.js';
import { pickFile, download, downloadName } from './browser-host.js';
import { createServices, createPageView, fragmentTarget, hasFragment, addressNotes } from './preview.js';
import { baseName, kindOf, relativeAddress, resolveAddress, segmentsOf } from './paths.js';
import { createScorm } from './scorm12.js';
import { helpBody, taskBody, SAVE_NOTE } from './help.js';
import { SAMPLE_PROJECT, SAMPLE_NAME } from './sample-project.js';
import { VERSION } from './version.js';

const $ = (id) => document.getElementById(id);
const els = {};
for (const id of ['version', 'versionBottom', 'bTheme', 'ninjaLogo', 'bProject', 'bNew', 'bExport', 'bView', 'bTask', 'bFinish', 'lmsState', 'bUndo', 'bRedo', 'bFind', 'bPicture',
  'docName', 'docState', 'work', 'projectName', 'bFold', 'files', 'pos', 'findBar', 'findText', 'bFindPrev', 'bFindNext', 'findCount', 'bFindClose',
  'srcBox', 'gutterIn', 'hlIn', 'marksIn', 'src', 'split', 'srcPane', 'pvPane', 'notes', 'bNotes', 'noteList', 'pvSlot', 'welcome', 'status', 'dlg', 'dlgTitle', 'dlgBody', 'dlgButtons',
  'visualFrame', 'viewFrame', 'visualHint', 'visualTools', 'visualCommands', 'pageTitle', 'bColor', 'colorBar', 'bColorMenu', 'palette', 'bHelp', 'bPickTable',
  'bPrint', 'printCode', 'paneMode', 'finishedBanner']) els[id] = $(id);

const PREVIEW_DELAY = 300;
const PICTURE_ACCEPT = '.png,.jpg,.jpeg,.gif,.webp,image/png,image/jpeg,image/gif,image/webp';
const ZIP_ACCEPT = '.zip,application/zip,application/x-zip-compressed';

const state = {
  store: null,          // the working project (project-store.js)
  doc: null,            // { path, name, committed }: committed = the raw text last taken into the project
  opening: 0,           // op of the page on its way (0: none); only its answer is taken
  picture: null,        // { op, doc, insert, size, at, revision } of the picture being chosen
  opId: 0,
  problems: [],
  missing: [],
  notesOpen: false,
  modal: 0,
  viewMode: false,      // "Ansehen": the read-only page view with working links
  viewNote: '',
  fragment: null,       // { op, fragment } to show once the page of that open request is shown
  finished: false,      // the learning platform's session was closed after a confirmed completion
  importing: false,
  previewTimer: 0,
  // The name of the last ZIP handed to the browser while the pupil has not yet confirmed that it was saved. No
  // browser reports whether a download was saved (it may be refused or cancelled), so the project is not replaced
  // on the strength of a download alone.
  unconfirmedDownload: '',
};

const scorm = createScorm(window);
const editor = createCodeEditor(els, onTextChanged);
const services = createServices(() => state.store);
let lastPane = 'code';
let projectGeneration = 0;
const visual = createVisualEditor(els, editor, {
  document: () => state.doc, project: () => projectGeneration, message: setStatus, layout: () => queueMicrotask(updatePane),
  fields: askVisualFields, link: askLink, picture: askPicture, shortcut: handleShortcut, focused: () => { lastPane = 'page'; palette.close(false); },
  markSource: (range) => editor.markSource(range), zoom: (pane, dir) => zoomStep(pane, dir),
  services, followLink: (href) => followLink(href),
});
const palette = createPalette(els, (value) => visual.applyColor(value));
const pageView = createPageView(els.viewFrame, services, (href) => followLink(href));

// ---------------------------------------------------------------- small helpers

const pageChanged = () => !!state.doc && editor.raw !== state.doc.committed;
// Changes since the last ZIP that was created (also the text not yet taken into the project, and a page title
// typed but not yet confirmed).
const unexported = () => !!state.store && (pageChanged() || visual.pending || state.store.unexported);

function setStatus(text, warn) {
  els.status.textContent = text || '';
  els.status.classList.toggle('warn', !!warn);
}

function paragraph(text, cls) {
  const p = document.createElement('p');
  p.textContent = text;
  if (cls) p.className = cls;
  return p;
}

// ---------------------------------------------------------------- dialogs (as in Markup Ninja: questions take turns)

const questions = [];
let questionOpen = false;

// `buttons`: [{ label, value, primary, action }]; `action` runs inside the click itself (a download or a file dialog
// needs the pupil's own click in some browsers), before the dialog closes.
function ask(title, body, buttons, onOpen, cls) {
  return new Promise((resolve) => {
    questions.push({ title, body, buttons, onOpen, cls, resolve });
    if (!questionOpen) showNextQuestion();
  });
}

function showNextQuestion() {
  const q = questions.shift();
  if (!q) { questionOpen = false; state.modal = 0; return; }
  questionOpen = true;
  state.modal = 1;
  const d = els.dlg;
  d.className = q.cls || '';
  els.dlgTitle.textContent = q.title;
  els.dlgBody.replaceChildren(...(typeof q.body === 'string' ? [paragraph(q.body)] : [].concat(q.body)));
  els.dlgButtons.replaceChildren(...q.buttons.map((b) => {
    const btn = document.createElement('button');
    btn.type = 'submit';
    btn.value = b.value;
    btn.textContent = b.label;
    if (b.primary) btn.className = 'primary';
    if (b.action) btn.addEventListener('click', (e) => { if (b.action() === false) e.preventDefault(); });
    return btn;
  }));
  d.returnValue = 'cancel';
  d.addEventListener('close', () => {
    q.resolve(d.returnValue || 'cancel');
    setTimeout(showNextQuestion, 0);
  }, { once: true });
  d.showModal();
  if (q.onOpen) q.onOpen(d);
  else { const p = d.querySelector('button.primary') || d.querySelector('button'); if (p) p.focus(); }
}

const tell = (title, text) => ask(title, text, [{ label: 'OK', value: 'ok', primary: true }]);

// A file chosen through a button inside a dialog: the button is a <label> of a file field, so the browser opens its
// file dialog from the tap itself (Safari on the iPad needs that). Resolves with the File or null.
async function chooseFile({ title, text, accept, button, extra = [] }) {
  let chosen = null;
  const input = Object.assign(document.createElement('input'), { type: 'file', accept, id: 'chooseFile' });
  input.className = 'visuallyHidden';
  const label = Object.assign(document.createElement('label'), { htmlFor: 'chooseFile', textContent: button, className: 'fileButton primary' });
  input.addEventListener('change', () => {
    if (!input.files || !input.files[0]) return;
    chosen = input.files[0];
    els.dlg.close('file');
  });
  const answer = await ask(title, [...[].concat(text).map((t) => (typeof t === 'string' ? paragraph(t) : t)), input, label],
    [...extra, { label: 'Abbrechen', value: 'cancel' }], () => label.focus());
  return answer === 'file' ? chosen : answer === 'cancel' ? null : answer;
}

async function askVisualFields(title, fields) {
  const wrapper = document.createElement('div');
  const inputs = fields.map(({ label, value, check }) => {
    const field = document.createElement('label');
    const input = document.createElement('input');
    if (check) { input.type = 'checkbox'; field.className = 'check'; field.append(input, label); }
    else { input.type = 'text'; input.maxLength = 2048; input.value = value; field.append(label, input); }
    wrapper.append(field);
    return input;
  });
  const result = await ask(title, wrapper, [{ label: 'Einfügen', value: 'insert', primary: true }, { label: 'Abbrechen', value: 'cancel' }], () => inputs[0].select());
  return result === 'insert' ? inputs.map((input) => (input.type === 'checkbox' ? input.checked : input.value)) : null;
}

// The link dialog of the page side. "Ziel aus dem Projekt" lists the pages and pictures of the project and writes
// the address relative to this page into the field; the pupil can still type any address. Returns
// { href, newTab, mail } or null.
async function askLink({ edit = false, href = '', newTab = false, mail = false } = {}) {
  const address = Object.assign(document.createElement('input'), { type: 'text', id: 'linkAddress', maxLength: 2048, value: href, autocomplete: 'off', spellcheck: false });
  address.autocapitalize = 'off';
  const label = Object.assign(document.createElement('label'), { htmlFor: 'linkAddress', textContent: 'Adresse' });
  const pick = Object.assign(document.createElement('select'), { id: 'linkTarget' });
  pick.append(new Option('Ziel aus deinem Projekt wählen …', ''));
  const doc = state.doc;
  for (const f of state.store ? state.store.list().filter((x) => x.kind !== 'style').sort((a, b) => a.path.localeCompare(b.path, 'de')) : []) {
    pick.append(new Option((f.kind === 'picture' ? '🖼 ' : '📄 ') + f.path, f.path));
  }
  const pickLabel = Object.assign(document.createElement('label'), { htmlFor: 'linkTarget', textContent: 'Ziel aus deinem Projekt' });
  pick.addEventListener('change', () => { if (pick.value && doc) address.value = relativeAddress(doc.path, pick.value); });
  const box = (text, value) => {
    const field = document.createElement('label');
    const input = Object.assign(document.createElement('input'), { type: 'checkbox', checked: value });
    field.className = 'check';
    field.append(input, text);
    return [field, input];
  };
  const [tabField, tabBox] = box('In neuem Fenster öffnen', newTab);
  const [mailField, mailBox] = box('Das ist eine E-Mail-Adresse', mail);
  mailBox.addEventListener('change', () => { pick.disabled = mailBox.checked; });
  const answer = await ask(edit ? 'Link bearbeiten' : 'Link einfügen', [label, address, pickLabel, pick, paragraph('Links ins Internet beginnen mit https://', 'note'), tabField, mailField],
    [{ label: edit ? 'Übernehmen' : 'Einfügen', value: 'insert', primary: true }, { label: 'Abbrechen', value: 'cancel' }], () => address.select());
  return answer === 'insert' ? { href: address.value, newTab: tabBox.checked, mail: mailBox.checked } : null;
}

function showHelp() {
  palette.close(false);
  ask('Hilfe', helpBody(VERSION, scorm.available), [{ label: 'Schließen', value: 'ok', primary: true }], (d) => d.querySelector('button.primary').focus(), 'help');
}
function showTask() {
  ask('Arbeitsauftrag', taskBody(), [{ label: 'Los geht’s', value: 'ok', primary: true }], undefined, 'help');
}

// ---------------------------------------------------------------- the working project

// A page-side edit still open (a title typed, a composition) is applied, then the text of the open page is taken
// into the project. False (and the pupil is told) if the open edit cannot be applied; nothing is decided then.
function settle() {
  if (!visual.flush()) {
    tell('Der neue Titel ist noch nicht übernommen',
      'Bei dieser Seite kann der Editor den Titel aus dem Titelfeld nicht übernehmen. Ändere ihn links im HTML-Code im Tag <title>, oder drücke im Titelfeld Esc, um ihn zurückzusetzen. Versuche es dann noch einmal.');
    return false;
  }
  return commitPage();
}

function commitPage() {
  if (!state.doc || !state.store || state.finished) return true;
  const raw = editor.raw;
  if (raw === state.doc.committed) return true;
  try {
    state.store.setPage(state.doc.path, raw);
  } catch (e) {
    tell('Änderung zu groß', (e.message || '') + ' Nimm etwas heraus, dann geht es weiter.');
    return false;
  }
  state.doc.committed = raw;
  return true;
}

// Asks before the working project is replaced while it holds changes that were not downloaded. Resolves with true to
// go on, false to stop.
async function confirmLeaveProject(what) {
  if (!settle()) return false;
  // After "herunterladen" in these questions the project is not replaced at once: the pupil checks the download
  // first and then chooses again (and is asked whether the file was saved).
  // (no return value: `false` would keep the question open)
  const downloadAgain = () => { if (exportProject()) setStatus('Prüfe, ob die ZIP-Datei in deinen Downloads angekommen ist. Dann wähle noch einmal „Projekt öffnen …“.'); };
  if (!unexported()) {
    if (!state.unconfirmedDownload) return true;
    const choice = await ask('Ist deine ZIP-Datei gespeichert?', [
      paragraph('Du hast dein Projekt als „' + state.unconfirmedDownload + '“ heruntergeladen. Der Browser meldet nicht, ob die Datei wirklich gespeichert wurde. Schau in deinen Downloads nach, bevor ' + what + '. Ohne diese Datei ist deine Arbeit weg.'),
    ], [
      { label: 'Noch einmal herunterladen', value: 'export', primary: true, action: downloadAgain },
      { label: 'Ja, sie ist gespeichert', value: 'saved' },
      { label: 'Abbrechen', value: 'cancel' },
    ]);
    if (choice !== 'saved') return false;
    state.unconfirmedDownload = '';
    return true;
  }
  const choice = await ask('Dein Projekt ist noch nicht heruntergeladen', [
    paragraph('Deine Änderungen sind nur in diesem geöffneten Projekt. Lade es als ZIP herunter, bevor ' + what + '.'),
  ], [
    { label: 'Projekt herunterladen', value: 'export', primary: true, action: downloadAgain },
    { label: 'Ohne Herunterladen weiter', value: 'discard' },
    { label: 'Abbrechen', value: 'cancel' },
  ]);
  return choice === 'discard';
}

// Replaces the working project. `files` passed the checks of project-zip.js.
function loadProject(name, files, message) {
  let store;
  try { store = createProjectStore(name, files); } catch (e) { tell('Projekt nicht geöffnet', e.message + ' Dein bisheriges Projekt ist unverändert.'); return false; }
  const old = state.store;
  projectGeneration++;
  state.store = store;
  state.unconfirmedDownload = '';
  state.doc = null;
  state.opening = 0;
  state.picture = null;
  state.missing = [];
  state.problems = [];
  state.fragment = null;
  services.missing.clear();
  editor.clear();
  pageView.reset();
  visual.refresh();
  if (old) old.dispose();
  renderFiles();
  renderNotes();
  updateChrome();
  requestOpen('index.html', '', message);
  return true;
}

function loadSample() {
  const bin = atob(SAMPLE_PROJECT), bytes = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
  const r = readProjectZip(bytes);
  if (!r.ok) { tell('Übungsprojekt fehlt', r.message); return; }
  loadProject(SAMPLE_NAME, r.files, 'Übungsprojekt „' + SAMPLE_NAME + '“ geöffnet.');
}

async function importZip(file) {
  if (!file) return;
  if (file.size > LIMITS.zipBytes) { tell('Projekt nicht geöffnet', 'Die ZIP-Datei ist größer als 20 MB. Dein bisheriges Projekt ist unverändert.'); return; }
  const generation = projectGeneration;
  state.importing = true;
  editor.setLocked(true);
  visual.refresh();
  setStatus('Projekt wird geöffnet …');
  let bytes;
  try { bytes = new Uint8Array(await file.arrayBuffer()); } catch { bytes = null; }
  state.importing = false;
  editor.setLocked(!state.doc || state.finished);
  visual.refresh();
  if (generation !== projectGeneration) return;
  const r = bytes ? readProjectZip(bytes) : { ok: false, message: 'Die Datei konnte nicht gelesen werden.' };
  if (!r.ok) {
    setStatus('Projekt nicht geöffnet.', true);
    tell('Projekt nicht geöffnet', r.message + ' Dein bisheriges Projekt ist unverändert.');
    return;
  }
  const name = file.name.replace(/\.zip$/i, '') || 'projekt';
  loadProject(name, r.files, 'Projekt geöffnet: ' + file.name + (r.root ? ' (Ordner „' + r.root + '“ in der ZIP-Datei)' : ''));
}

async function openProject() {
  if (state.finished) return;
  if (!(await confirmLeaveProject('du ein anderes Projekt öffnest'))) return;
  const answer = await chooseFile({
    title: 'Projekt öffnen', accept: ZIP_ACCEPT, button: 'ZIP-Datei auswählen …',
    text: ['Wähle die ZIP-Datei, die du mit „Projekt herunterladen“ gespeichert hast.', paragraph('Auf dem iPad findest du sie in „Dateien“ unter „Downloads“.', 'note')],
    extra: [{ label: 'Übungsprojekt neu beginnen', value: 'sample' }],
  });
  if (answer === 'sample') loadSample();
  else if (answer) importZip(answer);
}

// Creates the ZIP of the whole project and hands it to the browser as a download. Must run inside the pupil's click.
// Returns true when the ZIP was created and handed over.
function exportProject() {
  if (!state.store) return false;
  if (!settle()) return false;
  const revision = state.store.revision;
  let bytes, check;
  try { ({ bytes, ...check } = exportProjectZip(state.store.exportEntries())); } catch (e) {
    setStatus('ZIP-Datei nicht erstellt.', true);
    tell('Herunterladen hat nicht geklappt', 'Die ZIP-Datei konnte nicht erstellt werden. Dein Projekt ist noch hier im Editor.');
    return false;
  }
  const name = downloadName(state.store.name);
  const r = download(bytes, name, 'application/zip');
  if (!r.ok) {
    setStatus('ZIP-Datei nicht erstellt.', true);
    tell('Herunterladen hat nicht geklappt', 'Der Browser hat den Download nicht angenommen. Dein Projekt ist noch hier im Editor. Versuche es noch einmal.');
    return false;
  }
  if (!check.ok) {
    // the download is kept (nothing is lost), but it is not counted as saved: it could not be opened again
    setStatus('ZIP-Datei heruntergeladen, aber sie lässt sich so nicht wieder öffnen.', true);
    tell('Projekt zu groß zum Wiederöffnen', 'Die ZIP-Datei ist heruntergeladen, aber Markup Ninja könnte sie nicht wieder öffnen: ' + check.message + ' Mach dein Projekt kleiner (zum Beispiel kleinere Bilder) und lade es dann noch einmal herunter.');
    updateChrome();
    return false;
  }
  state.store.markExported(revision);
  state.unconfirmedDownload = name;
  setStatus('ZIP-Datei „' + name + '“ zum Herunterladen erstellt. Prüfe, ob sie in deinen Downloads angekommen ist.');
  updateChrome();
  return true;
}

// ---------------------------------------------------------------- chrome

function updateChrome() {
  const doc = state.doc, store = state.store, done = state.finished;
  els.docName.textContent = doc ? doc.path : '';
  const changes = unexported();
  els.docState.textContent = !store ? '' : changes ? 'nicht heruntergeladen' : store.exportedRevision ? 'heruntergeladen' : 'unverändert';
  els.docState.title = changes ? SAVE_NOTE : '';
  els.docState.classList.toggle('dirty', changes);
  document.title = (doc ? (changes ? '● ' : '') + doc.name + ' – ' : '') + 'Markup Ninja';
  els.bNew.disabled = !store || done;
  els.bProject.disabled = done;
  els.bExport.disabled = !store;
  els.bUndo.disabled = !doc || done || !editor.canUndo();
  els.bRedo.disabled = !doc || done || !editor.canRedo();
  els.bFind.disabled = !doc;
  els.bPrint.disabled = !doc;
  els.bPicture.disabled = !doc || done || editor.locked;
  els.bView.disabled = !doc;
  els.bView.setAttribute('aria-pressed', String(state.viewMode));
  els.bView.querySelector('span').textContent = state.viewMode ? 'Bearbeiten' : 'Ansehen';
  els.bView.title = state.viewMode ? 'Zurück zum Bearbeiten der Seite' : 'Deine Seite ansehen und Links ausprobieren';
  els.welcome.hidden = !!doc;
  els.finishedBanner.hidden = !done;
  for (const li of els.files.querySelectorAll('li.page')) li.classList.toggle('current', !!doc && li.dataset.path === doc.path);
  updateLms();
}

function updateLms() {
  const s = scorm.state;
  els.bFinish.hidden = !scorm.available || s === 'failed';
  els.bFinish.disabled = s !== 'ready' || state.finished;
  els.lmsState.textContent = s === 'none' ? 'Ohne Verbindung zur Lernplattform'
    : s === 'failed' ? 'Lernplattform: keine Verbindung'
    : state.finished ? 'Abschluss gemeldet'
    : s === 'finished' ? 'Lernplattform: Sitzung beendet'
    : scorm.status === 'completed' || scorm.status === 'passed' ? 'Lernplattform: schon abgeschlossen'
    : 'Lernplattform verbunden';
  els.lmsState.classList.toggle('warn', s === 'failed');
  // on narrow screens only a working connection may be left unsaid; "without" and "no connection" stay visible
  els.lmsState.classList.toggle('quiet', s !== 'none' && s !== 'failed');
}

// Which page frame is shown: the editable projection, or the read-only page view ("Ansehen", or a page the
// projection cannot show).
function updatePane() {
  const doc = state.doc;
  const viewing = !!doc && !state.opening && (state.viewMode || !visual.shown);
  els.pvSlot.classList.toggle('viewing', viewing);
  els.viewFrame.hidden = !viewing;
  els.visualTools.inert = state.viewMode || state.finished;
  if (viewing) {
    state.viewNote = pageView.render(editor.text, doc.path);
    if (state.viewNote) setStatus(state.viewNote, true);
    if (!state.viewMode) els.visualHint.textContent = 'Nur ansehen. Bearbeite den HTML-Code links.';
    else els.visualHint.textContent = 'Tippe auf Links, um sie auszuprobieren.';
  }
}

// layout: code only, both, page only (narrow screens, for example an iPad held upright)
function setPaneMode(mode) {
  els.work.classList.toggle('mode-code', mode === 'code');
  els.work.classList.toggle('mode-page', mode === 'page');
  for (const b of els.paneMode.querySelectorAll('button')) b.setAttribute('aria-pressed', String(b.dataset.mode === mode));
}
els.paneMode.addEventListener('click', (e) => { const b = e.target.closest('button[data-mode]'); if (b) setPaneMode(b.dataset.mode); });

els.split.addEventListener('pointerdown', (e) => {
  e.preventDefault();
  els.split.setPointerCapture(e.pointerId);
  els.work.classList.add('dragging');
  const left = els.srcBox.closest('section').getBoundingClientRect().left;
  const work = els.work.getBoundingClientRect();
  const most = Math.max(200, work.right - left - 8 - 200);
  const move = (ev) => {
    const px = Math.min(most, Math.max(200, ev.clientX - left - 4));
    els.work.style.setProperty('--left', (px / work.width) * 100 + '%');
  };
  const stop = () => {
    els.split.removeEventListener('pointermove', move);
    els.split.removeEventListener('pointerup', stop);
    els.split.removeEventListener('pointercancel', stop);
    els.work.classList.remove('dragging');
  };
  els.split.addEventListener('pointermove', move);
  els.split.addEventListener('pointerup', stop);
  els.split.addEventListener('pointercancel', stop);
});

els.bFold.addEventListener('click', () => {
  const folded = els.work.classList.toggle('folded');
  els.bFold.textContent = folded ? '»' : '«';
  els.bFold.title = folded ? 'Liste ausklappen' : 'Liste einklappen';
  els.bFold.setAttribute('aria-expanded', String(!folded));
});

// ---------------------------------------------------------------- project list

function renderFiles() {
  els.files.replaceChildren();
  const store = state.store;
  els.projectName.textContent = store ? store.name : 'Kein Projekt';
  if (!store) return;
  const files = store.list().sort((a, b) => {
    const sa = segmentsOf(a.path), sb = segmentsOf(b.path);
    for (let i = 0; i < Math.min(sa.length, sb.length); i++) {
      const lastA = i === sa.length - 1, lastB = i === sb.length - 1;
      if (lastA !== lastB) return lastA ? -1 : 1;
      const c = sa[i].localeCompare(sb[i], 'de', { sensitivity: 'base' });
      if (c) return c;
    }
    return sa.length - sb.length;
  });
  const shownFolders = new Set();
  const ICON = { page: '📄', style: '🎨', picture: '🖼' };
  const TITLE = { page: 'Seite öffnen', style: 'CSS-Datei ansehen (nur lesen)', picture: 'Bild ansehen' };
  for (const f of files) {
    const segs = segmentsOf(f.path);
    for (let i = 0; i < segs.length - 1; i++) {
      const folder = segs.slice(0, i + 1).join('/');
      if (shownFolders.has(folder)) continue;
      shownFolders.add(folder);
      const li = document.createElement('li');
      li.className = 'folder';
      li.style.setProperty('--depth', i);
      li.textContent = '📁 ' + segs[i];
      els.files.appendChild(li);
    }
    const li = document.createElement('li');
    li.className = 'file ' + f.kind;
    li.style.setProperty('--depth', segs.length - 1);
    li.dataset.path = f.path;
    li.title = f.path + ' – ' + TITLE[f.kind];
    const icon = document.createElement('span');
    icon.className = 'kind';
    icon.textContent = ICON[f.kind] || '';
    li.append(icon, segs[segs.length - 1]);
    if (f.kind === 'style') { const ro = document.createElement('small'); ro.textContent = ' nur lesen'; ro.className = 'readOnly'; li.append(ro); }
    li.tabIndex = 0;
    li.setAttribute('role', 'button');
    const open = () => {
      if (f.kind === 'page') { if (!state.doc || state.doc.path !== f.path) openPage(f.path); }
      else if (f.kind === 'style') showStyle(f.path);
      else showPicture(f.path);
    };
    li.addEventListener('click', open);
    li.addEventListener('keydown', (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); open(); } });
    els.files.appendChild(li);
  }
  updateChrome();
}

function showStyle(path) {
  const text = state.store.styleText(path);
  const pre = document.createElement('pre');
  pre.className = 'cssView';
  pre.textContent = text ?? '';
  ask(path + ' (nur lesen)', [paragraph('Diese CSS-Datei gehört zu deinem Projekt. Hier kannst du sie nur ansehen. Du übst HTML.', 'note'), pre],
    [{ label: 'Schließen', value: 'ok', primary: true }], undefined, 'help');
}

function showPicture(path) {
  const img = document.createElement('img');
  img.className = 'pictureView';
  img.alt = path;
  img.src = state.store.url(path);
  ask(path, [img], [{ label: 'Schließen', value: 'ok', primary: true }], undefined, 'help');
}

// ---------------------------------------------------------------- text, page view, notes

function onTextChanged() {
  clearTimeout(state.previewTimer);
  state.previewTimer = setTimeout(updatePreview, PREVIEW_DELAY);
  visual.schedule();
  updateChrome();
}

function updatePreview() {
  clearTimeout(state.previewTimer);
  if (!state.doc) return;
  const text = editor.text, page = state.doc.path;
  state.problems = addressProblems(text, segmentsOf(page));
  state.missing = addressNotes(text, page, state.store);
  renderNotes();
  updatePane();
}

const NOTE_TEXT = {
  ...PROBLEM_TEXT,
  internet: 'kommt aus dem Internet. Der Editor lädt nichts aus dem Internet. Lade die Datei herunter (denk an das Urheberrecht), füge sie deinem Projekt hinzu und schreibe ihren Namen.',
  outside: 'führt mit „../“ aus deinem Projekt hinaus.',
  root: 'beginnt mit „/“. Lass das „/“ am Anfang weg und schreibe den Weg von deiner Seite aus.',
  disk: 'ist ein Pfad auf einem Computer. Schreibe die Adresse relativ zu deiner Seite, zum Beispiel bilder/mond.png.',
};

function noteText(m) {
  if (m.reason === 'case') return 'gibt es so nicht. Im Projekt heißt die Datei „' + m.actual + '“. Im Internet zählt Groß- und Kleinschreibung.';
  if (m.reason === 'kind') return 'ist kein Bild.';
  if (m.reason === 'css') return 'lädt Dateien über CSS (url(), @import). Das zeigt der Editor in dieser Version nicht an.';
  return (m.link ? 'führt zu „' : 'sucht „') + m.target + '“. Diese Datei gibt es in deinem Projekt nicht. Prüfe den Namen und den Ordner – auch die Endung (.html, .png, .jpg).';
}

function renderNotes() {
  const items = [];
  for (const p of state.problems) items.push({ address: p.address, text: NOTE_TEXT[p.kind], line: p.line });
  for (const m of state.missing) {
    if (state.problems.some((p) => p.address === m.address)) continue;
    items.push({ address: m.address, text: noteText(m), line: m.line });
  }
  els.notes.hidden = !items.length;
  if (!items.length) { els.noteList.replaceChildren(); return; }
  els.bNotes.textContent = (state.notesOpen ? '▾ ' : '▸ ') + (items.length === 1 ? '1 Hinweis zu einer Adresse' : items.length + ' Hinweise zu Adressen');
  els.bNotes.setAttribute('aria-expanded', String(state.notesOpen));
  els.noteList.hidden = !state.notesOpen;
  els.noteList.replaceChildren(...items.map((it) => {
    const li = document.createElement('li');
    const code = document.createElement('code');
    code.textContent = it.address;
    li.append(code, ' ' + it.text);
    if (it.line) {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = 'line';
      b.textContent = 'Zeile ' + it.line;
      b.addEventListener('click', () => editor.gotoLine(it.line));
      li.append(' (', b, ')');
    }
    return li;
  }));
}
els.bNotes.addEventListener('click', () => { state.notesOpen = !state.notesOpen; renderNotes(); });

// ---------------------------------------------------------------- opening a page of the project

// Opens a page of the working project. The text of the page open now is taken into the project first. Only the
// answer to the latest request is taken, and the code field is locked until it comes.
function openPage(path, fragment = '') {
  if (state.finished) return;
  if (!settle()) return;
  requestOpen(path, fragment);
}

// `message`: the status line shown once the page is open (instead of "Geöffnet: …").
function requestOpen(path, fragment = '', message = '') {
  const op = ++state.opId, generation = projectGeneration;
  state.opening = op;
  state.openMessage = message ? { op, message } : null;
  state.fragment = fragment ? { op, fragment } : null;
  editor.setLocked(true);
  visual.refresh();
  Promise.resolve().then(() => {
    if (op !== state.opening || generation !== projectGeneration) return;
    const page = state.store && state.store.page(path);
    openingDone();
    if (!page) { tell('Seite nicht gefunden', '„' + path + '“ gibt es in deinem Projekt nicht.'); updateChrome(); return; }
    opened(op, page);
  });
}

function openingDone() {
  state.opening = 0;
  editor.setLocked(!state.doc || state.finished);
  visual.refresh();
}

function opened(op, page) {
  const raw = page.raw, text = lfOf(raw);
  const crlf = (raw.match(/\r\n/g) || []).length, lf = (raw.match(/\n/g) || []).length - crlf;
  const breaks = createBreaks(text, breaksOfRaw(raw), crlf > 0 && crlf >= lf ? '\r\n' : '\n');
  state.doc = { path: page.path, name: baseName(page.path), committed: raw };
  state.picture = null;
  state.missing = [];
  state.problems = [];
  editor.load(text, breaks);
  editor.setLocked(state.finished);
  const m = state.openMessage;
  state.openMessage = null;
  setStatus(m && m.op === op ? m.message : 'Geöffnet: ' + page.path);
  updatePreview();
  visual.refresh();
  updateChrome();
  updatePane();
  const f = state.fragment;
  state.fragment = null;
  if (f && f.op === op) requestAnimationFrame(() => showFragment(f.fragment));
  if (!state.viewMode) editor.focus();
}

// ---------------------------------------------------------------- links in the page

function shownDocument() {
  return state.viewMode || !visual.shown ? pageView.document : els.visualFrame.contentDocument;
}

function showFragment(fragment) {
  const target = fragmentTarget(shownDocument(), fragment);
  if (!target) { setStatus('Die Stelle „#' + fragment + '“ gibt es auf dieser Seite nicht. Prüfe id="' + fragment + '".', true); return false; }
  target.scrollIntoView({ block: 'start' });
  setStatus('Stelle „#' + fragment + '“ angezeigt.');
  return true;
}

// A link clicked in the page view (or with Ctrl/Cmd in the edit view). Links inside the project open their page in
// the editor; pictures open in a view of their own; links to the internet open only after a question, never in the
// page pane. A target that is not there is named with its full path; nothing is corrected.
async function followLink(href) {
  if (!state.doc) return;
  const r = resolveAddress(href, state.doc.path);
  if (r.type === 'empty') return;
  if (r.type === 'fragment') { showFragment(r.fragment); return; }
  if (r.type === 'mail') { setStatus('E-Mail-Links öffnet der Editor nicht. Im Browser würde ein E-Mail-Programm starten.'); return; }
  if (r.type === 'problem') { setStatus('„' + href + '“ ' + NOTE_TEXT[r.kind], true); return; }
  if (r.type === 'external') { askExternal(r.url); return; }
  if (r.type !== 'file') { setStatus('„' + href + '“ ist keine Adresse, die der Editor öffnen kann.', true); return; }
  const hit = state.store.lookup(r.path);
  if (!hit || hit.case) {
    setStatus('Der Link führt zu „' + r.path + '“. ' + (hit && hit.case ? 'So heißt keine Datei; im Projekt gibt es „' + hit.case + '“ (Groß- und Kleinschreibung zählt).' : 'Diese Datei gibt es in deinem Projekt nicht.'), true);
    return;
  }
  if (hit.kind === 'picture') { showPicture(r.path); return; }
  if (hit.kind === 'style') { showStyle(r.path); return; }
  if (r.path === state.doc.path) { if (r.fragment) showFragment(r.fragment); return; }
  const target = state.store.page(r.path);
  if (r.fragment && target && !hasFragment(target.raw, r.fragment)) {
    setStatus('Die Seite „' + r.path + '“ hat keine Stelle „#' + r.fragment + '“. Sie wird von oben gezeigt.', true);
  }
  openPage(r.path, r.fragment);
}

function askExternal(url) {
  const field = Object.assign(document.createElement('input'), { type: 'text', value: url, readOnly: true, id: 'externalUrl' });
  const link = Object.assign(document.createElement('a'), { href: url, target: '_blank', rel: 'noopener noreferrer', textContent: 'Seite in neuem Tab öffnen', className: 'fileButton primary' });
  ask('Link ins Internet', [
    paragraph('Dieser Link führt aus deinem Projekt hinaus ins Internet. Der Editor zeigt ihn nicht in deiner Seite.'),
    field, link,
    paragraph('Wenn sich kein Tab öffnet, kopiere die Adresse und öffne sie selbst im Browser.', 'note'),
  ], [{ label: 'Schließen', value: 'ok', primary: false }], () => field.select());
}

// ---------------------------------------------------------------- new page, pictures

const NAME_RE = /^[A-Za-z0-9äöüÄÖÜß_-][A-Za-z0-9äöüÄÖÜß_.-]*$/;

async function newPage() {
  if (!state.store || state.finished) return;
  const nameIn = Object.assign(document.createElement('input'), { type: 'text', id: 'npName', value: 'neue-seite', autocomplete: 'off', spellcheck: false });
  nameIn.autocapitalize = 'off';
  const folderIn = Object.assign(document.createElement('select'), { id: 'npFolder' });
  for (const f of state.store.folders()) folderIn.append(new Option(f ? f + '/' : '(Projekt selbst)', f));
  if (state.doc) folderIn.value = state.store.folderOf(state.doc.path);
  const err = paragraph('', 'err');
  const labelName = Object.assign(document.createElement('label'), { htmlFor: 'npName', textContent: 'Name der Datei' });
  const labelFolder = Object.assign(document.createElement('label'), { htmlFor: 'npFolder', textContent: 'Ordner' });
  for (;;) {
    const choice = await ask('Neue Seite', [labelName, nameIn, labelFolder, folderIn, paragraph('Ohne Leerzeichen, zum Beispiel tiere.html oder meine-katze.html.', 'hint'), err],
      [{ label: 'Anlegen', value: 'ok', primary: true }, { label: 'Abbrechen', value: 'cancel' }], () => { nameIn.focus(); nameIn.select(); });
    if (choice !== 'ok') return;
    let name = nameIn.value.trim();
    if (!/\.html?$/i.test(name)) name += '.html';
    if (!NAME_RE.test(name) || name.length > 80) { err.textContent = /\s/.test(name) ? 'Bitte keine Leerzeichen. Nimm „-“ oder „_“.' : 'Erlaubt sind Buchstaben, Ziffern, „-“, „_“ und „.“.'; continue; }
    const path = (folderIn.value ? folderIn.value + '/' : '') + name;
    if (state.store.lookup(path)) { err.textContent = 'Diese Datei gibt es schon.'; continue; }
    if (!settle()) return;
    const title = name.replace(/\.html?$/i, '').replace(/[-_]+/g, ' ');
    const sheet = state.store.list().find((f) => f.kind === 'style');
    const link = sheet ? '  <link rel="stylesheet" href="' + relativeAddress(path, sheet.path) + '">\n' : '';
    const skeleton = '<!DOCTYPE html>\n<html lang="de">\n<head>\n  <meta charset="utf-8">\n  <title>' + title + '</title>\n' + link + '</head>\n<body>\n  <h1>' + title + '</h1>\n  <p>Hier steht dein Text.</p>\n</body>\n</html>\n';
    try { state.store.addPage(path, skeleton); } catch (e) { err.textContent = e.message; continue; }
    renderFiles();
    requestOpen(path, '', 'Neue Seite angelegt: ' + path + '. Verlinke sie von einer anderen Seite aus.');
    return;
  }
}

function insertPicture(src, size) {
  const tag = pictureTag(src, size), alt = tag.indexOf('alt=""') + 5;
  const target = placeFor(editor.text, editor.selection, tag);
  if (!target || target.refused) { setStatus(target?.refused || NO_BODY, true); return; }
  editor.select([target.at, target.end]);
  editor.insert(target.text, [target.map(alt), target.map(alt)]);
  setStatus((target.fallback ? 'Bild am Ende deiner Seite eingefügt. ' : 'Bild eingefügt. ') + 'Schreibe bei alt="" in ein paar Wörtern, was auf dem Bild zu sehen ist.');
}

const PICTURE_FORMATS = 'PNG, JPEG, GIF und WebP';

async function askPictureSize(src) {
  const unit = Object.assign(document.createElement('select'), { id: 'psUnit' });
  unit.append(new Option('Pixel', 'px'), new Option('Prozent der Breite', '%'));
  const width = Object.assign(document.createElement('input'), { type: 'text', id: 'psWidth', inputMode: 'numeric', autocomplete: 'off', maxLength: 4 });
  const height = Object.assign(document.createElement('input'), { type: 'text', id: 'psHeight', inputMode: 'numeric', autocomplete: 'off', maxLength: 4 });
  const label = (forId, text) => Object.assign(document.createElement('label'), { htmlFor: forId, textContent: text });
  const err = paragraph('', 'err');
  unit.addEventListener('change', () => { height.disabled = unit.value === '%'; if (height.disabled) height.value = ''; });
  for (;;) {
    const choice = await ask('Bildgröße', [
      paragraph('Bild: ' + src),
      paragraph('Lass die Felder leer, dann behält das Bild seine eigene Größe.', 'note'),
      label('psUnit', 'Maß'), unit, label('psWidth', 'Breite'), width, label('psHeight', 'Höhe'), height,
      paragraph('Bei Prozent passt sich die Höhe von selbst an.', 'note'), err,
    ], [{ label: 'Einfügen', value: 'ok', primary: true }, { label: 'Abbrechen', value: 'cancel' }], () => width.focus());
    if (choice !== 'ok') return null;
    const w = width.value.trim(), h = height.value.trim();
    const num = (v, most) => (/^[0-9]{1,4}$/.test(v) && +v >= 1 && +v <= most ? +v : null);
    if (unit.value === '%') {
      if (!w) return {};
      const p = num(w, 100);
      if (p === null) { err.textContent = 'Gib bei Prozent eine Zahl von 1 bis 100 ein.'; continue; }
      return { percent: p };
    }
    const pw = w ? num(w, 4000) : 0, ph = h ? num(h, 4000) : 0;
    if (pw === null || ph === null) { err.textContent = 'Gib eine ganze Zahl von 1 bis 4000 ein (ohne „px“).'; continue; }
    return { ...(pw ? { width: pw } : {}), ...(ph ? { height: ph } : {}) };
  }
}

const pictureFor = (op) => !!state.picture && op === state.picture.op && state.picture.doc === state.doc;

// "Bild einfügen": the browser's file dialog; the picture goes into the folder bilder/ of the project and its address,
// relative to the page it was chosen for, is inserted there (in the code, or in the page). `options.size`: false skips
// the size step (a picture replaced by a double click keeps its size).
function askPicture(insert = insertPicture, options = {}) {
  if (!state.doc || editor.locked || state.finished) return;
  if (insert === insertPicture) {
    const probe = placeFor(editor.text, editor.selection, PROBE.image);
    if (!probe || probe.refused) { setStatus(probe?.refused || NO_BODY, true); return; }
  }
  const op = ++state.opId;
  state.picture = { op, doc: state.doc, insert, size: options.size !== false, at: editor.selection, revision: editor.revision };
  setStatus('Erlaubt sind Bilder im Format ' + PICTURE_FORMATS + ' bis 5 MB.');
  const chosen = pickFile(PICTURE_ACCEPT);
  if (chosen) { chosen.then((file) => pictureChosen(op, file)); return; }
  // no tap to open the dialog from (for example after a question): a button in a dialog opens it
  chooseFile({ title: 'Bild auswählen', accept: PICTURE_ACCEPT, button: 'Bild auswählen …', text: 'Wähle ein Bild (' + PICTURE_FORMATS + ').' })
    .then((file) => pictureChosen(op, typeof file === 'object' ? file : null));
}

async function pictureChosen(op, file) {
  if (!file) { if (pictureFor(op)) setStatus('Kein Bild eingefügt.'); return; }
  if (!pictureFor(op)) return;
  let bytes;
  try { bytes = new Uint8Array(await file.arrayBuffer()); } catch { bytes = null; }
  if (!pictureFor(op)) return;
  if (!bytes) { tell('Bild nicht eingefügt', 'Die Datei konnte nicht gelesen werden.'); return; }
  let added;
  try { added = state.store.addPicture(file.name, bytes); } catch (e) { tell('Bild nicht eingefügt', e.message); return; }
  renderFiles();
  const p = state.picture;
  const src = relativeAddress(p.doc.path, added.path);
  if (added.reused) setStatus('Das gleiche Bild ist schon in deinem Projekt: ' + added.path);
  else if (added.renamed) setStatus('Das Bild heißt in deinem Projekt „' + added.path + '“, weil es den Namen schon gab oder die Endung nicht passte.');
  const size = p.size ? await askPictureSize(src) : null;
  if (p.size && !size) { setStatus('Kein Bild eingefügt. Die Bilddatei ist schon in deinem Projekt: ' + added.path); return; }
  if (state.picture !== p || p.doc !== state.doc) return;
  if (p.insert === insertPicture) {
    if (editor.revision !== p.revision) {
      tell('Bild nicht eingefügt', 'Du hast inzwischen im HTML-Code weitergeschrieben. Damit nichts überschrieben wird, ist das Bild nicht eingefügt. Klicke an die Stelle, an die es soll, und wähle es noch einmal mit „Bild einfügen“. Die Bilddatei ist schon in deinem Projekt: ' + added.path);
      return;
    }
    editor.select(p.at);
  }
  p.insert(src, size);
}

// ---------------------------------------------------------------- find

function openFind() {
  if (!state.doc) return;
  els.findBar.hidden = false;
  els.findText.focus();
  els.findText.select();
}
function closeFind() { els.findBar.hidden = true; editor.markHits('', -1); editor.focus(); }
function findStep(dir) {
  const r = editor.find(els.findText.value, dir);
  els.findCount.textContent = !els.findText.value ? '' : r.count ? r.index + ' von ' + r.count : 'nicht gefunden';
}
els.findText.addEventListener('input', () => findStep(1));
els.findText.addEventListener('keydown', (e) => {
  if (e.key === 'Enter') { e.preventDefault(); findStep(e.shiftKey ? -1 : 1); }
  else if (e.key === 'Escape') { e.preventDefault(); closeFind(); }
});
els.bFindNext.addEventListener('click', () => findStep(1));
els.bFindPrev.addEventListener('click', () => findStep(-1));
els.bFindClose.addEventListener('click', closeFind);

// ---------------------------------------------------------------- completion in the learning platform

async function finishExercise() {
  if (scorm.state !== 'ready' || state.finished) return;
  if (!settle()) return;
  if (unexported()) {
    let exported = false;
    const choice = await ask('Erst dein Projekt herunterladen?', [
      paragraph('„Übung beenden“ meldet der Lernplattform nur, dass du fertig bist. Deine Dateien werden dabei nicht übertragen.'),
      paragraph(SAVE_NOTE),
    ], [
      { label: 'Projekt herunterladen', value: 'export', primary: true, action: () => { exported = exportProject(); } },
      { label: 'Ohne Herunterladen beenden', value: 'skip' },
      { label: 'Abbrechen', value: 'cancel' },
    ]);
    if (choice === 'cancel' || (choice === 'export' && !exported)) return;
  }
  const sure = await ask('Übung beenden?', [
    paragraph('Danach kannst du in dieser Sitzung nichts mehr ändern. Herunterladen geht weiter.'),
  ], [{ label: 'Übung beenden', value: 'finish', primary: true }, { label: 'Abbrechen', value: 'cancel' }]);
  if (sure !== 'finish' || scorm.state !== 'ready' || !settle()) return;
  const r = scorm.complete();
  if (r.ok) {
    state.finished = true;
    editor.setLocked(true);
    visual.disable();
    setStatus('Abschluss an die Lernplattform gemeldet. Deine Dateien hast du nur, wenn du die ZIP-Datei heruntergeladen hast.');
    updateChrome();
    updatePane();
    tell('Übung beendet', 'Die Lernplattform hat den Abschluss angenommen. Zum Weiterarbeiten öffne das Lernpaket neu und öffne deine ZIP-Datei.');
    return;
  }
  const detail = r.problem && r.problem.code ? ' (Fehler ' + r.problem.code + (r.problem.text ? ': ' + r.problem.text : '') + ')' : '';
  setStatus('Abschluss nicht gemeldet' + detail, true);
  updateChrome();
  tell('Abschluss nicht gemeldet', (r.reason === 'finish'
    ? 'Die Lernplattform hat das Beenden nicht bestätigt' + detail + '. Ob der Abschluss angekommen ist, ist nicht sicher.'
    : 'Die Lernplattform hat den Abschluss nicht angenommen' + detail + '. Du kannst es gleich noch einmal versuchen.')
    + ' Dein Projekt ist noch hier; „Projekt herunterladen“ geht weiter.');
}

// ---------------------------------------------------------------- buttons and keys

els.bTheme.addEventListener('pointerdown', (e) => e.preventDefault());
els.bTheme.addEventListener('click', () => {
  const dark = document.body.dataset.theme !== 'dark';
  document.body.dataset.theme = dark ? 'dark' : 'light';
  els.bTheme.setAttribute('aria-pressed', String(dark));
  els.ninjaLogo.src = dark ? 'assets/ninja-logo-dark.svg' : 'assets/ninja-logo.svg';
});
els.bProject.addEventListener('click', openProject);
els.bNew.addEventListener('click', newPage);
els.bExport.addEventListener('click', () => exportProject());
els.bFinish.addEventListener('click', finishExercise);
els.bTask.addEventListener('click', showTask);
els.bView.addEventListener('click', () => {
  if (!state.doc) return;
  if (!state.viewMode && !settle()) return;
  state.viewMode = !state.viewMode;
  if (state.viewMode) lastPane = 'code';
  if (state.viewMode && els.work.classList.contains('mode-code')) setPaneMode('page');
  visual.refresh();
  updateChrome();
  updatePane();
});
for (const [button, undo] of [[els.bUndo, true], [els.bRedo, false]]) {
  button.addEventListener('pointerdown', (e) => e.preventDefault());
  button.addEventListener('click', () => {
    if (lastPane === 'page' && visual.shown && !state.viewMode) { visual.history(undo); return; }
    if (undo) editor.undo(); else editor.redo();
    editor.focus();
  });
}
els.bFind.addEventListener('click', openFind);
addEventListener('focusin', (e) => { if (e.target === els.src) { lastPane = 'code'; editor.markSource(null); } });
els.bPickTable.addEventListener('pointerdown', (e) => e.preventDefault());
els.bPickTable.addEventListener('click', () => visual.pickTable());
els.bPicture.addEventListener('pointerdown', (e) => e.preventDefault());
els.bPicture.addEventListener('click', () => {
  if (lastPane === 'page' && visual.editing && !state.viewMode) visual.command('image');
  else askPicture();
});
els.bHelp.addEventListener('click', showHelp);
const cssString = (text) => '"' + text.replace(/[\\"]/g, '\\$&').replace(/[\u0000-\u001f\u007f]/g, ' ') + '"';
// The file name at the top of a printed page. Needs constructable style sheets (Safari 16.4 and newer); without them
// the print has no file name, and nothing else changes (a <style> element would be blocked by the page's policy).
const printPage = (() => {
  try {
    const sheet = new CSSStyleSheet();
    document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet];
    return sheet;
  } catch { return null; }
})();
const fillPrintCode = () => {
  els.printCode.textContent = state.doc ? editor.text : '';
  try { printPage?.replaceSync(state.doc ? '@page { @top-left { content: ' + cssString(state.doc.path) + '; } }' : ''); } catch { /* no file name */ }
};
function printSource() {
  if (!state.doc) return;
  fillPrintCode();
  window.print();
}
els.bPrint.addEventListener('click', printSource);
addEventListener('beforeprint', fillPrintCode);

const zoom = { code: ZOOM_DEFAULT, page: ZOOM_DEFAULT };
function setZoom(pane, percent) {
  const p = nearestZoom(percent);
  zoom[pane] = p;
  if (pane === 'code') editor.setZoom(p); else visual.setZoom(p);
  setStatus('Zoom ' + (pane === 'code' ? 'HTML-Code' : 'deine Seite') + ': ' + p + ' %' + (p === ZOOM_DEFAULT ? '' : ' (Strg+0: zurück auf 100 %)'));
}
const zoomStep = (pane, dir) => setZoom(pane, nextZoom(zoom[pane], dir));
const paneOf = (e) => (e.target?.ownerDocument && e.target.ownerDocument !== document ? 'page' : els.srcPane.contains(document.activeElement) ? 'code' : lastPane);
addEventListener('wheel', (e) => {
  if (!e.ctrlKey) return;
  e.preventDefault();
  const pane = els.srcPane.contains(e.target) ? 'code' : els.pvPane.contains(e.target) ? 'page' : null;
  if (pane && e.deltaY) zoomStep(pane, e.deltaY < 0 ? 1 : -1);
}, { passive: false });

function handleShortcut(e) {
  if (state.modal || e.isComposing) return false;
  const ctrl = e.ctrlKey || e.metaKey, key = e.key.toLowerCase();
  const zoomKey = ctrl && !e.altKey ? { '0': 0, '+': 1, '=': 1, '-': -1 }[e.key] : undefined;
  if (zoomKey !== undefined) { e.preventDefault(); zoomStep(paneOf(e), zoomKey); }
  else if (ctrl && !e.altKey && key === 's') { e.preventDefault(); exportProject(); }
  else if (ctrl && !e.altKey && key === 'f') { e.preventDefault(); openFind(); }
  else if (ctrl && !e.altKey && key === 'p') { e.preventDefault(); printSource(); }
  else if (e.key === 'F3') { e.preventDefault(); if (els.findBar.hidden) openFind(); else findStep(e.shiftKey ? -1 : 1); }
  else if (e.key === 'F1' && !ctrl && !e.altKey) { e.preventDefault(); showHelp(); }
  return e.defaultPrevented;
}
addEventListener('keydown', handleShortcut);

// Leaving the page: the browser asks if changes were not downloaded (where the browser allows a question at all; it
// is no guarantee). A page that is really left closes the learning platform's session as "suspend", without any
// completion; a page that only goes to the background (another app, another tab) keeps its session.
addEventListener('beforeunload', (e) => {
  if (!unexported() || state.finished) return;
  e.preventDefault();
  e.returnValue = '';
});
addEventListener('pagehide', (e) => { if (!e.persisted) scorm.leave(); });

// ---------------------------------------------------------------- start

els.version.textContent = VERSION;
els.versionBottom.textContent = 'Markup Ninja ' + VERSION + ' für den Browser';
if (matchMedia('(max-width: 900px)').matches) {
  setPaneMode('code');
  els.work.classList.add('folded');
  els.bFold.textContent = '»';
  els.bFold.setAttribute('aria-expanded', 'false');
} else setPaneMode('both');
editor.clear();
const started = scorm.start();
if (scorm.available && !started.ok) setStatus('Die Verbindung zur Lernplattform hat nicht geklappt. Du kannst trotzdem arbeiten und dein Projekt herunterladen.', true);
loadSample();
updateChrome();
showTask();
// The start check (js/boot.js) shows a problem on the page unless the program reports its start here.
document.documentElement.setAttribute('data-mn-started', '');
