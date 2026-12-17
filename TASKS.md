# Tasks

## Done

- Persistence hook (WebAssembly): `Page::save()` / `Page::restore()` and
  `Session::save()` / `Session::restore()` virtual methods; `PageRuntime::save()` /
  `restore()` combine them. `web/mw.js` persists to localStorage (keyed by page
  name + mount id for pages, `mw:session` for the shared session), debounced
  250 ms after each event/refresh, restored before first render. Opt out per
  mount with `{ persist: false }`. Widget state (`StateStore`) intentionally resets
  on reload — it is transient UI state.
- CSRF token on event posts: per-session random token in `#mw-meta[data-csrf]`,
  sent as `_mw_csrf` with every POST, validated server-side (403 on mismatch).
- Pluggable session storage: `mw::SessionStore` interface in `Application::options.session_store`.
  Note: subclass `Session` and override `save()`/`restore()` to serialize session data.
- vcpkg / CMake package: `vcpkg.json` manifest, install rules, `mywickedConfig.cmake`.
- Server push fan-out: multiple SSE streams per page instance (one per tab) all
  receive invalidate() broadcasts via a generation counter.
- Back-button support: `PageRuntime::enable_history()` + `?N.M` URLs render old
  versions read-only. `Application::options.page_history_versions` (default 20).
- Widgets: `ui.radio_group()`, `ui.table()`, plus all originals.
- Async data loading: `mw::wasm::fetch_json(url, handler)` for WASM views.
- Canvas: extended `Canvas2d` (curves, transforms, text, dash, clip, save/restore)
  and `mw::wasm::webgl(dom_id)` helper for WebGL2.
- `mw.js`: supports `hx-post`, `hx-get`, `hx-delete`.
- Browser-level tests for `web/mw.js` (`tests/mw_js_test.mjs`, 18 tests, run via
  ctest when node is available).
- GitHub Actions CI: native build+test and Emscripten WASM build+test.

## Next

- (nothing blocking)

## Later

- Server: the first click after switching tabs on the same page instance only
  resyncs that tab.
- More browser tests for mw.js: full OOB swap with DOM shim (template parsing).
- Server push: replace thread-per-stream with an event loop to reduce thread usage
  when many tabs are open.
