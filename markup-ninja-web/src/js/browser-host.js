// What the Windows core did for the interface and a browser has to do differently (markup-ninja-web): choosing a
// file with the browser's own file dialog, and handing a ZIP over as a download. A narrow adapter with plain calls;
// it keeps no pupil data.

// Opens the file dialog of the browser. Must run inside the click (or tap) that asked for it; browsers, Safari above
// all, refuse a file dialog without that. Resolves with the chosen File, or null when the dialog was cancelled (where
// the browser reports it). Returns null at once when there is no user action to open it from (the caller then shows
// a button that opens the dialog itself, see chooseFile in app.js).
export function pickFile(accept) {
  if (navigator.userActivation && !navigator.userActivation.isActive) return null;
  return new Promise((resolve) => {
    const input = document.createElement('input');
    input.type = 'file';
    input.accept = accept;
    input.hidden = true;
    document.body.append(input);
    let done = false;
    const finish = (file) => { if (done) return; done = true; input.remove(); resolve(file); };
    input.addEventListener('change', () => finish(input.files && input.files[0] ? input.files[0] : null));
    input.addEventListener('cancel', () => finish(null));
    input.click();
  });
}

// Hands `bytes` to the browser as a download named `name`. A download that started does not prove that the file
// was saved on the device (the pupil may cancel the browser's own question), so the caller says "erstellt", not
// "gespeichert". Returns { ok: true } or { ok: false, message }.
export function download(bytes, name, type) {
  let url = '';
  try {
    url = URL.createObjectURL(new Blob([bytes], { type }));
    const a = document.createElement('a');
    a.href = url;
    a.download = name;
    a.rel = 'noopener';
    a.hidden = true;
    document.body.append(a);
    a.click();
    a.remove();
    // the browser reads the blob when the download starts; it is released later, not at once (Safari needs time)
    setTimeout(() => URL.revokeObjectURL(url), 60000);
    return { ok: true };
  } catch (e) {
    if (url) URL.revokeObjectURL(url);
    return { ok: false, message: String(e && e.message || e) };
  }
}

// A file name for the download: letters, digits, "-", "_" and spaces of the project name.
export function downloadName(project) {
  const stem = String(project || 'projekt').normalize('NFC').replace(/[^\p{L}\p{N} _-]+/gu, '').replace(/\s+/g, ' ').trim().slice(0, 60) || 'projekt';
  return stem + '.zip';
}
