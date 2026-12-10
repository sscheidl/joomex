import { FILE_HOLDER, HREF_HOLDER, analyze, decodeText, previewPosOf, renderView, srcElementRange, srcOffsetOf } from './shared/project.js';
import { BLOCKS, rescueHidden, serializeBody } from './shared/serialize.js';
import { tokenize } from './shared/tokenizer.js';
import { withTitle } from './shared/format.js';
import { patchAttrs } from './shared/util.js';
import { createPageClipboard } from './clipboard.js';
import { AT_BODY_END, NO_BODY, NO_PHRASING, PROBE, bodyBounds, bodyEndFor, fits, linkTag, pictureTag, tableMarkup } from './insertplace.js';
import {
  blockOf, caretState, changeLink, closestTag, dropEmptyLists, getRange, insertImage, insertLink, insertPlainText, insertTable,
  isEditableAt, linkAround, linkProblem, opensNewTab, removeLinks, setAlign, setBlock, setColor, stepCell, tableAt, toggleInline, toggleList, changeImage,
} from './shared/commands.js';

const PROJECT_ORIGIN = 'https://projekt.example';
const FRAME_URL = 'https://app.example/edit-frame.html';
const INLINE = ['bold', 'italic', 'underline', 'sup', 'sub', 'mark'];
const TYPING = /^insert(?:Text|CompositionText|Paragraph|LineBreak|ReplacementText)$/;
const ALIGN = ['left', 'center', 'right', 'justify'];
const SEEN = 'img, svg, video, audio, iframe, object, embed, input, select, textarea, button, hr, [data-se-box]';
const LINK = new Set(['a']);
const LIST_ITEM = new Set(['li']);
const LISTS = new Set(['ul', 'ol']);
const blankText = (n) => !!n && n.nodeType === 3 && !/[^ \t\n\f\r]/.test(n.data);
const INLINE_FORMAT = new Set(['b', 'strong', 'i', 'em', 'u', 's', 'strike', 'sup', 'sub', 'mark', 'span', 'font']);
// Elements whose start tag ends an open <p> when the HTML parser reads the code: the blocks of serialize.js and the
// other ones of the HTML standard. Inside a paragraph of the page they would read back as a different page (review
// of PR #67, P3: an <address> gave an empty paragraph from the closing tag).
const ENDS_P = new Set([...BLOCKS, 'address', 'center', 'details', 'dialog', 'dir', 'fieldset', 'form', 'hgroup', 'listing', 'menu', 'plaintext', 'search', 'summary', 'xmp']);
// A colour of the palette's grid or of the colour dialog, as the editor writes it (see keepHexColors).
const HEX_COLOR = /^color: #[0-9a-f]{6}$/;
// The size of a new picture in percent of the width, as the size step writes it (see insertPicture).
const PERCENT_WIDTH = /^width: (?:100|[1-9][0-9]?)%$/;
const PICKED = 'data-se-picked';  // marks a picture or table chosen as a whole (never written: data-se-*)
// Commands that put a new object into the page; without a valid place they use the end of the body (issue #52).
const INSERTS = new Set(['image', 'link', 'table', 'br']);
// What the pupil is told when a command did not do all it was asked to (run()).
const NOTES = {
  strong: 'Erledigt. Eine Regel deiner Seite mit „!important“ kann diese Ausrichtung aber überschreiben.',
  odd: 'Das style-Attribut an dieser Stelle kann der Editor nicht sicher ändern. Ändere es links im HTML-Code.',
  part: 'Die Farbe gehört zu einem größeren Teil deiner Seite. Markiere den ganzen Teil, oder ändere sie links im HTML-Code.',
  intable: 'In eine Tabelle kann keine zweite Tabelle.',
  inlink: 'Die Markierung reicht über einen Link hinaus. Setze den Cursor in den Link, um ihn zu ändern.',
  haslink: 'In deiner Markierung ist schon ein Link. Markiere nur Text ohne Link, oder setze den Cursor in den Link, um ihn zu ändern.',
  multi: 'Ein Link geht nur innerhalb eines Absatzes. Markiere Text in einem Absatz.',
  gone: 'Der Link hat sich inzwischen geändert. Klicke noch einmal hinein.',
  button: 'In deiner Markierung ist ein Knopf oder ein Eingabefeld. Ein Link darf so etwas nicht enthalten. Markiere nur Text.',
  linkplace: 'Hier darf kein Link stehen, zum Beispiel in einem Knopf oder direkt in einer Liste. Markiere Text in einem Absatz.',
};
// Elements one can click or type in: HTML allows none of them inside a link (review of 1.0.0, issue #63). A link
// inside the selection is refused before this ('haslink').
const INTERACTIVE = 'a[href], button, details, embed, iframe, label, select, textarea, input:not([type="hidden" i]), audio[controls], video[controls], img[usemap], object[usemap], [tabindex]';
const CHANGED = 'Deine Seite hat sich inzwischen geändert. Darum ist nichts eingefügt. Versuche es noch einmal.';

