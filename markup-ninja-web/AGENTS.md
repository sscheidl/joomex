# Rules for markup-ninja-web

The repository-wide rules are in [RULES.md](../RULES.md). They apply here; this file adds what is specific to this
folder.

* **Scope.** This folder is the browser/SCORM 1.2 version of Markup Ninja for year 7. Keep to the scope of
  [docs/PLAN.md](docs/PLAN.md); no new features without the owner's decision.
* **Do not change `../markup-ninja/` or `../html-school-editor/` from work in this folder.** Code is taken over from the
  current Markup Ninja only, by copying, and every copy is listed with its origin commit and SHA-256 in
  [docs/MODULE_ORIGINS.md](docs/MODULE_ORIGINS.md). Nothing is loaded from `html-school-editor/` at build or run time.
* **No personal name in this folder.** Markup Ninja's copyright notice is copied into the package by the build
  (`tools/build.mjs` reads `../markup-ninja/LICENSE`); it is not committed here.
* **No binaries** except the pinned vendor files under `media/vendor/`, which must match `dependencies.json`. The
  pictures of the sample projects are drawn by `tools/make-images.mjs` during the build.
* **Pupil work stays in memory.** No `localStorage`, `sessionStorage`, IndexedDB, cookies, service worker, file-system
  access API, network call or server. `tools/verify-package.mjs` checks this in the built package.
* **Pupil pages run no scripts** and load nothing from the internet: sandboxed frames without `allow-scripts` and a
  closed content security policy.
* **SCORM 1.2 only as written in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)**: start, and the completion the pupil
  confirms. No score, time, suspend data or pupil data.
* **Tests run against the built ZIP**, unpacked into a fresh folder. The LMS in the tests is a mock and is named as
  one; results in real Moodle, Mebis, Safari or on an iPad are reported only when measured there.
* Developer documentation in English; the guide for teachers and pupils in German (`*.de.md`).
