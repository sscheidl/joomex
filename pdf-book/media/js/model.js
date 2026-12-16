export const LIMITS = Object.freeze({bytes: 32 * 1024 * 1024, pixels: 2400000, dimension: 4096, pages: 1000, cache: 6,
  imagePixels: 16000000, responseTimeout: 20000, idleTimeout: 20000, parseTimeout: 30000});

/** Errors with a stable code; the interface only ever shows the fixed German texts from MESSAGES. */
export class ViewerError extends Error {
  constructor(code, cause) { super(code, cause ? {cause} : undefined); this.name = 'ViewerError'; this.code = code; }
}
export const MESSAGES = Object.freeze({
  'invalid-path': 'Ungültiger PDF-Pfad.',
  foreign: 'Nur PDFs aus öffentlichen Verzeichnissen dieser Website können angezeigt werden.',
  unreachable: 'Die PDF-Datei ist nicht erreichbar.',
  network: 'Die PDF-Datei konnte nicht geladen werden. Bitte später erneut versuchen.',
  timeout: 'Die PDF-Datei lädt zu langsam. Bitte später erneut versuchen oder das PDF direkt öffnen.',
  'too-large': 'PDF ist größer als 32 MB.',
  'not-pdf': 'Die Datei ist kein PDF.',
  'too-many-pages': 'Das PDF enthält mehr als 1000 Seiten.',
  password: 'Dieses PDF ist passwortgeschützt.',
  invalid: 'Die PDF-Datei ist beschädigt oder ungültig.',
  closed: 'Ansicht geschlossen.',
  render: 'Die Seite konnte nicht dargestellt werden.',
  config: 'Ungültige PDF-Konfiguration.',
  generic: 'Das PDF konnte nicht angezeigt werden.',
});
// Exception class names of the shipped PDF.js 6.5.438 (checked against vendor/pdfjs/build/pdf.js by tests/model.test.mjs).
export const PDFJS_ERRORS = Object.freeze({PasswordException: 'password', InvalidPDFException: 'invalid', FormatError: 'invalid',
  ResponseException: 'unreachable'});
export function messageFor(error) {
  const code = error instanceof ViewerError ? error.code : PDFJS_ERRORS[error?.name] || 'generic';
  return MESSAGES[code] || MESSAGES.generic;
}

// Top-level directories of a Joomla installation that never hold public documents. Same list as in Source.php.
const SYSTEM_DIRECTORIES = ['administrator', 'api', 'bin', 'cache', 'cli', 'components', 'includes', 'installation',
  'language', 'layouts', 'libraries', 'logs', 'media', 'modules', 'plugins', 'templates', 'tmp'];

/** Whether a top-level directory may hold public PDFs. Same rule as Source::isPublicDirectory() in PHP (tests/directory-vectors.json). */
export function publicDirectory(name) {
  return typeof name === 'string' && name.length <= 255 && /^[A-Za-z0-9_][A-Za-z0-9_-]*$/.test(name) && !SYSTEM_DIRECTORIES.includes(name.toLowerCase());
}

/**
 * Address of a PDF in a public directory below the base (the Joomla root). pageOrigin: origin of the page; the base
 * comes from the markup, so without this check it could name a foreign site.
 */
