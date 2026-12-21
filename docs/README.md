# mywicked user documentation

mywicked is a C++20 UI library that combines Apache Wicket-style stateful pages,
immediate-mode widgets and htmx-style HTML fragments. The same views run either
**server-side** (HTTP + htmx) or **in the browser** (WebAssembly + `web/mw.js`).

- [Getting started](getting-started.md) — build, run the demos, write your first page
- [Views and widgets](views-and-widgets.md) — the event cycle, IDs, regions, every widget
- [State and pages](state-and-pages.md) — session / page / widget state, `Page`, `invalidate()`
- [HTML layer](html-layer.md) — building raw markup with `mw::html` when a widget is not enough
- [Server host](server-host.md) — `mw::Application`: pages, routes, static files, sessions, push
- [WebAssembly canvases on server pages](wasm-canvas.md) — `ui.wasm_canvas`: a server page with a WebAssembly 3D view, built and shipped as one binary
- [WebAssembly host](wasm-host.md) — `web/mw.js`, mounting, and canvas 2D/3D drawing on the device
- [Application kit](app-kit.md) — `BasePage`, nav, forms, modals, tabs, tables, toasts
- [Architecture & ecosystem](architecture.md) — where mywicked fits, deployment patterns, surrounding components
- [Security guide](security.md) — threat model, built-in protections, production checklist

The [README](../README.md) is the project overview: architecture layers, the event
cycle, build instructions and known limitations.
