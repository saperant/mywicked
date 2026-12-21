# Changelog

All notable changes are listed here. Versions follow [Semantic Versioning](https://semver.org);
before 1.0, minor versions may change the API.

## [Unreleased]

### Added
- WebAssembly canvases on server pages: `Ui::wasm_canvas()` emits a canvas that a
  WebAssembly module (`mw/canvas_view.hpp`, `MW_CANVAS_VIEW`) draws on, with parameters from
  the server delivered live; the canvas and its GL context survive region swaps.
- CMake `mywicked_add_wasm_module()`: builds the module with Emscripten in a nested build and
  compiles it into the server binary, served at `/_mw/wasm/<name>.{js,wasm}`; skipped cleanly
  without Emscripten. Also `mw::register_wasm_module()` for modules built elsewhere.
- `examples/scene3d.cpp`: a WebGL2 cube driven by server-side controls and server pushes.

### Changed
- The default CSP adds `'wasm-unsafe-eval'` to `script-src` so pages can compile
  WebAssembly (no JavaScript eval).

## [0.1.0] - unreleased

First tagged release.

### Added
- Views and widgets: immediate-mode `Ui` (buttons, inputs, checkbox, select, radio group,
  textarea, table, link, canvas, `action` on any element), regions with changed-only updates.
- Pages and state: Wicket-style page instances (`?N` URLs), session/page/widget state scopes,
  back-button history (`?N.M`).
- Server host: HTTP via cpp-httplib, server push by long polling, routes beside pages,
  pluggable session storage, CSRF tokens, security headers, `auth_gate`, session rotation.
- Embedding: `Application::start()` serves on a background thread so your program keeps its
  main loop; `Application::invalidate()` pushes state changes to every open tab
  (`examples/embed.cpp`).
- htmx 2.0.4 compiled into `mw_server` (CMake option `MW_EMBED_HTMX`), so pages work offline
  with no setup.
- WebAssembly host (`web/mw.js`) with localStorage persistence, `fetch_json`, Canvas 2D and
  WebGL helpers.
- Application kit: `BasePage`, `form`, `modal`, `tabs`, `data_table`, `toast`, `pagination`.
- Tests: HTTP-level server tests (`tests/server_tests.cpp`), a Chromium smoke test of the
  examples (`tests/browser_smoke.mjs`), and CI jobs that build the vcpkg port and Conan
  recipe and run `test_package/` against them.
- Packaging: CMake package config, vcpkg manifest and port (`packaging/vcpkg`), Conan recipe
  (`conanfile.py`); `MW_BUILD_EXAMPLES` / `MW_BUILD_TESTS` options for packagers.

### Changed
- `options.threads` defaults to 16 (was 64), and `options.max_event_polls` now defaults to
  `threads - 4`, so clicks and page loads always find a free thread. Polls over the limit get
  `204` with `Retry-After: 2` and the client waits before re-polling.
- The `toaster` example models one shared device whose countdown is pushed to every tab.

### Fixed
- Server pages were inert out of the box: htmx was not served by default, and the default
  Content-Security-Policy blocked the inline client script, so every event was rejected (403).
  The client script is now served from `/_mw/client.js`.
- A tab that had just clicked skipped the next server pushes: it long-polled with its render
  version instead of the push generation. The server now sends `X-MW-Generation`.
- `kit::toast` used an inline `onclick`, which the default CSP blocks; it uses
  `data-mw-dismiss` now.
- `Application::stop()` right after `start()` was lost, leaving the server running.

[0.1.0]: https://github.com/saperant/mywicked/releases/tag/v0.1.0
