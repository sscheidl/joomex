// Where an assisted insertion ("Bild einfügen", "Link einfügen", "Tabelle einfügen", "Zeilenumbruch", pasting a
// picture or link from the editor's clipboard) may put its markup in the code (issue #52).
//
// Pupils may write any HTML by hand, also HTML in the wrong place; that stays allowed and is never repaired here.
// A command of the editor, however, never puts new markup outside the <body> of the code: it uses the place the
// pupil chose when that place lies in the content of the body, and otherwise the end of the body, right before
// </body>, with the indentation of the body's content. If the code has no unambiguous body (see bodyBounds),
// nothing is inserted and the caller tells the pupil.
//
// Only the code is looked at, never the page the browser built from it: the browser moves misplaced markup into
// its body, so its page proves nothing about a place in the code. No DOM: unit-tested in Node.
import { tokenize, LITERAL_TEXT, RCDATA_TEXT } from './shared/tokenizer.js';
import { locateBody, parseHtml } from './shared/tree.js';
import { escapeAttr, escapeText } from './shared/util.js';

// The content of the body: { start, closeStart, tokens, implied } with `start` where the content of the body begins
// and `closeStart` where it ends, or null if the code has no unambiguous body.
// * Exactly one <body …> and exactly one </body> after it (tags inside comments, scripts and styles do not count):
//   the content between them.
// * Neither a <body> nor a </body> tag (valid HTML, the browser implies the body): the content the editor's own
//   parser places into the implied body (tree.js, locateBody): from the first node after the head's content to
//   </html> or the end of the text. `implied` is true.
// * Anything else (only one of the two tags, one of them twice, </body> first): null.
export function bodyBounds(src, tokens = tokenize(src)) {
  let open = null, close = null, opens = 0, closes = 0;
  for (const t of tokens) {
    if (t.name !== 'body') continue;
    if (t.type === 'start') { opens++; open = t; } else if (t.type === 'end') { closes++; close = t; }
  }
  if (opens === 0 && closes === 0) {
    const body = locateBody(parseHtml(src, false, tokens).root, src);
    return body.virtual ? { start: body.tagEnd, closeStart: body.closeStart, tokens, implied: true } : null;
  }
  if (opens !== 1 || closes !== 1 || open.end > close.start) return null;
  return { start: open.end, closeStart: close.start, tokens, implied: false };
}

const RAW = (name) => LITERAL_TEXT.has(name) || RCDATA_TEXT.has(name) || name === 'plaintext';

