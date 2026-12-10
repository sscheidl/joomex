# Test fixtures

Pupil pages for the browser tests only. They are **not** part of a package and never shipped.

- `u01-inert/`: a page with scripts and event handlers that would set a harmless marker
  (`__testMarker`) if they ran. The test checks that the marker stays unset.
- `u02-external/`: a page that names internet addresses on the reserved test domain `extern.test`
  (an external picture, a style sheet, a frame, a meta refresh, a form). The test checks that no request to
  `extern.test` is made and nothing navigates. No real system is contacted: the test browser refuses every
  request that the test harness does not answer itself.
