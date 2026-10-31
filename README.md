# mywicked

Server-side UI for C++20, combining ideas from Apache Wicket (stateful server
pages), immediate-mode GUIs (the UI is a function re-run per request; widgets
return events) and htmx (the wire protocol: HTML fragments over HTTP).

```cpp
struct Counter { int count = 0; };

void counter_view(mw::Ui& ui, Counter& c) {
    ui.region("value", [&] { ui.textf("Count: {}", c.count); });
    if (ui.button("+")) ++c.count;
}

int main() {
    mw::Application app;
    app.mount<Counter>("/", counter_view, "Counter");
    app.listen("127.0.0.1", 8080);
}
```

## Layers

| Layer | Header | What it is |
|---|---|---|
| 0 | `mw/html.hpp` | HTML tree (`Node`), builders (`div(cls("x"), ...)`), `hx::` attributes, escaping renderer |
| 1 | `mw/ui.hpp` | `Ui`: immediate-mode widgets, ID stack, regions, widget state; `RegionTracker` diffing |
| 2 | `mw/app.hpp` | `Application`, `Page`, `Session`: routing, page instances, sessions, HTTP (cpp-httplib) |

Each layer only depends on the one below; Layer 0 nodes can be added from any view with `ui.add(...)`.

## Request lifecycle

1. `GET /todo` creates a page instance and redirects to `/todo?N` (as Wicket does), so
   reloads keep that instance's state.
2. Every widget posts to `/_mw/N/<widget-id>`, including all inputs on the page
   (`hx-include="#mw-root"`).
3. The server runs the view twice:
   - **Dispatch**: applies input values; the widget that fired returns `true`; state changes.
   - **Render**: draws the new state. No IMGUI one-frame lag.
4. `RegionTracker` hashes each region's own content (nested regions stubbed out) and returns
   only changed regions as `hx-swap-oob` fragments. A region is also resent when one of its
   inputs no longer matches what the browser shows (e.g. a field cleared after submit).

Each response bumps the page's render version (kept in `#mw-meta` and echoed back on every
request). If an event comes from an older render, e.g. a second tab on the same `/todo?3`,
the event is ignored and the whole page is re-sent to that tab, so stale clicks and input
values never touch the state.

## State scopes

- **Session**: `session().get<T>()`, shared across pages.
- **Page**: members of a `Page` subclass, or the `S` of `mount<S>(path, view)`.
- **Widget**: `ui.state<T>("key")` under the current ID scope; dropped once the widget stops rendering.

## IDs

As in Dear ImGui: the label hashed with the enclosing `push_id()` / `region()` scopes.
`"Edit##3"` shows "Edit"; `"Edit###x"` hashes only "x". Duplicate IDs in one scope throw.
Use `push_id(item.id)` in loops; never rely on loop indices for lists that change.

## Gotchas

- Short-circuiting skips widgets: write `ui.button("Add") || submitted`, not `submitted || ui.button("Add")`.
- Don't erase from a container while iterating it in the view; record and erase after the loop.
- Side effects belong in the dispatch pass (inside `if (ui.button(...))`), which is where events fire.

## Build

```sh
cmake -S . -B build && cmake --build build -j
./build/mw_tests
./build/demo          # http://127.0.0.1:8080
```

## Known limitations

- Two tabs on the same page instance stay consistent, but the first click after switching
  tabs only resyncs that tab; it has to be repeated.
- No page versioning for the back button, no CSRF token (relies on `SameSite=Lax`), in-memory sessions only.
- htmx is loaded from unpkg (`Application::options.htmx_src`).
