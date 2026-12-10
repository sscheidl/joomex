# Module origins

Every file below was copied from `markup-ninja/ui/` at commit `926bfc438bf9abbfd430ae249cdf2f269da65c50` (last change
of that folder: `5745e046c1a0376c174e9ff83be5fc339fbd79c7`). Licence: MIT, see [../LICENSE.md](../LICENSE.md). Nothing
was taken from `html-school-editor/`; the modules under `js/editor/shared/` reached Markup Ninja from there earlier and
are taken here from Markup Ninja (see `markup-ninja/docs/MODULE_ORIGINS.md`).

"Same" means byte for byte identical to the origin. The SHA-256 values are of the files at that commit and of the files
in `src/`.

| File in `src/` | Origin in `markup-ninja/` | SHA-256 origin | SHA-256 here | |
| --- | --- | --- | --- | --- |
| `js/editor/breaks.js` | `ui/js/breaks.js` | 5e11596895cd2c0bd2d9051f9148847037158a86177390b0c0de67448d2d7bf8 | 5e11596895cd2c0bd2d9051f9148847037158a86177390b0c0de67448d2d7bf8 | same |
| `js/editor/checks.js` | `ui/js/checks.js` | 919d1f4cdf787dc307cc4bde5ed546ad04605b6985429f3529b6e661a8cd68d4 | 919d1f4cdf787dc307cc4bde5ed546ad04605b6985429f3529b6e661a8cd68d4 | same |
| `js/editor/clipboard.js` | `ui/js/clipboard.js` | 31ff65dab73d3671e014baa9b3bfe8dc5f3def4f8242613c4ccc12a940871c10 | caf24f8dac6dbec9139f55eba76384a61a4c87d7e7afd8bdde04d7510cc36b34 | adapted |
| `js/editor/editor.js` | `ui/js/editor.js` | b4b9a3f85e14741619900644019e8ce878198ad8d7bfb6b306619e68c37522fd | b4b9a3f85e14741619900644019e8ce878198ad8d7bfb6b306619e68c37522fd | same |
| `js/editor/insertplace.js` | `ui/js/insertplace.js` | 6d557f7d4062f24641c7ecab941d6503e071b1cabc9799ff1184cee7405c24e5 | 6d557f7d4062f24641c7ecab941d6503e071b1cabc9799ff1184cee7405c24e5 | same |
| `js/editor/palette.js` | `ui/js/palette.js` | 282ffc9523b7ccb22989d924cc50ec72a8a6eed770cc09be1927dcd502cfab19 | 282ffc9523b7ccb22989d924cc50ec72a8a6eed770cc09be1927dcd502cfab19 | same |
| `js/editor/visual.js` | `ui/js/visual.js` | 48da294be51552e1ecde42290bcfb35a3d6a7e468b7ced99d940c5715c6367ba | 3bb4b9dc392b447c6cc74363ea25370bb3cf521edd2fb6cfdf35a30ddb7b8c22 | adapted |
| `js/editor/zoom.js` | `ui/js/zoom.js` | 50333e89cdcd0523cb138c723b25cb2544995f979f4189545e44f838977fed69 | 50333e89cdcd0523cb138c723b25cb2544995f979f4189545e44f838977fed69 | same |
| `js/editor/shared/commands.js` | `ui/js/shared/commands.js` | 2688e5b7626ad2b2d4874e837be1c1d874c9891400be94b3a6d40d3a72b1477b | 2688e5b7626ad2b2d4874e837be1c1d874c9891400be94b3a6d40d3a72b1477b | same |
| `js/editor/shared/format.js` | `ui/js/shared/format.js` | e9152096d565018136bdc6168d36f96dfb4be3d1fd66e6d48cdb80354cf9f879 | e9152096d565018136bdc6168d36f96dfb4be3d1fd66e6d48cdb80354cf9f879 | same |
| `js/editor/shared/highlight.js` | `ui/js/shared/highlight.js` | 1543e26c8a96b4fd82c1abcb6073311ac0ec1b70e14ae4f071f5c803402111ee | 1543e26c8a96b4fd82c1abcb6073311ac0ec1b70e14ae4f071f5c803402111ee | same |
| `js/editor/shared/history.js` | `ui/js/shared/history.js` | dbc85e02ed25622b70721770a0212b24bb473ea300052442c2969032565e6ccb | dbc85e02ed25622b70721770a0212b24bb473ea300052442c2969032565e6ccb | same |
| `js/editor/shared/project.js` | `ui/js/shared/project.js` | 545a74f5834b72d5a53e23cf3045360f9f29c2ae183e18bfe1829976b9ef1bbb | 545a74f5834b72d5a53e23cf3045360f9f29c2ae183e18bfe1829976b9ef1bbb | same |
| `js/editor/shared/serialize.js` | `ui/js/shared/serialize.js` | 97904b30aa351e7ab0aed7f50a3da2a7275d38e788a103594912b44945c5ce78 | 97904b30aa351e7ab0aed7f50a3da2a7275d38e788a103594912b44945c5ce78 | same |
| `js/editor/shared/tokenizer.js` | `ui/js/shared/tokenizer.js` | d8999b4b007483107c3ed9d68968a19d6e6b06e819293ed6fcbaace209387d40 | d8999b4b007483107c3ed9d68968a19d6e6b06e819293ed6fcbaace209387d40 | same |
| `js/editor/shared/tree.js` | `ui/js/shared/tree.js` | 2537a1f4d5f5a829a7877d1a39e21ed3b9dbcd62e8a08a21110b256ad02560f6 | 2537a1f4d5f5a829a7877d1a39e21ed3b9dbcd62e8a08a21110b256ad02560f6 | same |
| `js/editor/shared/util.js` | `ui/js/shared/util.js` | 7145e1aae820d1a6e39e6bb5347a37e3f859f499d2af39f170950d9d49f3ca8e | 7145e1aae820d1a6e39e6bb5347a37e3f859f499d2af39f170950d9d49f3ca8e | same |
| `style.css` | `ui/style.css` | bc2e63e7110a543b18c45dabcce6205636faa8167b22b472af7b676f5c5bc3f1 | bc2e63e7110a543b18c45dabcce6205636faa8167b22b472af7b676f5c5bc3f1 | same |
| `edit-frame.html` | `ui/edit-frame.html` | 67ae58764f7429407754ebc5e193657953d550625fd40f1278ec388041e71845 | 84f2cf6a055f23f133991b84313461ab18d593e7e798aa40b707d5145d626c1c | adapted |
| `assets/ninja-logo-dark.svg` | `ui/assets/ninja-logo-dark.svg` | bebd8a031780a6d9ac8d79c1e114060979d16f2bef487b8fac3dbf327a3d1e69 | bebd8a031780a6d9ac8d79c1e114060979d16f2bef487b8fac3dbf327a3d1e69 | same |
| `assets/ninja-logo.svg` | `ui/assets/ninja-logo.svg` | c8b8aa0f12bd9f93667bb2343e34e43541b9341f28b6922eb740dd45a71c61df | c8b8aa0f12bd9f93667bb2343e34e43541b9341f28b6922eb740dd45a71c61df | same |

