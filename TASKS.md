# Tasks

## Next

### Persistence hook (WebAssembly)
State lives in WASM memory and is lost on reload.
- Add an opt-in save/restore API to `Page` and `Session` (e.g. `virtual std::string save() const`
  / `virtual void restore(std::string_view)`), leaving the format to the app.
- `mw.js`: persist to localStorage (small) or IndexedDB, keyed by page name + mount id;
  restore before the first render; save after each event / refresh, debounced.
- Decide whether widget state (`StateStore`, e.g. todo "editing" flags) is persisted or reset.

## Later

- Server push: one stream per page instance; several (fan-out per tab) and fewer threads
  (an event loop instead of a thread per stream).

- Server: page versions for the back button (Wicket-style `?N.M`), instead of always
  rendering the latest state.
- Server: CSRF token on event posts (currently relies on `SameSite=Lax`).
- Server: pluggable session storage (in-memory only today) (htmx can be served locally: `Application::serve`).
- Server: the first click after switching tabs on the same page instance only resyncs that tab.
- More widgets: radio group, tables/lists helpers (select, textarea, number input, links done).
- Canvas: more Canvas2D methods and a C++ WebGL helper over `mw::wasm::canvas(id).context("webgl2")`.
- Async data loading pattern for views (fetch → state → `invalidate()`), shared by both hosts.
- Browser-level tests for `web/mw.js` (focus restore, triggers, out-of-band swaps).
