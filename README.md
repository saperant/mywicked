# mywicked

**A web UI for your C++ program, written in C++, with no JavaScript to write.**

You have a C++ process: a device controller, a robot, a simulation, a game server, a
lab instrument, an internal tool. You want to see its state and control it from a browser.
Today the usual answer is to hand-roll a REST API plus a JavaScript frontend, or to pull in a
framework that takes over your program. mywicked is the small option in between:

- **Write the UI like Dear ImGui.** The view is a plain function re-run per event, and
  `if (ui.button("Reset")) reset();` is the whole event handler. No callbacks, no bindings.
- **Get real HTML.** Output is ordinary, accessible, styleable HTML, updated by sending only
  the regions that changed (htmx-style fragments), not a canvas streamed pixel by pixel.
- **Keep your program.** Link a library, mount a view, call `listen()` on a thread of your
  choice. Your state lives in your own structs; `Page::invalidate()` pushes changes from any thread.
- **Stay small.** A complete control-panel app is a **337 KiB** binary; events answer in
  under a millisecond. One dependency (cpp-httplib).
- **Run it anywhere.** The same views run server-side (HTTP + htmx) or entirely in the
  browser as WebAssembly.
- **Use it freely.** [0BSD](LICENSE): no attribution, no copyleft, no commercial licence.

Under the hood it combines Apache Wicket (stateful pages), immediate-mode GUIs (widgets
return what happened) and htmx (HTML fragments as the update format).

```cpp
struct Counter { int count = 0; };

void counter_view(mw::Ui& ui, Counter& c) {
    ui.region("value", [&] { ui.textf("Count: {}", c.count); });
    if (ui.button("+")) ++c.count;
}

// Server
mw::Application app;
app.mount<Counter>("/", counter_view, "Counter");
app.listen("127.0.0.1", 8080);

// WebAssembly
mw::wasm::host().mount<Counter>("counter", counter_view);
```

## Embedding in your program

Keep your own main loop. `start()` binds and serves on a background thread; `invalidate()`
pushes your program's latest state to every open tab:

```cpp
mw::Application app;
app.mount<View>("/", heater_view, "Heater");
int port = app.start("127.0.0.1", 8080);  // returns at once; port 0 picks a free one

while (running) {
    step_control_loop();                   // your code, unchanged
    if (readings_changed) app.invalidate();
}
app.stop();                                // or let the destructor do it
```

Views run on server threads, so guard state you share with your own threads (a mutex is
enough). Full example: [`examples/embed.cpp`](examples/embed.cpp).

## How it compares

