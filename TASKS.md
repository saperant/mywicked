# Tasks

## Done

- Persistence hook (WebAssembly): `Page::save()` / `Page::restore()` and
  `Session::save()` / `Session::restore()` virtual methods; `PageRuntime::save()` /
  `restore()` combine them. `web/mw.js` persists to localStorage (keyed by page
  name + mount id for pages, `mw:session` for the shared session), debounced
  250 ms after each event/refresh, restored before first render. Opt out per
  mount with `{ persist: false }`.
- CSRF token on event posts: per-session random token in `#mw-meta[data-csrf]`,
  sent as `_mw_csrf` with every POST, validated server-side (403 on mismatch).
- Pluggable session storage: `mw::SessionStore` interface in `Application::options.session_store`.
- vcpkg / CMake package: `vcpkg.json` manifest, install rules, `mywickedConfig.cmake`.
- Server push fan-out: multiple SSE streams per page instance (one per tab) all
  receive invalidate() broadcasts via a generation counter, instead of one
  stream replacing the previous.
- Back-button support: `PageRuntime::enable_history()` stores version snapshots
  (via `Page::save()`); `?N.M` URLs render version M read-only. Configurable via
  `Application::options.page_history_versions` (default 20, 0 = off).
- New widgets: `ui.radio_group()` and `ui.table()`.
- Async data loading: `mw::wasm::fetch_json(url, handler)` for WASM views.
- Browser-level tests for `web/mw.js` (`tests/mw_js_test.mjs`, run via ctest when
  node is available).

## Next

- (nothing blocking)

## Later

- `mw.js`: support `hx-get` / `hx-delete` (only `hx-post` today).
- WASM persistence does not cover widget state (`StateStore`, e.g. a todo item's
  "editing" flag). Decide: persist or reset on reload?
- `Session::save()` default returns empty — session state (e.g. `TodoList`) must
  be serialized in a `Session` subclass for `SessionStore` to be useful.
- Canvas: more Canvas2D methods and a C++ WebGL helper over
  `mw::wasm::canvas(id).context("webgl2")`.
- Emscripten build in CI (currently manual with emsdk).
- Server: the first click after switching tabs on the same page instance only
  resyncs that tab.
- More browser tests for mw.js: focus restore, trigger parsing edge cases,
  out-of-band swaps with nested regions.
