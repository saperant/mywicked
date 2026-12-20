# Tasks

## Done

- Out-of-the-box fix: htmx compiled in (`MW_EMBED_HTMX`), client script served from
  `/_mw/client.js` so the default CSP no longer blocks events.
- Embedding: `Application::start()` (background thread, port 0) and `Application::invalidate()`,
  `examples/embed.cpp`.
- Tests: HTTP-level server tests, Chromium smoke test of the examples, and vcpkg/Conan
  package builds, all in CI.
- Small-board defaults: 16 threads, long polls capped at threads - 4 with Retry-After.
- Release prep for 0.1.0: `CHANGELOG.md`, vcpkg port in `packaging/vcpkg`, `conanfile.py`.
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
- Server push: long-polling (`GET /_mw/<N>/events?since=G`, ~5 s max per poll)
  with fan-out to all tabs of a page instance via a generation counter.
  Each poll holds a server thread for at most ~5 s instead of indefinitely.
- Back-button support: `PageRuntime::enable_history()` + `?N.M` URLs render old
  versions read-only. `Application::options.page_history_versions` (default 20).
- Widgets: `ui.radio_group()`, `ui.table()`, plus all originals.
- Async data loading: `mw::wasm::fetch_json(url, handler)` for WASM views.
- Canvas: extended `Canvas2d` (curves, transforms, text, dash, clip, save/restore)
  and `mw::wasm::webgl(dom_id)` helper for WebGL2.
- `mw.js`: supports `hx-post`, `hx-get`, `hx-delete`.
- Browser-level tests for `web/mw.js` (`tests/mw_js_test.mjs`, 23 tests including
  OOB swap with template parsing, run via ctest when node is available).
- GitHub Actions CI: native build+test and Emscripten WASM build+test.

## Next

- Tag v0.1.0 and fill in the vcpkg port's SHA512 (the port and Conan recipe are built
  from the checkout in CI).
- Submit to vcpkg / ConanCenter when ready (see `packaging/README.md`).

## Later

- If many concurrent tabs become a problem: replace cpp-httplib's thread-per-request
  model with an async event loop (requires a different HTTP library or a custom server).
