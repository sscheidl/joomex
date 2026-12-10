# Third-party notices

The SCORM package of Markup Ninja for the browser contains one third-party component.

| Component | Version | Licence | Source | Files in the package |
| --- | --- | --- | --- | --- |
| fflate | 0.8.3 (published 2026-05-16) | MIT | <https://github.com/101arrowz/fflate>, npm archive `https://registry.npmjs.org/fflate/-/fflate-0.8.3.tgz` (SHA-256 `38c2cd824402407b43153c782274aec2ea83ea688e4aa0b743c5f2c305857d92`) | `lib/fflate/browser.js` in the package (from `package/esm/browser.js`, unchanged, SHA-256 `b7ca4450b19559a1d50eb381adcee94b82449674be4cd17789d9beba7e6122a1`), `lib/fflate/LICENSE` (SHA-256 `0a1df3a083d0c010560aa342e87959c8c1070e6fd54545741f083f22d0c8b551`) |

The files are committed under [`media/vendor/fflate/`](media/vendor/fflate/) and listed in
[`dependencies.json`](dependencies.json). The build and `tools/verify-package.mjs` refuse a file whose SHA-256 does not
match. fflate is loaded from the package itself, never from a CDN.

Why 0.8.3: it was the newest version older than two weeks when this package was built (0.8.4 was published on
2026-12-07). fflate reads ZIP files with a streaming API, so the size limits of a pupil project are checked while
decompressing, not only against the sizes an archive claims.

The package's `THIRD-PARTY-NOTICES.txt` and the app's help window carry fflate's licence text.
