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
  Implement `load()` / `save()` / `remove()` to persist sessions externally (Redis, DB).
- vcpkg / CMake package: `vcpkg.json` manifest, install rules, `mywickedConfig.cmake`.
  Consume with `find_package(mywicked CONFIG REQUIRED)` and link `mywicked::core` /
  `mywicked::server` / `mywicked::wasm`.

## Next

- Server push: one stream per page instance; several (fan-out per tab) and fewer threads
  (an event loop instead of a thread per stream).

## Later

- Server: page versions for the back button (Wicket-style `?N.M`), instead of always
  rendering the latest state.
- Server: the first click after switching tabs on the same page instance only resyncs that tab.
- More widgets: radio group, tables/lists helpers (select, textarea, number input, links done).
- Canvas: more Canvas2D methods and a C++ WebGL helper over `mw::wasm::canvas(id).context("webgl2")`.
- Async data loading pattern for views (fetch → state → `invalidate()`), shared by both hosts.
- Browser-level tests for `web/mw.js` (focus restore, triggers, out-of-band swaps, persistence).
