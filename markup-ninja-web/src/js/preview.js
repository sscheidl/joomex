// The page pane's access to the project (markup-ninja-web): managed addresses for pictures and style sheets, the
// read-only page view with link navigation inside the project, and the notes about addresses that lead nowhere.
//
// The editable projection (editor/visual.js) and the read-only view both use renderView of editor/shared/project.js:
// only admitted elements and attributes, no scripts, event handlers, frames, forms or meta refresh. Both frames have
// sandbox="allow-same-origin" without scripts (dropped in WebKit, see frameListenersWork) and a content policy that
// forbids every script and allows pictures and styles from data: and blob: only, so nothing is fetched from the
// network or from the learning platform's own address.
import { analyze, renderView, HREF_HOLDER } from './editor/shared/project.js';
import { tokenize } from './editor/shared/tokenizer.js';
import { PROJECT_ORIGIN, resolveAddress } from './paths.js';
import { cssLoads } from './css-check.js';

// WebKit (Safari) does not run the interface's own event listeners on a document whose frame is sandboxed without
// scripts: typing in the page side would not reach the code, links in the view would do nothing. Where that is so,
// the frame loses its sandbox attribute and loads again (sandbox flags apply when a frame loads). No script of the
// pupil's page runs then either: the frame's own content policy says script-src 'none', and renderView admits no
// scripts, event handlers, frames, forms or meta refresh. Returns true if the listeners work, false if the frame
// is loading again (its load event comes once more).
export function frameListenersWork(frame) {
  const doc = frame.contentDocument;
  if (!doc || !frame.hasAttribute('sandbox')) return true;
  let heard = false;
  const probe = () => { heard = true; };
  doc.addEventListener('mn-probe', probe);
  doc.dispatchEvent(new Event('mn-probe'));
  doc.removeEventListener('mn-probe', probe);
  if (heard) return true;
  frame.removeAttribute('sandbox');
  frame.setAttribute('src', frame.getAttribute('src'));
  return false;
}

// Services for the edit frame and the page view. `store()` gives the current project store.
export function createServices(store) {
  const missing = new Set();
  return {
    projectOrigin: PROJECT_ORIGIN,
    frameUrl: () => new URL('edit-frame.html', document.baseURI).href,
    listenersWork: frameListenersWork,
    missing,
    // { url } for a file of the right kind, { missing: marker } for a project address without such a file, {} else.
    assetUrl(address, pagePath, kind) {
      const s = store();
      if (!s) return {};
      const r = resolveAddress(address, pagePath);
      if (r.type !== 'file') return {};
      const want = kind === 'style' ? 'style' : 'picture';
      if (s.kind(r.path) === want) return { url: s.url(r.path) };
      const marker = 'missing:' + r.path;
      missing.add(marker);
      return { missing: marker };
    },
  };
}

// Brings the <link data-project-sheet> elements of `doc` in line with the style sheets of the page (as visual.js does).
function syncSheets(doc, view, sheetUrl) {
  const want = [];
  for (const link of view.dom.head ? view.dom.head.querySelectorAll('link[rel~="stylesheet" i][href]') : []) {
    const url = sheetUrl(link.getAttribute('href'));
    if (url) want.push({ url, media: link.getAttribute('media') || '' });
  }
  const have = Array.from(doc.head.querySelectorAll('link[data-project-sheet]'));
  if (have.length === want.length && have.every((l, i) => l.href === want[i].url && l.media === want[i].media)) return;
  for (const l of have) l.remove();
  for (const { url, media } of want) {
    const l = doc.createElement('link');
    l.dataset.projectSheet = '';
    l.rel = 'stylesheet';
    l.href = url;
    l.media = media;
    doc.head.append(l);
  }
}

// The read-only page view: the page as it would look, with working links inside the project. `onLink(href)` gets
// the address as written in the code of a link that was clicked or tapped.
export function createPageView(frame, services, onLink) {
  let doc = null, info = new WeakMap(), base = null, last = null;
  const expected = () => new URL(frame.getAttribute('src'), document.baseURI).href;

  function wire() {
    if (!frame.contentDocument || frame.contentWindow.location.href !== expected() || doc === frame.contentDocument) return;
    if (!frameListenersWork(frame)) return;
    doc = frame.contentDocument;
    base = doc.createElement('base');
    doc.head.append(base);
    doc.addEventListener('click', (e) => {
      const link = e.target.closest && e.target.closest('a, area');
      e.preventDefault();
      if (link && link.hasAttribute(HREF_HOLDER)) onLink(link.getAttribute(HREF_HOLDER));
    });
    for (const type of ['submit', 'dragstart', 'drop', 'dragover', 'auxclick']) doc.addEventListener(type, (e) => e.preventDefault());
    doc.addEventListener('keydown', (e) => {
      if (e.key !== 'Enter') return;
      const link = e.target.closest && e.target.closest('a[' + HREF_HOLDER + ']');
      if (link) { e.preventDefault(); onLink(link.getAttribute(HREF_HOLDER)); }
    });
    if (last) render(last.text, last.path, true);
  }
  frame.addEventListener('load', wire);
  wire();

  // Returns '' or a short German note if the page cannot be shown at all.
  function render(text, path, force = false) {
    if (!force && last && last.text === text && last.path === path) return '';
    last = { text, path };
    if (!doc) return '';
    try {
      const view = analyze(text, tokenize(text));
      base.href = PROJECT_ORIGIN + '/' + path.split('/').map(encodeURIComponent).join('/');
      if (frame.dataset.path !== path) { info = new WeakMap(); doc.body.replaceChildren(); frame.dataset.path = path; }
      renderView(view, doc, info, { url: (a) => { const f = services.assetUrl(a, path, 'image'); return f.url || f.missing || ''; }, missing: services.missing });
      syncSheets(doc, view, (a) => services.assetUrl(a, path, 'style').url || '');
      doc.body.removeAttribute('contenteditable');
      doc.body.removeAttribute('tabindex');
      for (const el of doc.body.querySelectorAll('[contenteditable]')) el.removeAttribute('contenteditable');
      // links can be reached with the keyboard here (they have no href in the page view)
      for (const a of doc.body.querySelectorAll('a[' + HREF_HOLDER + ']')) a.tabIndex = 0;
      return '';
    } catch {
      doc.body.replaceChildren();
      return 'Die Seite kann gerade nicht angezeigt werden. Dein HTML-Code bleibt unverändert erhalten.';
    }
  }

  return {
    render,
    reset() { last = null; frame.dataset.path = ''; if (doc) doc.body.replaceChildren(); },
    get document() { return doc; },
  };
}

