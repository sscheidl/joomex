// A MOCK of a SCORM 1.2 learning platform's run-time API for the browser tests of markup-ninja-web. It is strict:
// it checks the parameters (the empty string where SCORM 1.2 asks for it), the order (nothing before LMSInitialize,
// nothing after LMSFinish), the vocabulary of cmi.core.lesson_status and cmi.core.exit, read-only and write-only
// elements, and it can be told to fail. It records every call in window.__lmsCalls and the data in window.__lmsData
// (`committed` holds what the last successful LMSCommit or LMSFinish would have stored). It is not Moodle or Mebis.
(function () {
  const opts = window.__lmsOptions || {};
  const fail = opts.fail || {};
  const calls = (window.__lmsCalls = []);
  const data = (window.__lmsData = {
    values: {
      'cmi.core.lesson_status': opts.status === undefined ? 'not attempted' : opts.status,
      'cmi.core.exit': '',
      'cmi.core.entry': opts.status && opts.status !== 'not attempted' ? 'resume' : 'ab-initio',
      'cmi.core.student_id': 'mock-0001',
      'cmi.core.student_name': 'Mock, Person',
      'cmi.core.lesson_location': '',
      'cmi.core.score.raw': '',
      'cmi.core.session_time': '',
      'cmi.suspend_data': '',
    },
    committed: null,
    state: 'not initialized',
  });
  const READ = new Set(['cmi.core.lesson_status', 'cmi.core.entry', 'cmi.core.student_id', 'cmi.core.student_name', 'cmi.core.lesson_location', 'cmi.core.score.raw', 'cmi.suspend_data']);
  const WRITE = new Set(['cmi.core.lesson_status', 'cmi.core.exit', 'cmi.core.lesson_location', 'cmi.core.score.raw', 'cmi.core.session_time', 'cmi.suspend_data']);
  const STATUS = new Set(['passed', 'completed', 'failed', 'incomplete', 'browsed']);
  const EXIT = new Set(['time-out', 'suspend', 'logout', '']);
  const TEXT = { 0: 'No error', 101: 'General exception', 201: 'Invalid argument error', 301: 'Not initialized', 401: 'Not implemented error', 403: 'Element is read only', 404: 'Element is write only', 405: 'Incorrect data type' };
  let lastError = '0';
  const done = (name, args, result, error) => {
    lastError = error;
    calls.push({ name, args: Array.from(args), result, error });
    return result;
  };
  const snapshot = () => JSON.parse(JSON.stringify(data.values));

  window.API = {
    LMSInitialize(p) {
      if (arguments.length !== 1 || p !== '') return done('LMSInitialize', arguments, 'false', '201');
      if (data.state !== 'not initialized') return done('LMSInitialize', arguments, 'false', '101');
      if (fail.initialize) return done('LMSInitialize', arguments, 'false', '101');
      data.state = 'running';
      return done('LMSInitialize', arguments, 'true', '0');
    },
    LMSFinish(p) {
      if (arguments.length !== 1 || p !== '') return done('LMSFinish', arguments, 'false', '201');
      if (data.state !== 'running') return done('LMSFinish', arguments, 'false', '301');
      data.state = 'finished';
      if (fail.finish) return done('LMSFinish', arguments, 'false', '101');
      data.committed = snapshot();
      return done('LMSFinish', arguments, 'true', '0');
    },
    LMSGetValue(el) {
      if (data.state !== 'running') return done('LMSGetValue', arguments, '', '301');
      if (!READ.has(el)) return done('LMSGetValue', arguments, '', WRITE.has(el) ? '404' : '401');
      return done('LMSGetValue', arguments, data.values[el], '0');
    },
    LMSSetValue(el, value) {
      if (data.state !== 'running') return done('LMSSetValue', arguments, 'false', '301');
      if (arguments.length !== 2 || typeof value !== 'string') return done('LMSSetValue', arguments, 'false', '201');
      if (!WRITE.has(el)) return done('LMSSetValue', arguments, 'false', READ.has(el) ? '403' : '401');
      if (el === 'cmi.core.lesson_status' && !STATUS.has(value)) return done('LMSSetValue', arguments, 'false', '405');
      if (el === 'cmi.core.exit' && !EXIT.has(value)) return done('LMSSetValue', arguments, 'false', '405');
      if (fail.setvalue) return done('LMSSetValue', arguments, 'false', '101');
      data.values[el] = value;
      return done('LMSSetValue', arguments, 'true', '0');
    },
    LMSCommit(p) {
      if (arguments.length !== 1 || p !== '') return done('LMSCommit', arguments, 'false', '201');
      if (data.state !== 'running') return done('LMSCommit', arguments, 'false', '301');
      if (fail.commit || (fail.commitAfterStart && calls.some((c) => c.name === 'LMSCommit'))) return done('LMSCommit', arguments, 'false', '101');
      data.committed = snapshot();
      return done('LMSCommit', arguments, 'true', '0');
    },
    LMSGetLastError() { calls.push({ name: 'LMSGetLastError', args: [], result: lastError }); return lastError; },
    LMSGetErrorString(code) { calls.push({ name: 'LMSGetErrorString', args: [code] }); return TEXT[code] || ''; },
    LMSGetDiagnostic(code) { calls.push({ name: 'LMSGetDiagnostic', args: [code] }); return code && code !== '0' ? 'mock diagnostic for ' + code : ''; },
  };
})();
