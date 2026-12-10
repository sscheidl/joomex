// SCORM 1.2 run-time adapter (markup-ninja-web): finding the LMS, starting the session, and reporting a completion
// the pupil confirmed. Nothing else: no score, no time, no suspend data, no pupil data is read or written. The
// adapter knows nothing about the editor; the interface calls it.
//
// Return values of the LMS are SCORM strings: only the string "true" counts as success ("false" is a non-empty
// string and would be truthy in JavaScript).

const MAX_PARENTS = 12;
const STATUSES = ['passed', 'completed', 'failed', 'incomplete', 'browsed', 'not attempted'];

function apiOf(win) {
  try {
    const api = win && win.API;
    return api && typeof api.LMSInitialize === 'function' && typeof api.LMSFinish === 'function' ? api : null;
  } catch { return null; }  // another origin: not readable
}

function parentOf(win) {
  try { const p = win.parent; return p && p !== win ? p : null; } catch { return null; }
}

// Looks for the SCORM 1.2 object `API` in this window and its parents, then in the opener and its parents. Bounded,
// no loop: every window is looked at once at most.
export function findApi(start) {
  const seen = new Set();
  const climb = (win) => {
    for (let i = 0, w = win; w && i <= MAX_PARENTS && !seen.has(w); i++, w = parentOf(w)) {
      seen.add(w);
      const api = apiOf(w);
      if (api) return api;
    }
    return null;
  };
  let found = climb(start);
  if (found) return found;
  const openers = [];
  try { if (start.opener) openers.push(start.opener); } catch { /* not readable */ }
  try { if (start.top && start.top.opener) openers.push(start.top.opener); } catch { /* not readable */ }
  for (const o of openers) { found = climb(o); if (found) return found; }
  return null;
}

// state: 'none' (no LMS), 'ready' (session started), 'failed' (could not start), 'finished' (LMSFinish was called).
export function createScorm(win = globalThis.window) {
  const api = win ? findApi(win) : null;
  let state = api ? 'found' : 'none';
  let status = '';
  let problem = null;

  let threw = false;  // a call of the API threw (not a SCORM answer at all)
  const call = (name, ...args) => {
    try { return String(api[name](...args)); } catch { threw = true; return 'false'; }
  };
  // The error of the last call, for the message to the pupil (codes and the LMS's own texts only).
  const lastError = (step) => {
    const code = call('LMSGetLastError');
    let text = '', diagnostic = '';
    if (code && code !== '0' && code !== 'false') {
      text = call('LMSGetErrorString', code);
      diagnostic = call('LMSGetDiagnostic', code);
    }
    return { step, code: code === 'false' ? '' : code, text: text === 'false' ? '' : text, diagnostic: diagnostic === 'false' ? '' : diagnostic };
  };
  const ok = (value) => value === 'true';

  return {
    get available() { return !!api; },
    get state() { return state; },
    get status() { return status; },
    get problem() { return problem; },

    // LMSInitialize once per session. A new attempt becomes "incomplete"; a status that is set already (also
    // "completed" or "passed") or that could not be read is never changed here.
    start() {
      if (!api) return { ok: false, reason: 'none' };
      if (state !== 'found') return { ok: state === 'ready', status };
      if (!ok(call('LMSInitialize', ''))) {
        state = 'failed';
        problem = lastError('initialize');
        return { ok: false, reason: 'initialize', problem };
      }
      state = 'ready';
      // A status counts as read only if neither call threw, the LMS reports the error code "0", and the value is a
      // SCORM 1.2 status (or empty). Anything else is unknown, not new: nothing is written then, so a completion the
      // LMS already holds is never set back to "incomplete".
      threw = false;
      const value = call('LMSGetValue', 'cmi.core.lesson_status');
      const readError = lastError('read');
      if (threw || readError.code !== '0' || !(value === '' || STATUSES.includes(value))) {
        problem = readError;
        status = '';
        return { ok: true, status };
      }
      status = value;
      if (status === '' || status === 'not attempted') {
        if (ok(call('LMSSetValue', 'cmi.core.lesson_status', 'incomplete')) && ok(call('LMSCommit', ''))) status = 'incomplete';
        else problem = lastError('incomplete');
      }
      return { ok: true, status };
    },

    // The completion the pupil confirmed: completed, commit, and one call of LMSFinish. If setting or committing
    // fails, the session stays open and the pupil may try again; LMSFinish is then not called. LMSFinish itself is
    // tried exactly once.
    complete() {
      if (state !== 'ready') return { ok: false, reason: state };
      if (!ok(call('LMSSetValue', 'cmi.core.lesson_status', 'completed'))) { problem = lastError('status'); return { ok: false, reason: 'status', problem }; }
      call('LMSSetValue', 'cmi.core.exit', '');
      if (!ok(call('LMSCommit', ''))) { problem = lastError('commit'); return { ok: false, reason: 'commit', problem }; }
      state = 'finished';
      if (!ok(call('LMSFinish', ''))) { problem = lastError('finish'); return { ok: false, reason: 'finish', problem }; }
      status = 'completed';
      return { ok: true };
    },

    // Best effort when the page is really left (pagehide that does not keep the page): the attempt is kept open
    // for later ("suspend") and the session is closed. It reports no completion. Not called for a page that only
    // goes to the background.
    leave() {
      if (state !== 'ready') return false;
      state = 'finished';
      call('LMSSetValue', 'cmi.core.exit', 'suspend');
      call('LMSCommit', '');
      return ok(call('LMSFinish', ''));
    },
  };
}