## Adapted files

- `js/editor/visual.js`: the fixed hosts `https://projekt.example` and `https://app.example/edit-frame.html` are
  replaced by `actions.services` (`projectOrigin`, `frameUrl()`, `assetUrl()`, `missing`); pictures and style sheets
  come as `blob:` addresses from the project store; Ctrl/Cmd+click on a link calls `actions.followLink`; before wiring the frame it asks
  `services.listenersWork(frame)` (WebKit runs no listeners in a frame sandboxed without scripts, see
  ARCHITECTURE.md). Its `pending` getter tells the interface about a title typed but not confirmed. Everything else
  is unchanged.
- `js/editor/clipboard.js`: the conceptual root of copied content is `https://projekt.invalid/clipboard-project/`
  instead of `https://projekt.example/clipboard-project/`.
- `edit-frame.html`: the content policy allows pictures and styles from `blob:` and `data:` only and closes fonts,
  media, connections, frames and objects.

## Derived files (written for the browser, after the Windows files)

- `index.html` from `markup-ninja/ui/index.html`: the same toolbar, icon set, panes and dialog; the header has the
  browser commands (open ZIP, new page, download, view, finish, task, help); a second, read-only frame.
- `js/app.js` from `markup-ninja/ui/js/main.js`: the same flows, with the project store, ZIP and SCORM instead of the
  WebView2 host messages (see [PLAN.md](PLAN.md)).

## New files

`web.css`, `view-frame.html`, `js/help.js` (help, task and the generated licence texts), `js/paths.js`, `js/css-check.js`, `js/project-store.js`, `js/project-zip.js`,
`js/preview.js`, `js/browser-host.js`, `js/scorm12.js`, and everything in `tools/`, `tests/` and `samples/`.
