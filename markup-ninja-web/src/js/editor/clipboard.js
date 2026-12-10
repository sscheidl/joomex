import { decodeText } from './shared/project.js';
import { tokenize } from './shared/tokenizer.js';
import { patchAttrs } from './shared/util.js';

const TYPE = 'application/x-markup-ninja-selection';
// markup-ninja-web: a reserved name (RFC 2606 .invalid); used only to compute addresses, never requested.
const ROOT = 'https://projekt.invalid/clipboard-project/';
const pageUrl = (page) => new URL(page.split('/').map(encodeURIComponent).join('/'), ROOT);

function addressForPage(value, from, to) {
  if (!value.trim() || /^\s*(?:[a-z][a-z0-9+.-]*:|[\\/])/i.test(value)) return value;
  let target;
  try {
    target = new URL(value, from);
    if (!target.href.startsWith(ROOT) || target.href === new URL(value, to).href) return value;
  } catch { return value; }
  const file = target.pathname.split('/'), dirs = to.pathname.split('/').slice(0, -1);
  let shared = 0;
  while (shared < dirs.length && shared < file.length - 1 && dirs[shared] === file[shared]) shared++;
  let relative = '../'.repeat(dirs.length - shared) + file.slice(shared).join('/');
  if (!relative || /^[^/]*:/.test(relative)) relative = './' + relative;
  return relative + target.href.slice(target.origin.length + target.pathname.length);
}

function rebase(html, sourcePage, destinationPage) {
  const from = pageUrl(sourcePage), to = pageUrl(destinationPage);
  let at = 0, out = '';
  for (const token of tokenize(html)) {
    if (token.type !== 'start') continue;
    const name = token.name === 'a' ? 'href' : token.name === 'img' ? 'src' : '';
    if (!name) continue;
    for (let i = 0; i < token.attrs.length; i += 4) {
      const [start, end, valueAt, valueEnd] = token.attrs.slice(i, i + 4);
      if (html.slice(start, end).toLowerCase() !== name) continue;
      if (valueAt < 0) break;
      const quoted = html[valueAt] === '"' || html[valueAt] === "'";
      const value = decodeText(html.slice(valueAt + Number(quoted), valueEnd - Number(quoted)));
      const address = addressForPage(value, from, to);
      if (address !== value) {
        out += html.slice(at, token.nameEnd) + patchAttrs(html, token.nameEnd, token.end, token.attrs, { [name]: address }, decodeText);
        at = token.end;
      }
      break;
    }
  }
  return out + html.slice(at);
}

export function createPageClipboard() {
  let copied;
  return {
    write(data, item) {
      if (!data) return false;
      const key = crypto.randomUUID();
      data.setData('text/plain', item.text);
      data.setData(TYPE, key);
      if (data.getData(TYPE) !== key) return false;
      copied = { ...item, key };
      return true;
    },
    read(data, page, project) {
      if (!copied || data?.getData(TYPE) !== copied.key) return null;
      const { kind, html, page: sourcePage } = copied;
      return { kind, html: project === copied.project && page !== sourcePage ? rebase(html, sourcePage, page) : html };
    },
  };
}
