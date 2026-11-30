# Provenance of the interface modules in `ui/js/shared/`

**State:** 1.0.0-beta.6 (issue #40), 2026-11-30.

The single-file editor in the folder `html-school-editor/` of this repository is discontinued and frozen (owner, 2026-11-30). It is kept as historical code only. Markup Ninja is its only active successor and owns all the code it serves, builds and tests. Nothing in Markup Ninja depends on the old folder any more; `tools/check-resources.mjs` checks this (see ARCHITECTURE.md, "Resource boundary").

The nine modules below come from that editor. Same author, same repository, MIT licence. The original copyright and permission notice is kept word for word in [`ui/js/shared/LICENSE`](../ui/js/shared/LICENSE). It covers these modules alongside Markup Ninja's own [LICENSE](../LICENSE). The files are served at the addresses they had before (`/js/shared/…`, see `ui/resources.json`), so their imports of each other are unchanged.

## Byte-identical copies (1.0.0-beta.6)

Copied from `html-school-editor/src/js/` at commit `c41bf3d5799e9ad2b10d52ad117b5cd2fce6e5b8` (the reviewed 1.0.0-beta.5, PR #39). The Git blob of each copy equals the blob of its original at that commit, so the bytes are the same. The values match the inventory of issue #40.

| Module | Git blob (original = copy) | SHA-256 | Purpose |
| --- | --- | --- | --- |
| `util.js` | `d93178c216c5c0967ceabfa8d99038191dbdb254` | `7145e1aae820d1a6e39e6bb5347a37e3f859f499d2af39f170950d9d49f3ca8e` | general helpers |
| `tokenizer.js` | `94461dcf1d726c0d0c1e06821e414e40e2392bac` | `d8999b4b007483107c3ed9d68968a19d6e6b06e819293ed6fcbaace209387d40` | HTML tokens |
| `highlight.js` | `ce601d48d56c0f696e761c7bd1cda3ff658b5835` | `1543e26c8a96b4fd82c1abcb6073311ac0ec1b70e14ae4f071f5c803402111ee` | syntax colouring |
| `history.js` | `1fb4e5ca11213fa4b9cf1d95d37d4e432ba534fa` | `dbc85e02ed25622b70721770a0212b24bb473ea300052442c2969032565e6ccb` | undo and redo |
| `tree.js` | `e31cf77ed40dfd1d5215e638633821c85c45c98d` | `2537a1f4d5f5a829a7877d1a39e21ed3b9dbcd62e8a08a21110b256ad02560f6` | HTML tree |
| `project.js` | `768f40744645a05cd98146decd8c35aba9884604` | `22e314849b59a12418ae17b35800d4fa674859a4a11ae6f3ec1941a35d41b96b` | document analysis and the page projection |
| `format.js` | `d38d3b237866cc2cb464d8903699ab1e142aa56d` | `e9152096d565018136bdc6168d36f96dfb4be3d1fd66e6d48cdb80354cf9f879` | formatting (title) |

## Copies with Markup Ninja's own changes (1.0.0-beta.5)

These two were copied on 2026-11-30 from `html-school-editor/src/js/` at `9eeca8c`, before the editor was frozen. Since then they carry Markup Ninja's own corrections (BUG-001 and the GPT review findings M-2 and M-3, see STATUS.md). Each names its origin and its changes in its first lines. 1.0.0-beta.6 leaves them as reviewed at `c41bf3d`.

| Module | Original blob at `9eeca8c` | Markup Ninja's blob at `c41bf3d` (unchanged in beta.6) | SHA-256 at `c41bf3d` |
| --- | --- | --- | --- |
| `serialize.js` | `14aa619627688054f119da0026ba204010332b0a` | `623f5e5c1684c02ead89313eadc34bf5379a574c` | `927e70c48402daa319c04f2490dab7f092cb356a1c82217a024fbcb4870d2f76` |
| `commands.js` | `9559ab8491b06c2e12114656eb59ca3dae53ca9e` | `c36002d784e859ad957346026ef20354acdf2afb` | `ff028a835f738c073e34acf74236f8da5cedb41fae0fac86810a896a9a89eb2f` |

## Licence notice

`ui/js/shared/LICENSE` is the file `html-school-editor/LICENSE` at `c41bf3d` (blob `97fc814f33c5ae21eccbfe0607954f0493d76f06`), byte for byte. It must stay with these modules.

## Rules

* A change to one of these modules is a change to Markup Ninja. It is made here, gets its tests here, and is named in the first lines of the file.
* For the seven byte-identical copies, the table above stays as it is until the file is changed; then the file gets such a note and the table a line saying so.
* Nothing is taken from or written to the frozen folder (AGENTS.md).