| If you use… | You get | What mywicked does differently |
|---|---|---|
| [Wt](https://www.webtoolkit.eu/) | A full C++ widget toolkit for web apps | Much smaller, and doesn't own your program's structure. 0BSD instead of GPL-or-commercial |
| [Drogon](https://github.com/drogonframework/drogon), [Crow](https://crowcpp.org/), cpp-httplib | A fast HTTP server | You still write the frontend and the API between them. mywicked is the UI layer, with no API to design |
| [WebUI](https://webui.me/) | Your installed browser as a desktop GUI | The UI is written in HTML/JS there. Here the UI is C++, and it works over a network |
| [Dear ImGui](https://github.com/ocornut/imgui) + imgui-ws / netImgui | The immediate-mode style, drawn remotely | Same style, but the output is real HTML: selectable text, forms, accessibility, CSS, small updates |
| [Nui](https://github.com/NuiCpp/Nui) | A reactive C++→WebAssembly frontend | mywicked also runs server-side with no WASM toolchain, and uses immediate-mode views, not reactive bindings |

## Layers

| Layer | Header | What it is |
|---|---|---|
| 0 | `mw/html.hpp` | HTML tree (`Node`), builders (`div(cls("x"), ...)`), `hx::` attributes, escaping renderer |
| 1 | `mw/ui.hpp` | `Ui`: immediate-mode widgets, ID stack, regions, widget state; `RegionTracker` diffing |
| 2 | `mw/page.hpp` | `Page`, `Session`, `PageRegistry`, `PageRuntime`: the host-neutral event cycle |
| host | `mw/app.hpp` | `Application`: HTTP via cpp-httplib, sessions, `?N` page instances, htmx |
| host | `mw/wasm.hpp` | `wasm::Host`: Emscripten bindings driven by `web/mw.js`, plus canvas drawing handles |
| kit | `mw/app_kit.hpp` | `BasePage` (layout + nav), `form()`, `modal()`, `tabs()`, `data_table()`, `toast()`, `pagination()` |

CMake targets: `mw_core` (layers 0-2), `mw_server`, `mw_wasm`, plus examples `demo`, `toaster`, `embed`, `scene3d` (its WebAssembly half needs Emscripten).
Consume as a package (vcpkg or `cmake --install`): `find_package(mywicked CONFIG REQUIRED)`
and link `mywicked::core`, `mywicked::server`, or `mywicked::wasm`.

## Application kit (`mw/app_kit.hpp`)

Ready-made building blocks for web apps — see [docs/app-kit.md](docs/app-kit.md):

```cpp
class MyPage : public mw::kit::BasePage {
    std::string active_nav() const override { return "/"; }
    std::vector<mw::kit::NavItem> nav_items() const override {
        return {{"/", "Home", "/"}, {"/about", "About", "/about"}};
    }
    void render_content(mw::Ui& ui) override {
        mw::kit::ToastState toast;
        mw::kit::toast(ui, toast);
        // form, tabs, data_table, pagination, modal...
    }
};
```

Reference app: **`toaster`** (`examples/toaster.cpp`) — a toaster's web control panel
built with app_kit, serving as an embedded-system demo (ESP32/Pi-class device).

## Performance & size

Measured on the `toaster` reference app (MinSizeRel build, x86-64 Linux, LTO + strip):

| Metric | Value |
|---|---|
| Binary size (MinSizeRel, stripped, LTO) | **337 KiB** (154 KiB gzipped) |
| Binary size (Release, stripped, LTO) | 561 KiB |
| Binary size (Debug, no opt) | 8.8 MiB |
| First page load (full HTML) | 10.6 KiB, **<1 ms** |
| Event response (button click, delta HTML) | 489–2629 B, **<1 ms** |
| Health-check API | 15 B, **<1 ms** |
| WASM demo (wasm + js + mw.js, MinSizeRel) | 443 KiB raw, 183 KiB gzipped |
| HTML per animation frame (canvas) | 0 B (direct canvas drawing) |

Build optimized: `cmake -S . -B build -DCMAKE_BUILD_TYPE=MinSizeRel && cmake --build build -j`
(LTO enabled automatically for Release/MinSizeRel; binaries stripped.)

## Documentation

Task-oriented guides live in [docs/](docs/README.md):
[getting started](docs/getting-started.md) · [views and widgets](docs/views-and-widgets.md) ·
[state and pages](docs/state-and-pages.md) · [HTML layer](docs/html-layer.md) ·
[server host](docs/server-host.md) · [WebAssembly canvases on server pages](docs/wasm-canvas.md) · [WebAssembly host + canvas](docs/wasm-host.md) ·
[application kit](docs/app-kit.md) · [architecture & ecosystem](docs/architecture.md) ·
[security guide](docs/security.md)

## The event cycle (`PageRuntime`)

1. Every widget posts to `<event_url><widget-id>` along with every input value in its root.
2. The view runs twice:
   - **Dispatch**: applies input values; the widget that fired returns `true`; state changes.
   - **Render**: draws the new state. No IMGUI one-frame lag.
3. `RegionTracker` hashes each region's own content (nested regions stubbed out) and returns
   only changed regions as `hx-swap-oob` fragments. A region is also resent when one of its
   inputs no longer matches what the browser shows (e.g. a field cleared after submit).

Hosts only move events in and HTML out.

## Server host

- `GET /todo` creates a page instance and redirects to `/todo?N` (as Wicket does), so reloads
  keep that instance's state.
- Each response bumps the page's render version (kept in `#mw-meta`, echoed back by htmx).
  An event from an older render, e.g. a second tab on the same `/todo?3`, is ignored and the
  whole page is re-sent to that tab, so stale clicks and inputs never touch the state.
- Server push: `Page::invalidate()`, from any thread (a timer, a background job), re-renders
  under the session lock. The browser long-polls `GET /_mw/<N>/events?since=G` (each poll
  holds a thread for at most ~5 s, then re-polls), so all tabs of a page instance receive
  pushes. Pushes do not make the browser's view stale: a click that crosses one in flight is
  still applied (`PageRuntime::current`).
- `Application::add_css()` and `add_script()` extend every page; `options.head_html` adds to `<head>`.
- `Application::route(method, regex, handler)` serves plain HTTP (JSON APIs, health checks)
  beside pages, with `HttpRequest` / `HttpResponse`; routes match before pages.
- Pages see the request: `cookie(name)`, `remote_addr()` (from `X-Forwarded-For` with
  `options.trust_forwarded_for`), and `set_cookie({...})` in the dispatch pass, sent with the
  event's response even when it redirects (e.g. a login).
- `Application::stop()` makes `listen()` return.
- CSRF protection: every event POST carries a per-session token (from `#mw-meta[data-csrf]`)
  validated server-side; mismatches get HTTP 403.
- Pluggable session storage: set `options.session_store` to a `mw::SessionStore` subclass
  to persist sessions externally (Redis, database, …). The default is in-memory only.
- Back-button support: `?N.M` URLs render version M of page instance N (Wicket-style).
  Enabled by default with `options.page_history_versions = 20`; set to 0 to disable.
  Requires the page to implement `save()` / `restore()`.
- Server push fans out to every connected tab of a page instance, not just one stream.
- WebAssembly canvases: `ui.wasm_canvas(key, module, w, h, params)` puts a canvas on a server
  page that a WebAssembly module draws on (3D, plots). `mywicked_add_wasm_module()` builds the
  module with Emscripten in the same CMake build and compiles it into the server binary; the
  server sends parameters, the module draws, and changes reach it live. See
  [docs/wasm-canvas.md](docs/wasm-canvas.md) and `examples/scene3d.cpp`.

## WebAssembly host

```js
import createDemo from './demo_wasm.js';   // Emscripten MODULARIZE + EXPORT_ES6 output
import { load } from './mw.js';

const mw = await load(createDemo);
const ui = mw.mount(document.querySelector('#todo'), 'todo', { optional: 'params' });
ui.unmount();
```

- `mw.js` implements the htmx subset mywicked emits (`hx-post`, `hx-trigger` with
  `[key=='…']`, `changed`, `delay:`, `hx-confirm`, out-of-band swaps). htmx is not loaded.
- Events are synchronous calls into the module; no network.
- Any number of UIs can be mounted per document. Widget ids are seeded by the root id, so
  they never clash. All mounts share one `Session`.
- `Page::invalidate()` schedules a re-render for changes outside events (timers, fetches).
- **Persistence**: override `Page::save()` / `Page::restore()` and `Session::save()` /
  `Session::restore()` to serialize state. `web/mw.js` persists it to `localStorage`
  (debounced, keyed by page name + mount id), so reloads keep state. Opt out per mount
  with `{ persist: false }`.
- **Async data**: `mw::wasm::fetch_json(url, [](emscripten::val data) { ...; invalidate(); })`
  fetches JSON in the browser and re-renders when it arrives.
- Widget CSS is scoped to `.mw-root` and derived from `currentColor`, so embedded UIs pick up
  the site's font and colors. It is injected first, so site styles override it.

### Canvas: 2D/3D graphics on the device

`ui.canvas()` emits a `<canvas>` and returns its DOM id. A WebAssembly view draws on it
directly — every frame, from a timer or `requestAnimationFrame`, with no HTML round-trip.
Region diffing re-sends the element only when its attributes change; `web/mw.js` then reports
the new element via `canvasAttached`, because canvas pixels are not part of the HTML:

```cpp
class PhysicsPage : public mw::Page {
    void render(mw::Ui& ui) override {
        ui.region("hud", [&] { ui.textf("{} balls · {:.0f} fps", balls_.size(), fps_); });
        canvas_id_ = ui.canvas("sim", 480, 320);
        if (ui.button("Reset")) reset();
    }
    void tick() {  // emscripten_set_interval(..., 16, this)
        step(1.0 / 60);
        auto c = mw::wasm::canvas2d(canvas_id_);  // Canvas 2D context of the element
        c.fill_style("#1b1916");
        c.fill_rect(0, 0, 480, 320);
        c.fill_style("#ece6dd");
        for (auto& b : balls_) {
            c.begin_path();
            c.arc(b.x, b.y, b.r, 0, 6.2832);
            c.fill();
        }
        if (hud_due()) invalidate();  // re-sends only the HUD region, a few times per second
    }
};
```

- 2D: `mw::wasm::canvas2d(id)` wraps the common calls; `raw()` returns the
  `CanvasRenderingContext2D` (`emscripten::val`) for everything else.
- 3D: `mw::wasm::canvas(id).context("webgl2")` gives the same raw handle for WebGL2, or use
  Emscripten's own `emscripten_webgl_create_context("#<id>")` with `<emscripten/webgl.h>`.
- `mw::wasm::on_canvas_attached(fn)` is called with the DOM id of every canvas element that
  appears or is replaced by a swap — redraw there (the demo above does).
- The server host renders the `<canvas>` element but cannot draw on it.

The `physics` page in `examples/demo_wasm.cpp` (mounted in `web/index.html`) runs a
bouncing-balls simulation entirely on the device — capture of the actual WASM module:

<video src="docs/physics-demo.mp4" controls muted loop playsinline width="480"></video>

Measured on the MinSizeRel build (Emscripten 7.0.1; the 8 s capture above is a headless run
of the real module under Node):

| | |
|---|---|
| `demo_wasm.wasm` + `demo_wasm.js` + `mw.js` | 443 KiB raw, 183 KiB gzipped |
| native `demo` binary (Release, stripped) | 629 KiB, plus a server process and htmx in the browser |
| physics simulation | 62 fps (16 ms/frame timer), 8 balls |
| HTML per animation frame | 0 bytes — drawing goes straight to the canvas |
| HTML per button event (counter “+”) / per HUD refresh | 105 B / 113 B (0 B when nothing changed) |
| HTML of the first mount | 675 B |

## State scopes

- **Session**: `session().get<T>()`, shared across pages (server) or mounts (WebAssembly).
- **Page**: members of a `Page` subclass, or the `S` of `mount<S>(name, view)`.
- **Widget**: `ui.state<T>("key")` under the current ID scope; dropped once the widget stops rendering.

## IDs

As in Dear ImGui: the label hashed with the enclosing `push_id()` / `region()` scopes.
`"Edit##3"` shows "Edit"; `"Edit###x"` hashes only "x" (useful when a label changes).
Duplicate IDs in one scope throw. Use `push_id(item.id)` in loops; never loop indices.
`region(name, body, {.scope = false})` opens no scope, so widgets keep their ids when regions
are added or moved around them (for views generated from data, whose shape changes).

Widgets: `button`, `input_text`, `input_number` (clamped), `checkbox`, `select` (posts on
change), `radio_group`, `textarea`, `link`, `table`, `canvas` (drawn on in WebAssembly, see
below), `action` on any element.

Any element can fire like a button: `if (ui.action("row-7", tr)) ...` gives it an id and an
`hx-post`; `ui.value("name")` reads what the event carried (inputs, `hx-vals`).

## Gotchas

- Short-circuiting skips widgets: write `ui.button("Add") || submitted`, not `submitted || ui.button("Add")`.
- Don't erase from a container while iterating it in the view; record and erase after the loop.
- Side effects belong in the dispatch pass (inside `if (ui.button(...))`), which is where events fire.
- `ui.state<T>("key")` keys are per-region: the same key in two different regions
  holds two independent values.
- Regions re-render top-to-bottom; a widget in region B sees the previous render's
  value for state changed in region A during the same dispatch pass. Use page/session
  state for cross-region communication.
- Widget labels double as IDs: two widgets with the same label in the same scope
  collide. Use `##key` / `###key` suffixes to disambiguate.
- `ui.value("name")` only collects inputs inside the same root element.

## Build

Server:

```sh
cmake -S . -B build && cmake --build build -j
./build/mw_tests
./build/demo          # http://127.0.0.1:8080
```

WebAssembly (needs the [Emscripten SDK](https://emscripten.org/docs/getting_started/downloads.html)):

```sh
source ~/emsdk/emsdk_env.sh
emcmake cmake -S . -B build-wasm -DCMAKE_BUILD_TYPE=MinSizeRel && cmake --build build-wasm -j
ctest --test-dir build-wasm                # core tests under node
python3 -m http.server -d build-wasm/web 8000   # http://127.0.0.1:8000
```

## Security

Built-in: automatic XSS escaping, per-session CSRF tokens (constant-time validated),
OWASP security headers (CSP, X-Frame-Options, X-Content-Type-Options, Referrer-Policy),
HttpOnly/SameSite cookies, `auth_gate` for access control, and `rotate_session()` to
prevent session fixation. See the [security guide](docs/security.md) for the threat
model and production checklist, and [architecture](docs/architecture.md) for how
mywicked fits with a reverse proxy (TLS, rate limiting) and backend services.

## Known limitations

- Each long-poll holds a server thread for up to `options.event_poll_timeout` (default 5 s).
  By default 16 threads, at most 12 of them long-polling (`options.max_event_polls`), so
  clicks always get a thread; tabs over the limit re-poll every 2 s. Raise `options.threads`
  if you have many tabs. Locking is **per-page**: requests to
  different page instances in the same session run concurrently.
- For >1000 concurrent connections, swap cpp-httplib for an async server (Drogon,
  Boost.Beast/Asio, uWebSockets, or mongoose for embedded) — see
  [server host docs](docs/server-host.md#scaling-beyond-the-built-in-server).
- Back-button versions require the page to implement `save()` / `restore()`; pages that
  don't will always render the latest state (a warning is logged on first `?N.M` access).
- htmx 2.0.4 is compiled in and served at `/_mw/htmx.min.js` (works offline). Override with
  `options.htmx_bundle` or `options.htmx_src`; build with `-DMW_EMBED_HTMX=OFF` to leave it out.

## License

[0BSD](LICENSE): use, copy, modify and distribute freely, no attribution required.
Dependencies keep their own licenses: [cpp-httplib](https://github.com/yhirose/cpp-httplib)
(MIT, fetched at build time) and [htmx](https://htmx.org) (0BSD, vendored in `third_party/htmx`).