export function createVisualEditor(els, editor, actions) {
  const frame = els.visualFrame;
  const info = new WeakMap();
  const clipboard = createPageClipboard();
  const env = { get doc() { return doc; }, get src() { return view.src; }, info };
  const buttons = Array.from(els.visualCommands.querySelectorAll('[data-edit]'));
  let doc, view, owner, base, title = '', composing = false, editing = false, shown = false, failed = false, timer = 0;
  let selection;
  let inputKind = null;  // the undo kind of a browser edit that a toolbar button started (see lineBreak)
  let color = 'red';  // the colour of the "A" button: the one chosen last in the palette
  let picked = null;  // a picture or a table chosen as a whole (wishes W9, W12), or null
  let zoom = 100;     // display zoom of the page in percent (wish W2); never part of the code
  let keptTitle = null;  // a typed title that could not be applied; it stays until applied or reset with Esc
  let caretPad = null;   // a line for the edit caret only, never part of the saved page
  let tableTail = null;  // a place to type after a table, written only when the pupil adds content

  function projectUrl(address) {
    if (!base || !address || /[\\\u0000-\u001f]/.test(address)) return '';
    try {
      const url = new URL(address, base.href);
      return url.origin === PROJECT_ORIGIN && !url.username && !url.password ? url.href : '';
    } catch { return ''; }
  }

  function updateTools() {
    // The toolbar stays in the header; while the page cannot be edited here its controls are off.
    const link = picked?.localName === 'a' ? info.get(picked)?.repair : null;
    els.visualTools.classList.toggle('off', !editing && !link);
    els.pageTitle.disabled = !editing;
    for (const b of buttons) b.disabled = !editing && !(b.dataset.edit === 'link' && link) && !(b.dataset.edit === 'unlink' && link?.whole);
    els.bColorMenu.disabled = !editing;
    if (els.bPickTable) els.bPickTable.hidden = !(editing && tableAt(doc));
    frame.hidden = !shown;
    els.visualHint.textContent = editing ? 'Hier kannst du schreiben.' : actions.document() && !shown ? 'Bearbeite den HTML-Code links.' : '';
    if (document.activeElement !== els.pageTitle) els.pageTitle.value = keptTitle ?? title;
    const s = editing ? caretState(doc) : {};
    for (const b of buttons) {
      const key = b.dataset.edit;
      if (key.startsWith('align-')) b.setAttribute('aria-pressed', String(s.align === key.slice(6)));
      else if (!['link', 'unlink', 'image', 'table', 'br', 'color'].includes(key)) {
        b.setAttribute('aria-pressed', String(Boolean(s[key] || s.block === key || s.list === key)));
      }
    }
  }

  function sheets(view) {
    const stylesheetUrls = [];
    for (const link of view.dom.head.querySelectorAll('link[rel~="stylesheet" i][href]')) {
      const url = projectUrl(link.getAttribute('href'));
      if (url) stylesheetUrls.push({ url, media: link.getAttribute('media') || '' });
    }
    const existing = Array.from(doc.head.querySelectorAll('link[data-project-sheet]'));
    if (existing.length === stylesheetUrls.length && existing.every((link, i) => link.href === stylesheetUrls[i].url && link.media === stylesheetUrls[i].media)) return;
    for (const link of existing) link.remove();
    for (const { url, media } of stylesheetUrls) {
      const link = doc.createElement('link');
      link.dataset.projectSheet = '';
      link.rel = 'stylesheet';
      link.href = url;
      link.media = media;
      doc.head.append(link);
    }
  }

  function render(offsets) {
    clearTimeout(timer);
    removeCaretPad();
    tableTail?.remove();
    tableTail = null;
    const next = actions.document();
    if (next !== owner) {
      owner = next;
      keptTitle = null;
      picked = null;
      view = undefined;
      selection = undefined;
      composing = false;
      if (doc) { doc.body.replaceChildren(); doc.defaultView.scrollTo(0, 0); }
    }
    editing = shown = false;
    if (doc && owner && !failed && !editor.locked) {
      try {
        if (!view || view.src !== editor.text) view = analyze(editor.text, tokenize(editor.text));
        if (view.ok || view.recovery) {
          base.href = PROJECT_ORIGIN + '/' + owner.path.split('/').map(encodeURIComponent).join('/');
          const result = renderView(view, doc, info, { url: projectUrl, missing: new Set() });
          sheets(view);
          title = result.title;
          shown = true;
          editing = view.ok;
          if (picked) {
            if (picked.isConnected && selectsExactly(picked)) picked.setAttribute(PICKED, '');
            else unpick();
          }
          if (offsets && offsets.length === 2) {
            const a = previewPosOf(view, offsets[0]), b = previewPosOf(view, offsets[1]);
            if (a && b) {
              doc.getSelection().setBaseAndExtent(a.node, a.offset, b.node, b.offset);
              if (offsets[0] === offsets[1]) showCaretLine(a, offsets[0]);
            }
          }
        }
      } catch { view = undefined; editing = shown = false; }
    }
    if (!shown && doc) {
      view = undefined;
      doc.body.contentEditable = 'false';
      doc.body.replaceChildren();
      for (const link of doc.head.querySelectorAll('link[data-project-sheet], style[data-se-user]')) link.remove();
    }
    updateTools();
    actions.layout();
  }

  const shownCurrent = () => shown && owner === actions.document() && !editor.locked && view?.src === editor.text;
  const current = () => editing && shownCurrent();

  // Dialogs can return after an edit or a page switch. Apply a source patch only to the same revision.
  // Returns true if the patch was applied; `caret` (default: behind the replacement) is where the caret goes.
  function sourcePlace() {
    const page = owner, path = owner.path, source = view.src, revision = editor.revision;
    return { source, replace(start, end, replacement, caret = start + replacement.length) {
      if (!shownCurrent() || owner !== page || owner.path !== path || editor.revision !== revision || view.src !== source) return false;
      if (!Number.isInteger(start) || !Number.isInteger(end) || start < 0 || start > end || end > source.length) return false;
      if (source.slice(start, end) === replacement) return false;
      unpick();
      editor.editFromPage(source.slice(0, start) + replacement + source.slice(end), 'cmd');
      render([caret, caret]);
      return true;
    } };
  }

  // The end of the body as the place of a new object when the page has no valid place (issue #52): a function
  // that writes markup right before </body> of the code, as one undo step; false if the code has no unambiguous
  // body or the markup does not fit at its end (1.0.0: an element of the pupil is still open there; the pupil is
  // told); null if the page is not shown as it is in the code. `probe`: a stand-in for the markup (PROBE), checked
  // before a dialog opens. The page and its revision are taken now: a dialog that returns after the code or the
  // page changed inserts nothing.
  function bodyEnd(probe) {
    if (!shownCurrent()) return null;
    const bounds = bodyBounds(view.src);
    if (!bounds) { actions.message(NO_BODY, true); return false; }
    const check = probe && bodyEndFor(view.src, bounds, probe);
    if (check?.refused) { actions.message(check.refused, true); return false; }
    const place = sourcePlace();
    return (markup, caret = markup.length) => {
      const now = bodyBounds(place.source);
      const ins = now && bodyEndFor(place.source, now, markup);
      if (ins?.refused) { actions.message(ins.refused, true); return false; }
      if (!ins || !place.replace(ins.at, ins.at, ins.text, ins.at + ins.map(caret))) { actions.message(CHANGED, true); return false; }
      actions.message(AT_BODY_END);
      return true;
    };
  }

  function setSourceAttributes(node, place, changes) {
    place.replace(node.nameEnd, node.tagEnd, patchAttrs(place.source, node.nameEnd, node.tagEnd, node.attrs, changes, decodeText));
  }

  function removeRepair(repair, unlink) {
    if (!repair.whole) return;
    const { node } = repair;
    sourcePlace().replace(node.start, node.end, unlink ? view.src.slice(node.tagEnd, node.closeStart) : '');
  }

  function clipboardElement(range) {
    if (!range || range.collapsed) return null;
    const parentSelection = range.startContainer === range.endContainer && range.endOffset === range.startOffset + 1;
    let element = parentSelection ? range.startContainer.childNodes[range.startOffset] : null;
    if (element?.localName !== 'img' && element?.localName !== 'a') {
      element = linkAround(doc, range);
      // Selecting the complete label inside a link also selects the link for the clipboard.
      if (!element || range.toString() !== element.textContent || element.querySelector('img')) return null;
    }
    const mapped = info.get(element);
    const node = mapped?.repair?.node || mapped?.t;
    if (!node) return null;
    const whole = mapped.repair?.whole ?? (element.localName === 'img' || (node.explicitEnd && node.ok));
    return whole ? { element, node } : null;
  }

  function copySelection(event, cut) {
    if (!shownCurrent()) return;
    const selected = clipboardElement(getRange(doc));
    if (!selected) return;
    const { element, node } = selected;
    const kind = element.localName;
    const item = {
      kind, html: view.src.slice(node.start, node.end), page: owner.path, project: actions.project(),
      text: kind === 'a' ? element.textContent : element.getAttribute('alt') || element.getAttribute(FILE_HOLDER) || '',
    };
    event.preventDefault();
    if (clipboard.write(event.clipboardData, item) && cut) sourcePlace().replace(node.start, node.end, '');
  }

  function pasteSelection(event) {
    event.preventDefault();
    if (!shownCurrent()) return;
    const item = clipboard.read(event.clipboardData, owner.path, actions.project());
    if (!item) {
      const text = event.clipboardData?.getData('text/plain');
      const saved = capture();
      if (text && saved) run(() => insertPlainText(env, text.slice(0, 200000)), saved);
      return;
    }
    const range = getRange(doc);
    const selected = range && clipboardElement(range);
    const link = range && closestTag(selected?.element.parentNode || range.startContainer, doc.body, LINK);
    if (item.kind === 'a' && link) return;
    const at = pastePlace(range, selected, item.html);
    if (at) { sourcePlace().replace(at[0], at[1], item.html); return; }
    // No valid place in the body (none chosen, a misplaced picture or link chosen, a selection over several
    // parts, a place where the object is not valid HTML): the end of the body; the misplaced object stays where
    // it is (issue #52).
    // bodyEnd gives false without an unambiguous body (the pupil is told) and null for a page not shown as written
    const insert = bodyEnd();
    if (insert) insert(item.html);
  }

  // The place [a, b] of the code that a picture or link from the clipboard (`html`) replaces, or null if the page
  // has no valid place for it: a chosen picture or link in the content of the body, or a caret or a selection
  // within one mapped text node, which have unambiguous splice points. If the code has an unambiguous body
  // (insertplace.js), the object must fit there (fits: valid HTML in its place, 1.0.0). Without an unambiguous body
  // there is no place (review of 1.0.0, issue #63: as in the code; bodyEnd then tells the pupil, NO_BODY).
  function pastePlace(range, selected, html) {
    const bounds = bodyBounds(view.src);
    if (!range || !bounds) return null;
    if (selected) {
      const { start, end } = selected.node;
      return fits(view.src, bounds, start, end, html).ok ? [start, end] : null;
    }
    if (!capture() || (!range.collapsed && (range.startContainer !== range.endContainer || range.startContainer.nodeType !== 3))) return null;
    if (!info.get(range.startContainer)?.t) return null;
    const a = srcOffsetOf(view, info, range.startContainer, range.startOffset);
    const b = srcOffsetOf(view, info, range.endContainer, range.endOffset);
    if (!Number.isInteger(a) || !Number.isInteger(b) || a < 0 || a > b) return null;
    return fits(view.src, bounds, a, b, html).ok ? [a, b] : null;
  }

  function commit(kind, onlyInserts = false) {
    if (!current()) { render(); return; }
    try {
      removeCaretPad();
      if (tableTail && !tableTail.hasChildNodes()) tableTail.remove();
      tableTail = null;
      const sel = doc.getSelection();
      const points = sel && sel.rangeCount && doc.body.contains(sel.anchorNode) && doc.body.contains(sel.focusNode)
        ? [{ node: sel.anchorNode, offset: sel.anchorOffset }, { node: sel.focusNode, offset: sel.focusOffset }] : [];
      rescueHidden(view, onlyInserts);
      const out = serializeBody(view, info, doc.body, points, onlyInserts);
      editor.editFromPage(out.text, kind);
      view = undefined;
      render(out.sel);
      return true;
    } catch {
      view = undefined;
      render();
      actions.message('Diese Änderung lässt sich hier nicht sicher übernehmen. Versuche es links im HTML-Code.', true);
      return false;
    }
  }

  function removeCaretPad() {
    caretPad?.remove();
    caretPad = null;
  }

  function showCaretLine({ node, offset }, sourceOffset) {
    if (node.nodeType !== 1 || offset !== node.childNodes.length || node === doc.body) return;
    if (node.lastChild?.localName !== 'br' && (node.hasChildNodes() || blockOf(node, doc.body) !== node)) return;
    caretPad = node.appendChild(doc.createElement('br'));
    info.set(caretPad, { t: { lead: sourceOffset } });
    doc.getSelection().collapse(node, offset);
  }

  function dropBrowserBreakPad(type) {
    const range = getRange(doc);
    if (type === 'insertParagraph' && range?.collapsed) {
      // Enter right behind a <br> of the code: Chromium adds its own <br> after it in the paragraph before the
      // caret, which would show as a second empty line there (found with the review of beta.2).
      const here = blockOf(range.startContainer, doc.body);
      const last = here !== doc.body ? here.previousElementSibling?.lastChild : null;
      if (last?.localName === 'br' && !info.has(last) && last.previousSibling?.localName === 'br' && info.has(last.previousSibling)) last.remove();
    }
    if (!range?.collapsed || range.startContainer.nodeType !== 1) return;
    const node = range.startContainer;
    // An empty wrapper may be removed after Enter, which moves the caret behind its sole <br>.
    const pad = type === 'insertParagraph' ? node.firstChild : node.childNodes[range.startOffset];
    if (pad?.localName !== 'br' || pad.nextSibling || info.has(pad)) return;
    // Chromium puts its own <br> after the caret of an empty block or after an inserted terminal <br>.
    if (type === 'insertLineBreak') {
      if (pad.previousSibling?.localName === 'br') pad.remove();
      return;
    }
    pad.remove();
    // Enter at the end of formatted text can leave an empty clone around the caret in the new paragraph.
    for (let empty = node; INLINE_FORMAT.has(empty.localName) && !info.has(empty) && !empty.hasChildNodes();) {
      const parent = empty.parentNode;
      doc.getSelection().collapse(parent, Array.prototype.indexOf.call(parent.childNodes, empty));
      empty.remove();
      empty = parent;
    }
  }

  function capture() {
    const range = current() && getRange(doc);
    if (range && isEditableAt(range.startContainer) && isEditableAt(range.endContainer) && !crossesOutside(range)) {
      return { range: range.cloneRange(), owner, view, path: owner.path };
    }
    return null;
  }

  function crossesOutside(range) {
    return !range.collapsed && !!view.recovery && Array.from(doc.body.childNodes).some((n) => info.get(n)?.outside && range.intersectsNode(n));
  }

  // A remembered place in the page is valid only for the page as it is now shown (an undo step rebuilds it).
  // Review of 1.0.0, issue #63 (P2): the page's commands put a new picture, line break or link into the element
  // that holds the caret, and the browser takes it there; the code would then hold markup that is not valid HTML
  // where it stands (a link or picture directly in a <ul>, a link around or inside a button). '' if the new element
  // fits at `range`; 'place' if its parent does not take it (NO_PHRASING of insertplace.js, the same list as for the
  // code, an <svg> or <math>, and for a link a <button>); 'button' if a new link would hold an element one can click.
  function insertProblem(range, link) {
    for (const node of link ? [range.startContainer, range.endContainer] : [range.endContainer]) {
      const parent = node.nodeType === 1 ? node : node.parentElement;
      if (!parent || NO_PHRASING.has(parent.localName)) return 'place';
      for (let el = parent; el && el !== doc.body; el = el.parentElement) {
        if (el.localName === 'svg' || el.localName === 'math' || (link && el.localName === 'button')) return 'place';
      }
    }
    const root = range.commonAncestorContainer;
    if (link && !range.collapsed && root.nodeType === 1 && Array.from(root.querySelectorAll(INTERACTIVE)).some((el) => range.intersectsNode(el))) return 'button';
    return '';
  }
  // The same for a new link as a note of NOTES ('' if it fits).
  const linkPlaceNote = (range) => ({ place: 'linkplace', button: 'button' })[insertProblem(range, true)] || '';
  // Without an unambiguous body the code inserts nothing (NO_BODY); the page does the same at a chosen place
  // (review of 1.0.0, issue #63, the view difference the owner left open). True, and the pupil is told, if so.
  function noBody() {
    if (bodyBounds(view.src)) return false;
    actions.message(NO_BODY, true);
    return true;
  }

  const placeValid = (saved) => !!saved && current() && saved.owner === owner && saved.view === view && saved.path === owner.path
    && doc.body.contains(saved.range.startContainer) && doc.body.contains(saved.range.endContainer);

  function run(fn, saved = capture()) {
    if (!placeValid(saved)) {
      actions.message('Klicke zuerst in deiner Seite an die Stelle, die du bearbeiten möchtest.', true);
      return;
    }
    doc.defaultView.focus();
    doc.body.focus({ preventScroll: true });
    const sel = doc.getSelection();
    sel.removeAllRanges();
    sel.addRange(saved.range);
    const before = doc.body.innerHTML;
    const result = fn(saved.range);
    if (result === 'input') return;  // a browser edit: its input event took it into the code
    // Whatever changed in the page goes into the code, also when a command did only part of its work
    // ('strong', 'part', 'odd'): the page and the code never differ.
    if (result === 'ok' || doc.body.innerHTML !== before) commit('cmd');
    if (NOTES[result]) actions.message(NOTES[result], true);
    else if (result && result !== 'ok' && result !== 'same') actions.message('Dieser Befehl passt hier nicht. Wähle eine andere Stelle.', true);
  }

  // A colour of the grid or of the colour dialog is a hex value. The shared writer keeps only palette names in
  // the style of a new element, so a new colour span with exactly such a value is marked like a copy of a
  // written element: its style is then written as it stands. Nothing else is marked.
  function keepHexColors() {
    for (const el of doc.body.querySelectorAll('span[style]')) {
      if (!info.has(el) && HEX_COLOR.test(el.getAttribute('style'))) info.set(el, { t: null, copy: true });
    }
  }

  // The text node at the start (end: at the end) of `block` if nothing is seen in front of (behind) it in the
  // block, or null. A line break behind the last text is not seen.
  function textAtEdge(block, end) {
    const walker = doc.createTreeWalker(block, 4 /* NodeFilter.SHOW_TEXT */);
    let node = null;
    for (let n = walker.nextNode(); n; n = walker.nextNode()) if (n.data) { node = n; if (!end) break; }
    if (!node) return null;
    const rest = doc.createRange();
    if (end) { rest.setStartAfter(node); rest.setEnd(block, block.childNodes.length); }
    else { rest.setStart(block, 0); rest.setEndBefore(node); }
    const part = rest.cloneContents();
    return part.textContent === '' && !part.querySelector(end ? SEEN : SEEN + ', br') ? node : null;
  }

  // ---- Enter or Shift+Enter at a space (B3). The engine keeps a space at the end of the first part as a
  // no-break space (&nbsp; in the code), or at the start of the second part. A split point needs no space. What
  // may go is decided before the input, at the place of the split, and only that is taken away afterwards: a
  // no-break space written in the code stays, and so does every space where the page keeps spaces (pre,
  // pre-wrap and the like). Review of alpha.20 by Codex (2026-11-28), finding 2.
  // A line break of the code with its indentation at the split counts as such white space too (unneeded &nbsp;,
  // 2026-12-06): the engine replaces it by one no-break space at the edge of a part, which the code then kept as
  // "&nbsp;" at the end of the first part or as one more space of indentation in front of the second. The writer
  // keeps the line break and indentation of the code itself (serialize.js, emitText).

  const NBSP = '\u00a0';
  const keepsSpaces = (el) => {
    const cs = el ? getComputedStyle(el) : null;
    return !!cs && (/^(?:pre|break-spaces)/.test(cs.whiteSpace) || /preserve|break-spaces/.test(cs.whiteSpaceCollapse || ''));
  };
  const srcCaret = () => { const r = getRange(doc); return r ? srcOffsetOf(view, info, r.startContainer, r.startOffset) : -1; };
  // A no-break space the code holds as written, not one the engine made while typing or splitting.
  function writtenNbsp(node, i, typedAt) {
    const inf = info.get(node);
    if (!inf || typeof inf.data !== 'string' || inf.data.length !== node.data.length || inf.data[i] !== NBSP) return false;
    return !(typedAt && typedAt.node === node && i === typedAt.index);  // the space the pupil has just typed here
  }
  // White space the page shows as at most one space (or not at all), and the no-break space the engine makes of it.
  const splitSpace = (ch) => ch === NBSP || ch === ' ' || ch === '\t' || ch === '\n' || ch === '\r' || ch === '\f';
  // The text node next to the caret (`back`: in front of it) with the offset of the caret in it, also inside a link
  // or a formatting element that ends (starts) there; null if anything else stands there.
  function textBeside(c, o, back) {
    if (c.nodeType === 3) return [c, o];
    let n = c.childNodes[back ? o - 1 : o];
    while (n && n.nodeType === 1 && (LINK.has(n.localName) || INLINE_FORMAT.has(n.localName))) n = back ? n.lastChild : n.firstChild;
    return n && n.nodeType === 3 ? [n, back ? n.data.length : 0] : null;
  }
  // The space the pupil has just typed in front of the caret, as { node, index }, or null.
  function typedBeforeCaret() {
    const range = getRange(doc);
    if (!typedSpace || typedSpace.text !== editor.text || typedSpace.at !== srcCaret() || !range || !range.collapsed) return null;
    const b = textBeside(range.startContainer, range.startOffset, true);
    return b && b[1] > 0 ? { node: b[0], index: b[1] - 1 } : null;
  }
  // The white space next to the caret that may go (`back`: in front of it), up to a written no-break space:
  // { count, keep }, with `keep` the text of the node that stays on that side (all in front of the run for `back`,
  // all behind it otherwise). null where the page keeps spaces.
  function spacesAt(node, offset, back, typedAt) {
    if (!node || node.nodeType !== 3 || keepsSpaces(node.parentElement)) return null;
    const d = node.data;
    let i = offset;
    if (back) while (i > 0 && splitSpace(d[i - 1]) && !writtenNbsp(node, i - 1, typedAt)) i--;
    else while (i < d.length && splitSpace(d[i]) && !writtenNbsp(node, i, typedAt)) i++;
    return back ? { count: offset - i, keep: d.slice(0, i) } : { count: i - offset, keep: d.slice(i) };
  }

  // Whether the browser shows nothing of `range` inside `block`: no text but white space it collapses (a block that
  // keeps its spaces shows them; a no-break space is text), nothing seen, no line break of the code (the edit
  // caret's own line does not count). Review of beta.2 (Codex, 2026-11-28): a written <br> before the caret is
  // content, and a paragraph of spaces is empty.
  function showsNothing(block, range) {
    const text = range.toString();
    if (keepsSpaces(block) ? text : text.replace(/[ \t\n\r\f]/g, '')) return false;
    const inside = (el) => range.intersectsNode(el);
    return ![...block.querySelectorAll(SEEN)].some(inside)
      && ![...block.querySelectorAll('br')].some((br) => br !== caretPad && info.has(br) && inside(br));
  }
  // A paragraph the browser shows with no height
  const unseenParagraph = (el) => {
    if (el?.localName !== 'p') return false;
    const all = doc.createRange();
    all.selectNodeContents(el);
    return showsNothing(el, all);
  };
  // Enter that would put a second empty paragraph next to an empty one (owner's decision of 2026-11-28): the
  // browser shows neither, so the pupil would press Enter again and again and only fill the code with <p></p>.
  function secondEmptyParagraph() {
    const range = getRange(doc);
    if (!range || !range.collapsed) return false;
    const block = blockOf(range.startContainer, doc.body);
    if (block === doc.body || block.localName !== 'p') return false;
    if (unseenParagraph(block)) return true;
    const part = (atStart) => {
      const r = doc.createRange();
      if (atStart) { r.setStart(block, 0); r.setEnd(range.startContainer, range.startOffset); }
      else { r.setStart(range.startContainer, range.startOffset); r.setEnd(block, block.childNodes.length); }
      return showsNothing(block, r);
    };
    return (part(true) && unseenParagraph(block.previousElementSibling)) || (part(false) && unseenParagraph(block.nextElementSibling));
  }

  let splitPlan = null;  // { type, block, tail, head, text }: decided in beforeinput, carried out in input
  let splitSource = null; // { data, written, text }: the text node at the caret before a split (see keepWrittenNbsp)
  let typedSpace = null; // { text, at }: the source place right after a space the pupil typed in the page
  // `typed`: the space the pupil has just typed in front of the caret (typedBeforeCaret, taken before leaveLink).
  function planSplit(type, typed) {
    splitPlan = null;
    splitSource = null;
    const range = getRange(doc);
    if (!range || !range.collapsed) return;
    const c = range.startContainer, o = range.startOffset;
    if (c.nodeType === 3 && c.data.includes(NBSP)) {
      const written = new Set();
      for (let i = 0; i < c.data.length; i++) if (c.data[i] === NBSP && writtenNbsp(c, i, typed)) written.add(i);
      if (written.size) splitSource = { data: c.data, written, text: editor.text };
    }
    // Text directly in the body counts as well: Enter there makes paragraphs of it (a page written as plain text).
    const block = blockOf(c, doc.body);
    if (keepsSpaces(block)) return;
    const before = textBeside(c, o, true), after = textBeside(c, o, false);
    const tail = before && spacesAt(before[0], before[1], true, typed);
    const head = after && spacesAt(after[0], after[1], false, null);
    // The engine may leave what it keeps of the run at either part, as it was, as fewer characters (one no-break
    // space for a line break with its indentation) or with a no-break space added; also behind the caret when the
    // run was in front of it. So each part keeps the text it had next to the run (tail, head) and loses the white
    // space between that text and the split. A side without a text node next to the caret is left alone.
    if ((tail ? tail.count : 0) + (head ? head.count : 0)) splitPlan = { type, block, tail: tail && tail.keep, head: head && head.keep, text: editor.text };
  }

  // Cuts a text node at the end (`end`) or start of a part back to `keep`, the text it had on that side of the
  // run: only if it still begins (ends) with `keep` and nothing but white space follows (precedes) it.
  function cut(node, keep, end) {
    if (!node || node.nodeType !== 3 || typeof keep !== 'string') return;
    const d = node.data;
    if (d.length <= keep.length || !(end ? d.startsWith(keep) : d.endsWith(keep))) return;
    const rest = end ? d.slice(keep.length) : d.slice(0, d.length - keep.length);
    for (const ch of rest) if (!splitSpace(ch)) return;
    node.data = keep;
  }

  // After the input: only if the split happened where it was planned (the block of the caret was split into it
  // and the block behind it, or a line break stands at the caret in that block).
  function tidySplit(type) {
    const plan = splitPlan;
    splitPlan = null;
    if (!plan || plan.type !== type || plan.text !== editor.text || !plan.block.isConnected) return;
    const range = getRange(doc);
    if (!range || !range.collapsed) return;
    if (type === 'insertParagraph') {
      const block = blockOf(range.startContainer, doc.body);
      if (block === doc.body || block === plan.block || !isEditableAt(block)) return;
      if (plan.block === doc.body) {
        // Text directly in the body: the engine puts the part behind the caret into a new paragraph; the part in
        // front of it stays in the body as it is, or goes into a new paragraph of its own.
        const prev = block.previousSibling;
        if (block.parentNode !== doc.body || info.has(block) || !prev) return;
        if (prev.nodeType === 3) cut(prev, plan.tail, true);
        else if (prev.nodeType === 1 && prev.localName === 'p' && !info.has(prev)) cut(textAtEdge(prev, true), plan.tail, true);
        else return;
      } else {
        if (block.previousElementSibling !== plan.block) return;
        cut(textAtEdge(plan.block, true), plan.tail, true);
      }
      cut(textAtEdge(block, false), plan.head, false);
    } else {
      const { startContainer: c, startOffset: o } = range;
      const br = c.nodeType === 3 ? (o === 0 ? c.previousSibling : null) : c.childNodes[o - 1];
      if (!br || br.nodeType !== 1 || br.localName !== 'br' || blockOf(br, doc.body) !== plan.block) return;
      cut(br.previousSibling, plan.tail, true);
      cut(br.nextSibling, plan.head, false);
    }
  }

  // The engine splits the text node at the caret: one part stays in the node, the other goes into a new text node.
  // The writer takes a new text node for typed text and writes a no-break space between two letters as an ordinary
  // space, so "5&nbsp;km" in front of the split became "5 km" (found with the native check, 2026-12-06; also in
  // 1.0.0). A new text node that is a part of the split node keeps the no-break spaces the code had there.
  function keepWrittenNbsp() {
    const source = splitSource;
    splitSource = null;
    if (!source || source.text !== editor.text) return;
    const walker = doc.createTreeWalker(doc.body, 4 /* NodeFilter.SHOW_TEXT */);
    for (let n = walker.nextNode(); n; n = walker.nextNode()) {
      const d = n.data;
      if (info.has(n) || !d.includes(NBSP)) continue;
      let lead = 0, trail = 0;
      while (lead < d.length && splitSpace(d[lead])) lead++;
      while (trail < d.length - lead && splitSpace(d[d.length - 1 - trail])) trail++;
      const core = d.slice(lead, d.length - trail);
      // the start or the end of the split node; white space at the edges is the split's own (tidySplit)
      const at = !core ? -1 : source.data.startsWith(core) ? 0 : source.data.endsWith(core) ? source.data.length - core.length : -1;
      if (at < 0) continue;
      let all = true;
      for (let i = 0; i < core.length && all; i++) if (core[i] === NBSP && !source.written.has(at + i)) all = false;
      if (all) info.set(n, { t: null, keepNbsp: true });
    }
  }

  // Enter in text directly in the body: the engine puts the rest of that text into a new paragraph and moves the
  // blocks behind it into that paragraph as well (a <p> of the code inside the new <p>). HTML cannot hold that: the
  // code got a nested <p> and a closing tag too many (found with the native check, 2026-12-06; also in 1.0.0).
  // Those blocks go back behind the new paragraph, as they stood in the code: the new paragraph ends at the text of
  // the caret, at the first element that ends a <p> in the code (ENDS_P), and that element and all after it stay
  // siblings behind it (review of PR #67, P3, for <address> and the other non-BLOCKS ones).
  function unnestBlocks() {
    const range = getRange(doc);
    if (!range) return;
    const block = blockOf(range.startContainer, doc.body);
    if (block === doc.body || block.parentNode !== doc.body || block.localName !== 'p' || info.has(block)) return;
    const kids = Array.from(block.childNodes);
    const first = kids.findIndex((k) => k.nodeType === 1 && ENDS_P.has(k.localName));
    if (first < 0) return;
    const keep = saveCaret();
    const after = block.nextSibling;
    for (const k of kids.slice(first)) doc.body.insertBefore(k, after);
    restoreCaret(keep);
  }

  // Enter in an empty list item ends the list: the engine takes the item out and joins the white space in front of
  // it with the white space behind it. The code kept the indentation of the item as a line of spaces in the list
  // ("  <li>Zwei</li>\n  \n</ul>"; BACKLOG.md, B-2). The white space in front of the item goes with it, so the
  // list ends as it did before the item was added. In a middle item the engine splits the list in two, and the
  // first part kept the indentation of the next item in front of its closing tag ("  </ul>"; B-4); it gets the
  // white space the list ended with. Only that white space changes, nothing else of the code. A new text node takes
  // the place of the old one: for a changed text node of the code, the writer keeps the white space of the code.
  const emptyItem = (item) => !/[^ \t\n\f\r]/.test(item.textContent) && !item.querySelector(SEEN);
  let leftItem = null;  // { item, before, after, a, b, end }: the empty item and the white space around it (planLeaveList)
  function planLeaveList() {
    leftItem = null;
    const range = getRange(doc);
    if (!range || !range.collapsed) return;
    const item = closestTag(range.startContainer, doc.body, LIST_ITEM);
    if (!item || !LISTS.has(item.parentNode.localName) || !emptyItem(item)) return;
    const before = item.previousSibling, after = item.nextSibling, last = item.parentNode.lastChild;
    if (!blankText(before) || !blankText(after)) return;
    leftItem = { item, before, after, a: before.data, b: after.data, end: blankText(last) ? last.data : null };
  }
  function joinListSpace() {
    const plan = leftItem;
    leftItem = null;
    if (!plan || plan.item.isConnected) return;
    const { before, after } = plan;
    if (before.nextSibling === after && before.data === plan.a && after.data === plan.b) before.remove();  // now next to each other
    else if (before.isConnected && before.data === plan.a && !before.nextSibling && LISTS.has(before.parentNode.localName)
      && after.parentNode !== before.parentNode && plan.end !== null) before.replaceWith(plan.end);  // the list was split
    else for (const t of [before, after]) if (t.isConnected && t.data === plan.a + plan.b) { t.replaceWith(plan.b); return; }  // already joined
  }

  // Enter in an empty item of an inner list (B-5): the engine moved the inner list out of the item that holds it,
  // so the code got a <ul> directly inside the outer list, which HTML does not allow. The editor does this step
  // itself, as word processors do: the empty item goes (with the white space in front of it, as above), and a new
  // item follows the outer item, indented as that item is. Items behind the empty one stay inner items: they move
  // into a list of the same kind inside the new item. Returns true if it did the step.
  function leaveInnerList() {
    const range = getRange(doc);
    if (!range || !range.collapsed) return false;
    const item = closestTag(range.startContainer, doc.body, LIST_ITEM);
    const list = item?.parentNode, outer = list?.parentNode;
    if (!item || !LISTS.has(list.localName) || outer.localName !== 'li' || !LISTS.has(outer.parentNode.localName)) return false;
    if (!emptyItem(item) || !isEditableAt(item) || !isEditableAt(outer.parentNode)) return false;
    const end = blankText(list.lastChild) ? list.lastChild.data : null;
    const before = item.previousSibling;
    if (blankText(before) && blankText(item.nextSibling)) before.remove();
    let rest = null;
    if (item.nextElementSibling) {  // the items behind it, with their white space
      rest = doc.createElement(list.localName);
      for (const { name, value } of Array.from(list.attributes)) if (name !== 'id' && name !== 'start') rest.setAttribute(name, value);
      while (item.nextSibling) {
        const n = item.nextSibling;
        if (blankText(n)) n.remove(); else rest.appendChild(n);  // the writer indents the moved items anew
      }
      if (end !== null) list.appendChild(doc.createTextNode(end));
    }
    item.remove();
    if (!list.firstElementChild) {  // it was the only item: the inner list goes too, with the white space in front of it
      const prev = list.previousSibling, space = prev?.nodeType === 3 ? /[ \t\n\f\r]*$/.exec(prev.data)[0].length : 0;
      if (space) prev.replaceWith(prev.data.slice(0, prev.data.length - space));  // new text: the writer lays it out
      list.remove();
    }
    const fresh = doc.createElement('li');
    fresh.appendChild(rest || doc.createElement('br'));
    const parent = outer.parentNode, next = outer.nextSibling;
    if (blankText(outer.previousSibling)) parent.insertBefore(doc.createTextNode(outer.previousSibling.data), next);
    parent.insertBefore(fresh, next);
    doc.getSelection().setBaseAndExtent(fresh, 0, fresh, 0);
    commit('vis-type');
    const at = rest && getRange(doc), li = at && closestTag(at.startContainer, doc.body, LIST_ITEM);
    if (li && !/[^ \t\n\f\r]/.test(li.firstChild?.nodeType === 3 ? li.firstChild.data : 'x') && LISTS.has(li.firstElementChild?.localName)) {
      caretPad = li.insertBefore(doc.createElement('br'), li.firstChild);  // a line for the caret in front of the
      doc.getSelection().collapse(li, 0);                                   // inner list; it goes with the next change
    }
    return true;
  }

  // Enter at the end of a link: the new paragraph is not part of the link. The caret goes behind the link
  // first (the browser would carry the link on), and links without text that the browser made in the new
  // paragraph go, keeping what is in them.
  function leaveLink() {
    const range = getRange(doc);
    if (!range || !range.collapsed) return;
    let a = closestTag(range.startContainer, doc.body, LINK);
    if (!a || !a.isContentEditable) return;
    for (let up = closestTag(a.parentNode, doc.body, LINK); up; up = closestTag(up.parentNode, doc.body, LINK)) a = up;
    const rest = doc.createRange();
    rest.setStart(range.startContainer, range.startOffset);
    rest.setEnd(a, a.childNodes.length);
    const part = rest.cloneContents();
    if (part.textContent !== '' || part.querySelector(SEEN)) return;  // not at the end of the link
    const sel = doc.getSelection();
    const after = doc.createRange();
    after.setStartAfter(a);
    after.collapse(true);
    sel.removeAllRanges();
    sel.addRange(after);
  }

  function dropEmptyLinks() {
    const range = getRange(doc);
    if (!range) return;
    const block = blockOf(range.startContainer, doc.body);
    if (block === doc.body) return;
    for (const a of Array.from(block.querySelectorAll('a'))) {
      if (info.has(a) || a.textContent !== '' || a.querySelector(SEEN)) continue;  // only what the browser just made
      const keep = saveCaret();
      while (a.firstChild) a.parentNode.insertBefore(a.firstChild, a);
      a.remove();
      restoreCaret(keep);
    }
  }

  const saveCaret = () => { const r = getRange(doc); return r ? [r.startContainer, r.startOffset] : null; };
  function restoreCaret(keep) {
    if (!keep || !keep[0].isConnected) return;
    try { doc.getSelection().collapse(keep[0], Math.min(keep[1], keep[0].nodeType === 3 ? keep[0].data.length : keep[0].childNodes.length)); } catch { /* keep the browser's */ }
  }

  // The title as it would be written, or null if this page's title cannot be written safely from here (for
  // example a <title> inside a <template> comes first).
  function titledSource(value) {
    const src = editor.text;
    const next = withTitle(src, tokenize(src), value);
    const after = next === null ? null : analyze(next, tokenize(next)).dom;
    return after && after.title === value && after.body.innerHTML === view.dom.body.innerHTML && after.compatMode === view.dom.compatMode ? next : null;
  }

  // Takes the title field into the code. Returns false if it could not be taken: on `keep` (a save or close
  // is waiting) the typed title stays in the field, otherwise the field shows the page's title again.
  function editTitle(keep = false) {
    if (!current()) { if (keep) return false; render(); return true; }
    const value = els.pageTitle.value.replace(/\s+/g, ' ').trim();
    if (value === title) { keptTitle = null; return true; }
    const next = titledSource(value);
    if (next === null) {
      if (keep) keptTitle = els.pageTitle.value;
      else { keptTitle = null; els.pageTitle.value = title; }
      actions.message('Ändere den Titel hier bitte im HTML-Code im Tag <title>.', true);
      return false;
    }
    keptTitle = null;
    editor.editFromPage(next, 'cmd');
    render();
    return true;
  }

  async function doCommand(command, saved) {
    const repair = picked?.localName === 'a' && shownCurrent() ? info.get(picked)?.repair : null;
    if (repair && command === 'link') { await linkCommand(null, picked, repair); return; }
    if (repair && command === 'unlink') { removeRepair(repair, true); return; }
    if (INSERTS.has(command) && !placeValid(saved)) { await insertAtBodyEnd(command); return; }
    if (!saved) { run(() => 'none', saved); return; }
    if (INSERTS.has(command) && command !== 'link' && noBody()) return;          // a link may be changed: linkCommand
    // a picture or line break where it would not be valid HTML: the end of the body, as for no place (issue #63)
    if ((command === 'image' || command === 'br') && insertProblem(saved.range, false)) { await insertAtBodyEnd(command); return; }
    if (INLINE.includes(command)) run(() => toggleInline(env, command), saved);
    else if (['p', 'h1', 'h2', 'h3'].includes(command)) run(() => setBlock(env, command), saved);
    else if (command === 'ul' || command === 'ol') run(() => toggleList(env, command), saved);
    else if (command === 'unlink') run(() => removeLinks(env), saved);
    else if (command.startsWith('align-') && ALIGN.includes(command.slice(6))) run(() => setAlign(env, command.slice(6)), saved);
    else if (command === 'br') run(() => lineBreak(), saved);
    else if (command === 'color' || command === 'color-set' || command === 'color-remove') {
      run(() => { const r = setColor(env, command === 'color-remove' ? '' : color); keepHexColors(); return r; }, saved);
    }
    else if (command === 'image') {
      actions.picture((src, size) => run((range) => (insertProblem(range, false) ? 'place' : insertPicture(range, src, size)), saved));
    } else if (command === 'link') {
      await linkCommand(saved);
    } else if (command === 'table') {
      const size = await askTable();
      if (size) run((range) => insertTable(env, range, { ...size, border: true }), saved);
    }
  }

  // "Tabelle einfügen": { rows, cols, head } from the dialog, or null (cancelled, or a size that is not allowed).
  async function askTable() {
    const value = await actions.fields('Tabelle einfügen', [
      { label: 'Zeilen', value: '3' }, { label: 'Spalten', value: '2' }, { label: 'Erste Zeile als Kopfzeile', check: true },
    ]);
    if (!value) return null;
    const [rows, cols] = value.map(Number);
    if (Number.isInteger(rows) && Number.isInteger(cols) && rows > 0 && rows <= 25 && cols > 0 && cols <= 12) return { rows, cols, head: !!value[2] };
    actions.message('Wähle 1 bis 25 Zeilen und 1 bis 12 Spalten.', true);
    return null;
  }

  // A new picture, link, table or line break without a valid place in the page (none was chosen, or the page
  // was rebuilt since): right before </body> of the code (issue #52). A place that was valid when a dialog opened
  // and is no longer valid when it closes is not replaced by this; run() refuses it.
  async function insertAtBodyEnd(command) {
    const insert = bodyEnd(PROBE[command]);
    if (insert === null) { run(() => 'none', null); return; }
    if (!insert) return;
    if (command === 'br') insert('<br>');
    else if (command === 'image') actions.picture((src, size) => insert(pictureTag(src, size)));
    else if (command === 'link') {
      const value = await actions.link({});
      if (!value) return;
      const href = linkAddress(value.href, value.mail);
      if (href) insert(linkTag(href, value.newTab)); else badAddress(value.mail);
    } else if (command === 'table') {
      const size = await askTable();
      if (size) { const table = tableMarkup(size.rows, size.cols, size.head, true); insert(table.markup, table.caret); }
    }
  }

  function badAddress(mail) {
    actions.message(mail ? 'Die E-Mail-Adresse ist ungültig. Sie sieht so aus: name@example.de' : 'Die Link-Adresse ist ungültig.', true);
  }

  // "Link einfügen" (1.0.0-beta.5): with the caret or the whole selection inside one link, that link is changed
  // ("Link bearbeiten", BUG-003): its address as written in the code and its boxes are filled in, and only href and
  // target="_blank" are rewritten (changeLink), as one undo step; link text, inner elements and other attributes
  // stay. Otherwise a new link is made. A selection that reaches beyond a link or over two blocks is refused before
  // the dialog. After the dialog the place and the link are checked again (run, placeValid).
  async function linkCommand(saved, recoveredLink, repair) {
    if (!repair && !placeValid(saved)) { run(() => 'none', saved); return; }
    const a = repair ? recoveredLink : linkAround(doc, saved.range);
    if (!a && noBody()) return;
    const problem = a ? '' : linkProblem(doc, saved.range) || linkPlaceNote(saved.range);
    // a new link at a caret where it would not be valid HTML: the end of the body, as for no place (issue #63)
    if (problem === 'linkplace' && saved.range.collapsed) { await insertAtBodyEnd('link'); return; }
    if (problem) { actions.message(NOTES[problem], true); return; }
    const written = a ? a.getAttribute(HREF_HOLDER) || '' : '';
    const wasMail = /^mailto:/i.test(written);
    const shown = wasMail ? written.slice(7) : written;
    const wasNewTab = !!a && opensNewTab(a);
    const place = repair ? sourcePlace() : null;
    const value = await actions.link({ edit: !!a, href: shown, newTab: wasNewTab, mail: wasMail });
    if (!value) return;
    // an address left as it was is kept exactly as written, even one the check below would not accept
    const href = a && value.href === shown && value.mail === wasMail ? written : linkAddress(value.href, value.mail);
    if (!href) { badAddress(value.mail); return; }
    if (repair) {
      const attrs = {};
      if (href !== written) attrs.href = href;
      if (value.newTab !== wasNewTab) attrs.target = value.newTab ? '_blank' : null;
      setSourceAttributes(repair.node, place, attrs);
    } else if (a) run((range) => (a.isConnected && linkAround(doc, range) === a ? changeLink(env, a, href, value.newTab) : 'gone'), saved);
    else run((range) => linkProblem(doc, range) || linkPlaceNote(range) || insertLink(env, range, href, '', value.newTab), saved);
  }

  // The address for a new link, or '' if it is not valid. An e-mail address gets "mailto:" in front.
  function linkAddress(typed, mail) {
    const href = String(typed).trim();
    if (mail) {
      const address = href.replace(/^mailto:/i, '');
      return /^[^\s@:/\\?#"<>]+@[^\s@:/\\?#"<>]+\.[^\s@:/\\?#"<>]+$/.test(address) ? 'mailto:' + address : '';
    }
    return href && /^(?:(?:https?|mailto):|[^:/\\\s]+(?:[/?#]|$)|[#./?])/i.test(href) && !/[\u0000-\u0020\u007f]/.test(href) ? href : '';
  }

  // "Zeilenumbruch": a <br> at the caret, exactly as Shift+Enter makes it, as a step of its own.
  function lineBreak() {
    inputKind = 'cmd';
    planSplit('insertLineBreak', typedBeforeCaret());  // execCommand may not send beforeinput
    try { doc.execCommand('insertLineBreak'); } finally { inputKind = null; }
    return 'input';
  }

  // A new picture at `range`, with the size of the size step (wish W10): { width, height } in pixels, or
  // { percent } of the width. A size in percent is a style, which the shared writer keeps only for an element
  // marked like a copy; only exactly "width: N%" is marked so.
  function insertPicture(range, src, size) {
    const result = insertImage(env, range, { src, url: projectUrl(src), alt: '', width: size?.width ? String(size.width) : '' });
    const sel = doc.getSelection();
    const img = sel.anchorNode?.childNodes?.[sel.anchorOffset - 1];
    if (img && img.localName === 'img' && size) {
      if (size.height) img.setAttribute('height', String(size.height));
      if (size.percent) {
        const style = 'width: ' + size.percent + '%';
        if (PERCENT_WIDTH.test(style)) { img.setAttribute('style', style); info.set(img, { t: null, copy: true }); }
      }
    }
    return result;
  }

  // ---- a picture or a table as a whole (wishes W9, W12)

  // True if the selection of the page is exactly `el`.
  function selectsExactly(el) {
    const r = getRange(doc);
    if (!r || !el.parentNode || r.startContainer !== el.parentNode || r.endContainer !== el.parentNode) return false;
    const i = Array.prototype.indexOf.call(el.parentNode.childNodes, el);
    return r.startOffset === i && r.endOffset === i + 1;
  }
  function unpick() {
    if (picked) picked.removeAttribute(PICKED);
    picked = null;
  }
  // Chooses a picture or a table as a whole: it is selected and outlined, and its code is marked.
  function pick(el) {
    const repair = info.get(el)?.repair;
    if (!el.isConnected || !(repair ? shownCurrent() : current() && isEditableAt(el.parentNode))) return false;
    if (repair) { doc.defaultView.focus(); doc.body.focus({ preventScroll: true }); }
    unpick();
    picked = el;
    el.setAttribute(PICKED, '');
    const r = doc.createRange();
    r.selectNode(el);
    const sel = doc.getSelection();
    sel.removeAllRanges();
    sel.addRange(r);
    selection = capture();
    showSource();
    updateTools();
    return true;
  }

  // Takes a chosen picture or table out of the page, with the line break in front of it when it stands on a
  // line of its own (as commands.js does for rows), so no empty line stays in the code.
  function removePicked() {
    const el = picked;
    if (!el || !el.isConnected) return 'none';
    const blank = (n) => !!n && n.nodeType === 3 && !/[^ \t\n\f\r]/.test(n.data);
    const prev = el.previousSibling, next = el.nextSibling, parent = el.parentNode;
    if (blank(prev) && (blank(next) || !next)) {
      const inf = info.get(prev);
      if (inf && inf.t) inf.t.dropped = true;
      prev.remove();
    }
    unpick();
    el.remove();
    if (parent !== doc.body && !parent.textContent && !parent.querySelector(SEEN + ', br')) parent.append(doc.createElement('br'));
    return 'ok';
  }

  // Double click on a picture: "Bild einfügen" chooses another file for it; size, alt text and every other
  // attribute stay.
  function replacePicture(img) {
    if (!pick(img)) return;
    const repair = info.get(img)?.repair;
    if (repair) {
      const place = sourcePlace();
      actions.picture((src) => setSourceAttributes(repair.node, place, { src }), { size: false });
      return;
    }
    const saved = capture();
    actions.picture((src) => run(() => (img.isConnected ? changeImage(env, img, { src, url: projectUrl(src) }) : 'none'), saved), { size: false });
  }

  // ---- the place of the page in the code (wish W8)

  // Marks in the code what is marked in the page: a selection from its start to its end; a caret, a picture or
  // a table as the whole element around it. The focus stays in the page.
  function showSource() {
    if (!shownCurrent() || composing) return;
    const sel = doc.getSelection();
    if (!sel || !sel.rangeCount || !doc.body.contains(sel.anchorNode) || !doc.body.contains(sel.focusNode)) return;
    let range;
    if (picked) range = srcElementRange(info, doc.body, picked);
    else if (sel.isCollapsed) range = srcElementRange(info, doc.body, sel.anchorNode);
    else if (current()) {
      const a = srcOffsetOf(view, info, sel.anchorNode, sel.anchorOffset), b = srcOffsetOf(view, info, sel.focusNode, sel.focusOffset);
      range = [Math.min(a, b), Math.max(a, b)];
    }
    actions.markSource?.(range);
  }

  // ---- display zoom of the page (wish W2): a style of the edit frame, outside the body, so never in the code

  function applyZoom() {
    if (!doc) return;
    let st = doc.getElementById('se-zoom');
    if (zoom === 100) { st?.remove(); return; }
    if (!st) { st = doc.createElement('style'); st.id = 'se-zoom'; doc.head.prepend(st); }
    st.textContent = ':root:root:root { zoom: ' + zoom / 100 + '; }';
  }

  // One undo or redo step for the page: the caret goes to where the step changed the text, so the next action
  // (typing, "Bild einfügen") happens there.
  function historyStep(undo) {
    const before = editor.text;
    if (undo) editor.undo(); else editor.redo();
    const after = editor.text;
    if (after === before) { render(); return; }
    const n = Math.min(before.length, after.length);
    let i = 0;
    while (i < n && before.charCodeAt(i) === after.charCodeAt(i)) i++;
    let j = 0;
    while (j < n - i && before.charCodeAt(before.length - 1 - j) === after.charCodeAt(after.length - 1 - j)) j++;
    const pos = after.length - j;
    render([pos, pos]);
  }

  function historyKey(e) {
    if (!(e.ctrlKey || e.metaKey) || e.altKey || e.isComposing) return false;
    const key = e.key.toLowerCase();
    if (key !== 'z' && key !== 'y') return false;
    e.preventDefault();
    historyStep(!(key === 'y' || e.shiftKey));
    return true;
  }

  function wire() {
    if (frame.contentWindow?.location.href !== FRAME_URL || doc === frame.contentDocument) return;
    doc = frame.contentDocument;
    base = doc.createElement('base');
    doc.head.append(base);
    try { doc.execCommand('defaultParagraphSeparator', false, 'p'); } catch { /* browser default */ }
    applyZoom();
    // Ctrl+wheel in the page zooms the page (the wheel of a frame does not reach the interface)
    doc.addEventListener('wheel', (e) => {
      if (!e.ctrlKey) return;
      e.preventDefault();
      if (e.deltaY) actions.zoom?.('page', e.deltaY < 0 ? 1 : -1);
    }, { passive: false });
    doc.addEventListener('pointerdown', () => { actions.focused?.(); if (!shownCurrent()) render(); }, true);
    // A click below the page's content (the body is only as tall as its content, as in the browser) puts the
    // caret at the end of the page's text.
    doc.addEventListener('pointerdown', (e) => {
      if ((e.target !== doc.documentElement && e.target !== doc.body) || !current()) return;
      const lastBlock = tableTail?.previousElementSibling || doc.body.lastElementChild;
      if (lastBlock?.localName === 'table' && e.clientY >= lastBlock.getBoundingClientRect().bottom) {
        e.preventDefault();
        removeCaretPad();
        if (!tableTail) {
          tableTail = doc.createElement('p');
          lastBlock.after(tableTail);
        }
        doc.body.focus({ preventScroll: true });
        showCaretLine({ node: tableTail, offset: 0 }, info.get(lastBlock)?.t?.end ?? view.body.closeStart);
        return;
      }
      if (e.target !== doc.documentElement) return;
      e.preventDefault();
      // the end of the last text that is shown and can be edited (not a hidden paragraph, not a locked box)
      const walker = doc.createTreeWalker(doc.body, 4 /* NodeFilter.SHOW_TEXT */);
      const probe = doc.createRange();
      let last = null;
      for (let n = walker.nextNode(); n; n = walker.nextNode()) {
        if (!n.data.trim() || !isEditableAt(n)) continue;
        probe.selectNodeContents(n);
        if (probe.getClientRects().length) last = n;
      }
      const range = doc.createRange();
      if (last) range.setStart(last, last.data.length);
      else if (!doc.body.textContent.trim() && !doc.body.querySelector('img, [data-se-box]')) range.setStart(doc.body, doc.body.childNodes.length);
      else { actions.message('Klicke direkt in einen Text deiner Seite.', true); return; }
      range.collapse(true);
      doc.body.focus({ preventScroll: true });
      const sel = doc.getSelection();
      sel.removeAllRanges();
      sel.addRange(range);
    });
    doc.addEventListener('focusin', () => actions.focused?.());
    doc.addEventListener('beforeinput', (e) => {
      const type = e.inputType;
      if (!current()) { e.preventDefault(); if (!shownCurrent()) render(); return; }
      const range = getRange(doc);
      if (range && crossesOutside(range)) { e.preventDefault(); return; }
      if (type === 'historyUndo' || type === 'historyRedo') {
        e.preventDefault();
        historyStep(type === 'historyUndo');
      } else if (type.startsWith('format') || ['insertFromDrop', 'insertFromPaste', 'insertFromPasteAsQuotation', 'insertLink'].includes(type)) {
        e.preventDefault();
      } else if (type === 'insertParagraph' && secondEmptyParagraph()) {
        e.preventDefault();
        actions.message('Hier ist schon ein leerer Absatz. Schreib zuerst etwas hinein.');
      } else if (type === 'insertParagraph' && leaveInnerList()) {
        e.preventDefault();
      } else if (type === 'insertParagraph' || type === 'insertLineBreak') {
        const typed = typedBeforeCaret();  // before leaveLink moves the caret behind the link
        if (type === 'insertParagraph') { leaveLink(); planLeaveList(); }
        planSplit(type, typed);
      }
    });
    doc.addEventListener('input', (e) => {
      if (composing) return;
      if (e.inputType === 'insertParagraph') { dropEmptyLists(env); joinListSpace(); dropEmptyLinks(); unnestBlocks(); }
      if (e.inputType === 'insertParagraph' || e.inputType === 'insertLineBreak') {
        tidySplit(e.inputType);
        keepWrittenNbsp();
        dropBrowserBreakPad(e.inputType);
      }
      commit(inputKind || 'vis-type', TYPING.test(e.inputType));
      // a space typed in the page: Enter right after it may take it away (see planSplit)
      typedSpace = e.inputType === 'insertText' && (e.data === ' ' || e.data === NBSP) && current() ? { text: editor.text, at: srcCaret() } : null;
    });
    doc.addEventListener('compositionstart', () => { composing = true; });
    doc.addEventListener('compositionend', () => { composing = false; commit('vis-type', true); });
    doc.addEventListener('copy', (e) => copySelection(e, false));
    doc.addEventListener('cut', (e) => copySelection(e, true));
    doc.addEventListener('paste', pasteSelection);
    for (const event of ['dragover', 'drop', 'dragstart']) doc.addEventListener(event, (e) => e.preventDefault());
    doc.addEventListener('click', (e) => {
      if (e.target.closest('a, area, button, input, select')) e.preventDefault();
      // a click on a picture chooses it; a click on the frame of a table (not into a cell) chooses the table
      const t = e.target;
      const link = t.closest('a');
      if (t.localName === 'img') pick(t);
      else if (link && info.get(link)?.repair) pick(link);
      else if (['table', 'tbody', 'thead', 'tfoot', 'tr'].includes(t.localName)) { const table = t.closest('table'); if (table) pick(table); }
    });
    doc.addEventListener('dblclick', (e) => { if (e.target.localName === 'img' && shownCurrent()) { e.preventDefault(); replacePicture(e.target); } });
    doc.addEventListener('keydown', (e) => {
      if (historyKey(e) || actions.shortcut(e)) return;
      // Delete or Backspace with a chosen picture or table takes it out at once (undo brings it back)
      if ((e.key === 'Delete' || e.key === 'Backspace') && picked && !e.ctrlKey && !e.altKey && !e.metaKey && selectsExactly(picked)) {
        e.preventDefault();
        const repair = info.get(picked)?.repair;
        if (repair && shownCurrent()) removeRepair(repair, picked.localName === 'a');
        else run(() => removePicked());
        return;
      }
      if (e.key === 'Tab' && !e.ctrlKey && !e.altKey && !e.metaKey && stepCell(doc, e.shiftKey)) e.preventDefault();
      const inline = { b: 'bold', i: 'italic', u: 'underline' }[e.key.toLowerCase()];
      if (inline && (e.ctrlKey || e.metaKey) && !e.shiftKey && !e.altKey) {
        e.preventDefault();
        run(() => toggleInline(env, inline));
      }
    });
    doc.addEventListener('selectionchange', () => {
      if (picked && (!picked.isConnected || !selectsExactly(picked))) unpick();
      if (document.activeElement === frame) {
        selection = capture();
        showSource();
      }
      updateTools();
    });
    render();
  }

  frame.addEventListener('load', wire);
  wire();
  els.pageTitle.addEventListener('change', () => editTitle(keptTitle !== null));  // a kept title stays kept
  // Where the title cannot be written from here, the field is read-only from the start and says why.
  els.pageTitle.addEventListener('focus', () => {
    const writable = current() && titledSource((title ? title + ' ' : '') + 'x') !== null;
    els.pageTitle.readOnly = !writable;
    if (!writable && current()) actions.message('Den Titel dieser Seite kannst du nur links im HTML-Code im Tag <title> ändern.', true);
  });
  els.pageTitle.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') { e.preventDefault(); e.target.blur(); }
    else if (e.key === 'Escape') { e.preventDefault(); keptTitle = null; els.pageTitle.value = title; e.target.blur(); }  // back to the page's title
  });
  for (const button of buttons) {
    button.addEventListener('pointerdown', (e) => e.preventDefault());
    button.addEventListener('click', () => doCommand(button.dataset.edit, capture() || selection));
  }
  els.bColorMenu.addEventListener('pointerdown', () => { selection = capture() || selection; });

  // Applies a page-side edit that is still open: a title typed but not yet confirmed, or a composition
  // (IME or dead key) not yet finished. Called before every decision about saving or closing.
  // Returns false if an open edit could not be applied; the caller then stops and the edit is kept.
  function flush() {
    let ok = true;
    if (els.pageTitle.value.replace(/\s+/g, ' ').trim() !== title) ok = editTitle(true) && ok;
    if (composing) { composing = false; ok = commit('vis-type', true) && ok; }
    return ok;
  }

  return {
    get editing() { return editing; },
    get shown() { return shown; },
    // A title typed in the field and not yet taken into the code (see flush): unsaved text for the core's
    // question at logoff (BACKLOG.md, B-1).
    get titlePending() { return els.pageTitle.value.replace(/\s+/g, ' ').trim() !== title; },
    flush,
    history: historyStep,
    // Runs a toolbar command at the last place in the page (used by "Bild einfügen" in the header). Without a
    // valid place the picture goes to the end of the body (issue #52); this is decided before the file dialog.
    command(name) {
      doCommand(name, capture() || selection);
    },
    // A colour from the palette ('' removes the colour) at the last place in the page; it becomes the colour
    // of the "A" button.
    applyColor(value) {
      if (value) color = value;
      doCommand('color-' + (value ? 'set' : 'remove'), capture() || selection);
    },
    // Chooses the table with the caret as a whole ("Tabelle markieren"); Delete then takes it out.
    pickTable() {
      const at = current() && tableAt(doc);
      if (!at) { actions.message('Klicke zuerst in eine Tabelle deiner Seite.', true); return; }
      doc.defaultView.focus();
      doc.body.focus({ preventScroll: true });
      pick(at.table);
      actions.message('Die Tabelle ist markiert. Mit Entf löschst du sie; Rückgängig holt sie zurück.');
    },
    get inTable() { return editing && !!tableAt(doc); },
    setZoom(percent) { zoom = percent; applyZoom(); },
    disable() { failed = true; render(); },
    refresh() { render(); },
    schedule() { clearTimeout(timer); timer = setTimeout(render, 200); },
  };
}
