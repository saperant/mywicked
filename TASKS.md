# Tasks

## Next

### Persistence hook (WebAssembly)
State lives in WASM memory and is lost on reload.
- Add an opt-in save/restore API to `Page` and `Session` (e.g. `virtual std::string save() const`
  / `virtual void restore(std::string_view)`), leaving the format to the app.
- `mw.js`: persist to localStorage (small) or IndexedDB, keyed by page name + mount id;
  restore before the first render; save after each event / refresh, debounced.
- Decide whether widget state (`StateStore`, e.g. todo "editing" flags) is persisted or reset.

### Server push for `invalidate()`
`Page::invalidate()` is a no-op on the server host.
- Server-sent events endpoint per page instance (e.g. `GET /_mw/<page>/events`).
- On invalidate: run `PageRuntime::refresh()` under the session lock and push the fragments
  plus the `#mw-meta` version; htmx side via the SSE extension or a small `EventSource` hook.
- Needs a thread-safe way to invalidate from outside a request (timers, background jobs):
  post work to the session instead of touching page state directly.

## Later

- Server: page versions for the back button (Wicket-style `?N.M`), instead of always
  rendering the latest state.
- Server: CSRF token on event posts (currently relies on `SameSite=Lax`).
- Server: pluggable session storage (in-memory only today); serve htmx locally instead of unpkg.
- Server: the first click after switching tabs on the same page instance only resyncs that tab.
- More widgets: select, textarea, radio group, number input, links, tables/lists helpers.
- Async data loading pattern for views (fetch → state → `invalidate()`), shared by both hosts.
- Browser-level tests for `web/mw.js` (focus restore, triggers, out-of-band swaps).
