# Lexbor integration

The [pinned commit](https://github.com/lexbor/lexbor/commit/3a79abc17bacc2a4cec2cfa86caae8327b9d0865) is a development snapshot from 27 December 2026. The [comparison with 3.0.0](https://github.com/lexbor/lexbor/compare/v3.0.0...3a79abc17bacc2a4cec2cfa86caae8327b9d0865) contains 299 commits. Use the commit and archive SHA-256 in `build-network.ps1` to identify the source. Its internal version string alone does not identify this build.

## Review of the 31 open issues on 30 December 2026

| Area | Finding and decision |
| --- | --- |
| [#398](https://github.com/lexbor/lexbor/issues/398) | The [upstream pool change](https://github.com/lexbor/lexbor/commit/b2ca101decbc38d0fd2d02383d23ac0cb5f22384) lowers the initial HTML token count from 4,096 to 16 and the attribute count from 4,096 to 256. These are initial capacities, not memory caps. |
| [#304](https://github.com/lexbor/lexbor/issues/304) | Use the [new named-reference lookup](https://github.com/lexbor/lexbor/commit/25ea68e6845ac5d77e03ae217274bef1a85b9603). Keep the upstream tokenizer and entity tables together. |
| [#389](https://github.com/lexbor/lexbor/issues/389) | Reproduced loss of valid declarations after a numeric property name. The local patch routes numeric tokens in a declaration block through existing error recovery. Check invalid names both at the start and after valid declarations. |
| [#367](https://github.com/lexbor/lexbor/issues/367), [#232](https://github.com/lexbor/lexbor/issues/232) | Resolve common font and box shorthands and whole-value `var()` references with bounded fallback in NanoByte. Arbitrary substitution inside expressions and full CSS shorthand expansion remain open. |
| [#354](https://github.com/lexbor/lexbor/issues/354) | Use the validating streaming decoder for response bytes and replace malformed sequences before HTML parsing. Avoid the single-character helper that assumes prevalidated UTF-8. |
| [#340](https://github.com/lexbor/lexbor/issues/340) | Bound input, traversal and private memory. A complex document can consume CPU until parsing completes or the load times out. These limits do not establish linear parsing time. |
| [#219](https://github.com/lexbor/lexbor/issues/219), #259, #323, #152 | Native layout and DirectWrite handle text. Selection, JavaScript and DOM event handling are separate browser work. |
| #395, #386, #315 | Leave deprecated properties, custom HTML tag semantics and credential accessors unchanged. The browser only follows HTTP(S) links accepted by the broker. |
| #392, #388, #374, #341, #159, #132, #32 | Parser API requests and diagnostics do not block constructing a document in its own arena. DOM pointers stay in the worker. |
| #353, #335, #326, #316, #312, #301, #292, #264, #242, #217 | Platform, packaging, testing and toolchain issues. The Windows build uses the full static library. No claim is made about other targets or upstream sanitizer coverage. |

## Updating the pin

Extract the new verified archive and check the [selector specificity fix](https://github.com/lexbor/lexbor/commit/5f42a61bb46b53f3430f199669940d984cd38dcb) and the CSS recovery cases. If upstream has fixed #389, remove the patch and its build references together. Otherwise rebase the patch. The build hashes both the script and the patch, so changing either triggers a rebuild. The local checks run with `./build.ps1 -TestBuild`, `python tests/markup.py` and `python tests/network.py`.

## Form placeholder selectors

The pinned selector parser rejects `::placeholder` before NanoByte can match the field. The local patch lets Lexbor retain that selector. NanoByte resolves its color separately from the field value and ignores generated content. Recheck the `/field-hints` fixture when rebasing the patch.