// True if text inserted at `p` would stand in the content of the body as markup of its own: not inside a tag, a
// comment or a doctype, not in the text of a script, style, textarea or title, not inside a character reference.
function goodAt(src, bounds, p) {
  if (!Number.isInteger(p) || p < bounds.start || p > bounds.closeStart) return false;
  for (const t of bounds.tokens) {
    if (t.start > p) break;
    if (t.type === 'text' && t.raw) { if (p >= t.start && p <= t.end) return false; continue; }
    if (t.end === p && t.type === 'start' && RAW(t.name)) return false;   // an empty <script></script> and the like
    if (p > t.start && p < t.end) {
      if (t.type !== 'text') return false;
      // inside "&amp;" or "&#228;"
      const back = /&[A-Za-z0-9#]*$/.exec(src.slice(Math.max(t.start, p - 40), p));
      if (back && /^[A-Za-z0-9]*;/.test(src.slice(p, Math.min(t.end, p + 40)))) return false;
    }
  }
  return true;
}

// True if [a, b] of the code is a place in the content of the body (a caret if a === b).
export function validPlace(src, bounds, a, b = a) {
  return !!bounds && a <= b && goodAt(src, bounds, a) && goodAt(src, bounds, b);
}

const leading = (line) => /^[ \t]*/.exec(line)[0];

// The text to insert at the end of the body (right before </body>; with an implied body before </html> or at the
// end of the text) for `markup` (lines separated by '\n'): { at, text, map } where `map(i)`
// is the place in `text` of index `i` of the markup. If </body> stands on a line of its own, the markup goes on
// new lines in front of it, indented like the body's content (the least indented line that begins with a tag),
// or one step deeper than </body> if the body is empty. Otherwise it goes directly in front of </body>.
export function bodyEndInsert(src, bounds, markup) {
  const at = bounds.closeStart;
  const lineStart = src.lastIndexOf('\n', at - 1) + 1;
  const before = src.slice(lineStart, at);
  const lines = markup.split('\n').length;
  if (lineStart > bounds.start && !/[^ \t]/.test(before)) {
    let indent = null;
    // the lines of the content; the line of a <body> tag is its own, not the content's
    const first = bounds.implied ? src.lastIndexOf('\n', bounds.start - 1) : src.indexOf('\n', bounds.start);
    if (first < lineStart) {
      for (const line of src.slice(first + 1, lineStart).split('\n')) {
        const lead = leading(line);
        if (line[lead.length] === '<' && (indent === null || lead.length < indent.length)) indent = lead;
      }
    }
    if (indent === null) indent = before + (/\t/.test(before) ? '\t' : '  ');
    const text = indent + markup.split('\n').join('\n' + indent) + '\n';
    const map = (i) => indent.length + i + indent.length * (markup.slice(0, i).split('\n').length - 1);
    return { at: lineStart, text, map, lines };
  }
  const indent = leading(src.slice(lineStart, at));
  return { at, text: markup.split('\n').join('\n' + indent), map: (i) => i + indent.length * (markup.slice(0, i).split('\n').length - 1), lines };
}

// Where to put `markup` for the place [a, b] the pupil chose (null or a place outside the body: none):
// { at, end, text, map, fallback } — replace [at, end) of the code with `text`; or null if the code has no
// unambiguous body.
export function placeFor(src, place, markup) {
  const bounds = bodyBounds(src);
  if (!bounds) return null;
  if (place && validPlace(src, bounds, place[0], place[1])) return { at: place[0], end: place[1], text: markup, map: (i) => i, fallback: false };
  const ins = bodyEndInsert(src, bounds, markup);
  return { at: ins.at, end: ins.at, text: ins.text, map: ins.map, fallback: true };
}

// What the pupil reads when nothing could be inserted, and when the end of the body was used.
export const NO_BODY = 'Nichts eingefügt: Im HTML-Code ist nicht klar, wo <body> … </body> ist. Prüfe diese beiden Tags.';
export const AT_BODY_END = 'Am Ende deiner Seite eingefügt, weil keine Stelle in der Seite gewählt war.';

// ---- the markup an insertion writes into the code

// A picture with the size of the size step: width and height in pixels as attributes, a width in percent as style.
export function pictureTag(src, size) {
  let tag = '<img src="' + escapeAttr(src) + '" alt=""';
  if (size?.width) tag += ' width="' + size.width + '"';
  if (size?.height) tag += ' height="' + size.height + '"';
  if (size?.percent) tag += ' style="width: ' + size.percent + '%"';
  return tag + '>';
}

// A new link whose text is its address, as "Link einfügen" makes it at a caret.
export function linkTag(href, newTab) {
  return '<a href="' + escapeAttr(href) + '"' + (newTab ? ' target="_blank"' : '') + '>' + escapeText(href) + '</a>';
}

// A new table with empty cells; `caret`: the index inside the first cell.
export function tableMarkup(rows, cols, head, border) {
  const lines = ['<table' + (border ? ' border="1"' : '') + '>'];
  for (let r = 0; r < rows; r++) {
    const cell = head && r === 0 ? 'th' : 'td';
    lines.push('  <tr>');
    for (let c = 0; c < cols; c++) lines.push('    <' + cell + '></' + cell + '>');
    lines.push('  </tr>');
  }
  lines.push('</table>');
  const markup = lines.join('\n');
  return { markup, caret: markup.indexOf('></t') + 1 };
}
