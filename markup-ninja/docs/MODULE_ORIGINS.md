# Shared module origins

Markup Ninja owns the modules under `ui/js/shared/`. `ui/resources.json` keeps the public resource paths under `/js/shared/` for the Windows executable and the UI test staging.

In 1.0.0-beta.6 the following modules were copied byte for byte from the frozen single-file editor at `html-school-editor/src/js/`. Their last source commit was `b8e0d6d577cee92433135afa8227f028b5154ea9`. The copies match the files at the Beta 5 release commit `acea46ab99f09bb9adbdb22be9eaa876079991d6`.

| File | SHA-256 |
| --- | --- |
| `util.js` | `7145e1aae820d1a6e39e6bb5347a37e3f859f499d2af39f170950d9d49f3ca8e` |
| `tokenizer.js` | `d8999b4b007483107c3ed9d68968a19d6e6b06e819293ed6fcbaace209387d40` |
| `highlight.js` | `1543e26c8a96b4fd82c1abcb6073311ac0ec1b70e14ae4f071f5c803402111ee` |
| `history.js` | `dbc85e02ed25622b70721770a0212b24bb473ea300052442c2969032565e6ccb` |
| `tree.js` | `2537a1f4d5f5a829a7877d1a39e21ed3b9dbcd62e8a08a21110b256ad02560f6` |
| `project.js` | `22e314849b59a12418ae17b35800d4fa674859a4a11ae6f3ec1941a35d41b96b` |
| `format.js` | `e9152096d565018136bdc6168d36f96dfb4be3d1fd66e6d48cdb80354cf9f879` |

`commands.js` and `serialize.js` migrated in 1.0.0-beta.5. Their headers record the original files and hashes. The original MIT terms and copyright notice for the single-file editor appear in [LICENSE](../LICENSE) and in the Windows application's **Hilfe** window.