// The element a fragment names in `doc` (id, or the name of an <a>), or null.
export function fragmentTarget(doc, fragment) {
  if (!doc || !fragment) return null;
  const byId = doc.getElementById(fragment);
  if (byId) return byId;
  for (const a of doc.querySelectorAll('a[name]')) if (a.getAttribute('name') === fragment) return a;
  return null;
}

// Whether the page text has an element with this id or anchor name (for a link that goes to another page).
export function hasFragment(text, fragment) {
  const dom = new DOMParser().parseFromString(text, 'text/html');
  return !!fragmentTarget(dom, fragment);
}

const ENT = { amp: '&', quot: '"', apos: "'", lt: '<', gt: '>', nbsp: ' ' };
const decode = (v) => v.replace(/&(#\d+|#x[0-9a-f]+|[a-z]+);?/gi, (m, e) => {
  if (e[0] === '#') { const n = e[1] === 'x' || e[1] === 'X' ? parseInt(e.slice(2), 16) : parseInt(e.slice(1), 10); return n > 0 && n < 0x110000 ? String.fromCodePoint(n) : m; }
  return ENT[e.toLowerCase()] ?? m;
});

// Addresses of the page that name a project file that is not there (or only with other upper and lower case), and
// CSS in the page that would load something (not shown in version 1). Problems that checks.js finds by the address
// alone (internet, disk, root, backslash, outside) are not repeated. Returns [{ address, reason, target, actual, line }].
export function addressNotes(text, pagePath, store) {
  const out = [], seen = new Set();
  const starts = [0];
  for (let i = text.indexOf('\n'); i >= 0; i = text.indexOf('\n', i + 1)) starts.push(i + 1);
  const lineOf = (offset) => { let lo = 0, hi = starts.length - 1; while (lo < hi) { const mid = (lo + hi + 1) >> 1; if (starts[mid] <= offset) lo = mid; else hi = mid - 1; } return lo + 1; };
  const add = (item) => { const key = item.reason + '\u0000' + item.address; if (!seen.has(key)) { seen.add(key); out.push(item); } };
  const check = (address, what, offset) => {
    const r = resolveAddress(address, pagePath);
    if (r.type !== 'file') return;
    const hit = store.lookup(r.path);
    if (hit && hit.path) {
      if (what === 'picture' && hit.kind !== 'picture') add({ address, reason: 'kind', target: r.path, line: lineOf(offset) });
      return;
    }
    add({ address, reason: hit && hit.case ? 'case' : 'notFound', target: r.path, actual: hit && hit.case, line: lineOf(offset), link: what === 'link' });
  };
  let inStyle = false;
  for (const tok of tokenize(text)) {
    if (tok.type === 'text' && inStyle) { if (cssLoads(text.slice(tok.start, tok.end)).length) add({ address: '<style>', reason: 'css', line: lineOf(tok.start) }); continue; }
    if (tok.type === 'end' && tok.name === 'style') { inStyle = false; continue; }
    if (tok.type !== 'start') continue;
    if (tok.name === 'style') inStyle = true;
    const a = tok.attrs, attrs = {};
    for (let i = 0; i < a.length; i += 4) {
      const name = text.slice(a[i], a[i + 1]).toLowerCase();
      if (a[i + 2] < 0 || name in attrs) continue;
      let raw = text.slice(a[i + 2], a[i + 3]);
      if (raw[0] === '"' || raw[0] === "'") raw = raw.slice(1, -1);
      attrs[name] = { value: decode(raw), at: a[i + 2] };
    }
    if (attrs.style && cssLoads(attrs.style.value).length) add({ address: 'style="…"', reason: 'css', line: lineOf(attrs.style.at) });
    if (tok.name === 'img' && attrs.src) check(attrs.src.value, 'picture', attrs.src.at);
    else if (tok.name === 'link' && attrs.href && /(^|\s)stylesheet(\s|$)/i.test(attrs.rel ? attrs.rel.value : '')) check(attrs.href.value, 'style', attrs.href.at);
    else if ((tok.name === 'a' || tok.name === 'area') && attrs.href) check(attrs.href.value, 'link', attrs.href.at);
  }
  return out;
}
