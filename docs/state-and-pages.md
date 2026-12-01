# State and pages

State lives at three scopes:

| Scope | How | Lifetime |
|---|---|---|
| Session | `session().get<T>()` | shared by every page of a visitor (server) or every mount (WASM) |
| Page | members of a `Page` subclass, or the `S` of `mount<S>(name, view)` | one page instance (`/path?N` on the server) |
| Widget | `ui.state<T>("key")` | as long as the widget renders (dropped by the sweep otherwise) |

```cpp
struct TodoList { std::vector<Todo> items; int next_id = 1; };

class TodoPage : public mw::Page {
    void render(mw::Ui& ui) override {
        auto& list = session().get<TodoList>();   // session scope
        // ...
        bool& editing = ui.state<bool>("editing");  // widget scope (per ID scope)
    }
    std::string draft_;   // page scope
};
```

`ui.state<T>(key)` is keyed by the current ID scope, so `push_id(item.id)` gives each
item its own slot.

## Pages

Subclass `mw::Page` for full control, or use `mount<S>(name, view, title)` with a plain
state struct:

```cpp
mw::PageRegistry registry;                       // mw::Application and mw::wasm::Host are one
registry.mount<MyPage>("/todo");                 // class derived from mw::Page
registry.mount<Counter>("/", counter_view, "Counter");  // state struct + view function
```

`mw::Page` members:

```cpp
std::string title() const override;          // <title> / browser tab
void on_init() override;                     // once, after construction; session()/param() available
void render(Ui& ui) override;                // the view
```

Inside a page:

- `session().get<T>()` — session state.
- `param(name)` — a parameter the page was created with (URL query on the server,
  mount options in WebAssembly).
- `invalidate()` — ask the host to re-render after state changed outside an event
  (a timer, a background job). The server pushes the changed regions over the page's
  event stream and may call it from any thread; WASM schedules a re-render.
- `redirect(url)` — navigate the browser elsewhere once the event finishes.
- `cookie(name)` — a cookie the current request carried ("" if none).
- `remote_addr()` — the client's address as the host sees it.
- `set_cookie({.name = "token", .value = "abc", .max_age = 60})` — sent with the
  event's response, also when it redirects. Call it in the dispatch pass; cookies set
  during `on_init` or a pushed refresh have no response to travel with.

`Cookie` fields: `name`, `value`, `max_age` (seconds; negative = session cookie;
0 = delete), `path = "/"`, `http_only = true`, `secure = false`, `same_site = "Lax"`.
`mw::set_cookie_header(c)` renders the `Set-Cookie` value.

## The runtime (host-neutral core)

`PageRuntime` runs one page instance's request cycle — dispatch pass, render pass,
region diff — and returns HTML. Hosts only move events in and HTML out:

- `render()` — full root for a fresh browser view; resets region tracking.
- `handle(Event{target, values})` — applies an event, returns the changed regions.
- `refresh()` — re-renders after `invalidate()`, returns the changed regions.
- `resync()` — full root as an out-of-band swap, for a browser whose DOM is unknown.
- `version()` / `current(v)` — render versions, so hosts can ignore stale events.

`Event` is what the browser sent: the DOM id of the widget that fired, plus every
input value on the page (`name -> value`).
