// Start check of Markup Ninja for the browser (markup-ninja-web). A plain (classic) script that runs before the
// program's modules and needs none of them. If the program has not reported its start (the attribute
// data-mn-started on <html>, set at the end of app.js) shortly after the page has loaded, it shows on the page
// itself what the browser reported: files that did not load, rules that blocked a file, errors of the program. On a
// tablet there is no developer console, so this is the only way to see why the program did not start.
//
// It also adds crypto.randomUUID where an older browser lacks it (Safari before 15.4); the shared editor modules use it.
//
// It reads and keeps no pupil data and sends nothing anywhere. tools/build.mjs fills in FILES (the program's module
// files) and VERSION.
(function () {
  'use strict';
  var FILES = [];
  var VERSION = '';
  var root = document.documentElement;
  var problems = [];
  var probing = false;

  if (window.crypto && typeof crypto.getRandomValues === 'function' && typeof crypto.randomUUID !== 'function') {
    crypto.randomUUID = function () {
      var b = crypto.getRandomValues(new Uint8Array(16));
      b[6] = (b[6] & 0x0f) | 0x40;
      b[8] = (b[8] & 0x3f) | 0x80;
      var h = [];
      for (var i = 0; i < 16; i++) h.push((b[i] + 0x100).toString(16).slice(1));
      return h.slice(0, 4).join('') + '-' + h.slice(4, 6).join('') + '-' + h.slice(6, 8).join('') + '-' + h.slice(8, 10).join('') + '-' + h.slice(10).join('');
    };
  }

  var started = function () { return root.hasAttribute('data-mn-started'); };
  // An address as short as possible: relative to the package where it is inside it, else host and path (no query).
  var base = location.href.replace(/[?#].*$/, '').replace(/[^/]*$/, '');
  function short(url) {
    if (!url) return '?';
    try {
      var u = new URL(url, location.href);
      var plain = u.origin + u.pathname;
      return plain.indexOf(base) === 0 ? plain.slice(base.length) : (u.protocol === 'http:' || u.protocol === 'https:' ? u.host + u.pathname : String(url).slice(0, 60));
    } catch (e) { return String(url).slice(0, 60); }
  }
  function note(text) { if (problems.length < 20 && problems.indexOf(text) < 0) problems.push(text); }

  document.addEventListener('securitypolicyviolation', function (e) {
    if (started()) return;
    note('Von einer Sicherheitsregel blockiert (' + (e.effectiveDirective || e.violatedDirective || '?') + '): ' + short(e.blockedURI));
  });
  window.addEventListener('error', function (e) {
    if (started()) return;
    var t = e.target;
    if (t && t !== window && t.nodeType === 1) {
      if (!probing) note('Datei nicht geladen: ' + short(t.src || t.href));
      return;
    }
    note('Fehler im Programm: ' + (e.message || '?') + (e.filename ? ' (' + short(e.filename) + ', Zeile ' + e.lineno + ')' : ''));
  }, true);
  window.addEventListener('unhandledrejection', function (e) {
    if (started()) return;
    var r = e.reason;
    note('Fehler im Programm: ' + (r && r.message ? r.message : String(r)));
  });

  // Loads every module file on its own (as the program does) and returns those the browser refused. A file that
  // loaded already is not run again (modules run once per page).
  function probe(done) {
    var failed = [], left = FILES.length, finished = false;
    var end = function () { if (!finished) { finished = true; probing = false; done(failed); } };
    if (!left || !('noModule' in document.createElement('script'))) return end();
    probing = true;
    setTimeout(end, 6000);
    FILES.forEach(function (f) {
      var s = document.createElement('script');
      s.type = 'module';
      s.src = f;
      s.onload = function () { s.remove(); if (--left === 0) end(); };
      s.onerror = function () { s.remove(); failed.push(f); if (--left === 0) end(); };
      document.head.appendChild(s);
    });
  }

  function add(parent, tag, text, cls) {
    var el = document.createElement(tag);
    if (text) el.textContent = text;
    if (cls) el.className = cls;
    parent.appendChild(el);
    return el;
  }

  function show(failed) {
    if (started() || document.getElementById('startProblem')) return;
    var box = document.createElement('section');
    box.id = 'startProblem';
    box.setAttribute('role', 'alert');
    add(box, 'h2', 'Markup Ninja konnte nicht starten');
    add(box, 'p', 'Bitte mache ein Bildschirmfoto von diesem Hinweis und gib es deiner Lehrkraft.');
    var list = add(box, 'ul');
    if (!('noModule' in document.createElement('script'))) add(list, 'li', 'Dieser Browser kann die Programmdateien nicht ausführen (zu alt).');
    if (typeof HTMLDialogElement !== 'function' || typeof HTMLDialogElement.prototype.showModal !== 'function') {
      add(list, 'li', 'Dieser Browser ist zu alt: Markup Ninja braucht mindestens Safari 15.4 (iPadOS 15.4), Chrome, Edge oder Firefox in einer aktuellen Version.');
    }
    for (var i = 0; i < problems.length; i++) add(list, 'li', problems[i]);
    if (failed.length && failed.length === FILES.length) {
      add(list, 'li', 'Keine einzige Programmdatei (.js) ließ sich laden. Vermutlich liefert die Lernplattform diese Dateien nicht als JavaScript aus oder leitet sie an eine andere Adresse um.');
    } else if (failed.length) {
      add(list, 'li', 'Diese Programmdateien ließen sich nicht laden: ' + failed.join(', '));
    } else if (FILES.length) {
      add(list, 'li', 'Alle Programmdateien ließen sich einzeln laden.');
    }
    if (!list.firstChild) add(list, 'li', 'Der Browser hat keinen Fehler gemeldet, aber das Programm hat nicht gestartet.');
    var facts = add(box, 'p', '', 'facts');
    var scripts = 0;
    try {
      var entries = performance.getEntriesByType('resource');
      for (var j = 0; j < entries.length; j++) if (/\.js$/.test(entries[j].name.replace(/[?#].*$/, ''))) scripts++;
    } catch (e) { scripts = -1; }
    var framed = false;
    try { framed = window.top !== window; } catch (e) { framed = true; }
    facts.textContent = 'Markup Ninja ' + (VERSION || '?') + ' · Adresse: ' + location.host + ' · eingebettet: ' + (framed ? 'ja' : 'nein') +
      ' · Skriptdateien geladen: ' + (scripts < 0 ? '?' : scripts) + ' · Browser: ' + navigator.userAgent;
    document.body.appendChild(box);
  }

  window.addEventListener('load', function () {
    setTimeout(function () { if (!started()) probe(show); }, 1500);
  });
})();