export function safePdfUrl(source, base, pageOrigin = undefined) {
  if (typeof source !== 'string' || source.length > 2048 || /[\\\x00-\x20\x7f]/.test(source) || source.startsWith('//')) throw new ViewerError('invalid-path');
  let decoded;
  try { decoded = decodeURIComponent(source); } catch { throw new ViewerError('invalid-path'); }
  // Encoded spaces (%20) are allowed; every other control character stays forbidden.
  if (/[\\\x00-\x1f\x7f%?#]/.test(decoded) || decoded.split('/').some(p => p === '.' || p === '..')) throw new ViewerError('invalid-path');
  const root = new URL('.', base);
  if (pageOrigin !== undefined && root.origin !== pageOrigin) throw new ViewerError('foreign');
  const url = new URL(source, base);
  if (!['http:', 'https:'].includes(url.protocol) || url.origin !== root.origin || url.username || url.password || url.search || url.hash || !url.pathname.startsWith(root.pathname) || !/\.pdf$/i.test(url.pathname)) throw new ViewerError('foreign');
  // The raw path decides: an encoded separator or letter in the directory name never matches publicDirectory().
  const [directory, ...rest] = url.pathname.slice(root.pathname.length).split('/');
  if (!rest.length || !publicDirectory(directory)) throw new ViewerError('foreign');
  return url.href;
}

export function safeLink(value) {
  try {
    const url = new URL(value);
    return ['https:', 'http:', 'mailto:'].includes(url.protocol) && !url.username && !url.password ? url.href : null;
  } catch { return null; }
}

export function spreadFor(page, count, single = false, rtl = false) {
  page = Math.max(1, Math.min(count, Math.trunc(Number(page)) || 1));
  if (single) return [page];
  const left = page === 1 ? 0 : page - (page % 2);
  const pair = [left, left + 1].map(n => n > 0 && n <= count ? n : 0);
  return rtl ? pair.reverse() : pair;
}

export function nextPage(page, count, single, delta) {
  if (single) return Math.max(1, Math.min(count, page + delta));
  const base = page === 1 ? 0 : page - (page % 2);
  return Math.max(1, Math.min(count, base + delta * 2));
}

/** "Seite 5" for one visible page, "Seiten 4–5" for two. */
export function statusText(numbers) {
  const visible = numbers.filter(Boolean);
  return visible.length === 1 ? `Seite ${visible[0]}` : `Seiten ${visible.join('–')}`;
}

/** Page-mode switch: auto → single → double → auto. */
export function nextMode(mode) {
  return {auto: 'single', single: 'double', double: 'auto'}[mode] || 'auto';
}

export function renderDimensions(width, height, desiredWidth) {
  if (![width, height, desiredWidth].every(v => Number.isFinite(v) && v > 0)) throw new Error('Ungültige Seitengröße.');
  const scale = Math.min(desiredWidth / width, Math.sqrt(LIMITS.pixels / (width * height)), LIMITS.dimension / width, LIMITS.dimension / height);
  return {scale, width: Math.max(1, Math.floor(width * scale)), height: Math.max(1, Math.floor(height * scale))};
}

/** White page-slot canvas, bounded before allocation by both render and GPU budgets. */
export function letterboxDimensions(width, height, ratio, textureLimit = LIMITS.dimension) {
  if (![width, height, ratio, textureLimit].every(v => Number.isFinite(v) && v > 0)) throw new Error('Ungültige Seitengröße.');
  const cap = Math.max(1, Math.floor(Math.min(LIMITS.dimension, textureLimit)));
  // Calculate within the cap instead of allocating width/ratio first: extreme
  // aspect ratios can otherwise create an unbounded intermediate canvas.
  const h = Math.min(Math.max(height, width / ratio), cap, cap / ratio, Math.sqrt(LIMITS.pixels / ratio));
  return {width: Math.max(1, Math.min(cap, Math.floor(h * ratio))), height: Math.max(1, Math.min(cap, Math.floor(h)))};
}

/**
 * Integer setting within [min, max]. Same rule as the dispatcher (PHP), checked against the shared vectors in
 * tests/numeric-vectors.json (N18-5): a finite number, or a string of decimal digits with an optional sign, fraction
 * and surrounding ASCII whitespace, is rounded half away from zero and clamped (0 is a valid value); anything else (empty,
 * hexadecimal, exponent notation, text) gives the default.
 */
export const setting = (value, min, max, fallback) => {
  const n = typeof value === 'number' ? value : typeof value === 'string' && /^[\x09-\x0d\x20]*[+-]?[0-9]+(\.[0-9]+)?[\x09-\x0d\x20]*$/.test(value) ? Number(value) : NaN;
  return Number.isFinite(n) ? Math.max(min, Math.min(max, Math.sign(n) * Math.round(Math.abs(n)))) : fallback;
};

export function normalizeConfig(data = {}) {
  return {
    src: String(data.src || ''), title: String(data.title || 'PDF-Flipbook').slice(0, 200),
    // The module passes a root-relative base; resolving it against the page keeps origin and scheme equal to the page.
    base: new URL(String(data.base || '.'), location.href).href, fill: data.fill === true,
    mode: ['single', 'double', 'auto'].includes(data.mode) ? data.mode : 'auto',
    direction: data.direction === 'rtl' ? 'rtl' : 'ltr',
    duration: setting(data.duration, 150, 1800, 800),
    download: data.download !== false, renderer: ['flat', 'slide', 'flip', 'fade'].includes(data.renderer) ? data.renderer : 'webgl',
    // Look of the 3D turn, as set in the back end: curvature 0–100, shadow density 0–60 %, softness and width 0–100.
    curvature: setting(data.curvature, 0, 100, 50), shadowDensity: setting(data.shadowDensity, 0, 60, 22),
    shadowSoftness: setting(data.shadowSoftness, 0, 100, 50), shadowWidth: setting(data.shadowWidth, 0, 100, 50),
    flipAxis: ['horizontal', 'vertical'].includes(data.flipAxis) ? data.flipAxis : 'auto',
    height: setting(data.height, 320, 1000, 500), autoHeight: data.autoHeight === true,
    // Cinema mode = heading and toolbar off; navigation by click, swipe and arrow keys stays.
    showHeading: data.showHeading !== false, showToolbar: data.showToolbar !== false, showFrame: data.showFrame !== false, sound: data.sound === true,
    autoplay: data.autoplay === true, autoplayInterval: setting(data.autoplayInterval, 1, 60, 3), autoplayLoop: data.autoplayLoop === true,
    background: /^#[a-f0-9]{6}$/i.test(data.background) ? data.background : '#f2f2f2',
  };
}
