# Server host (`mw/app.hpp`)

Serves pages over HTTP with htmx in the browser.

```cpp
mw::Application app;
app.mount<Counter>("/", counter_view, "Counter");
app.mount<TodoPage>("/todo");
app.listen("127.0.0.1", 8080);   // blocks until app.stop() or process end
```

## Pages and URLs

- `GET /todo` creates a page instance and redirects to `/todo?N` (as Wicket does), so
  reloads keep that instance's state. Sessions are identified by the `mw_sid` cookie
  (`HttpOnly; SameSite=Lax`) and live in memory.
- Widget events are `POST /_mw/<N>/<widget-id>`; the response carries the changed
  regions as `hx-swap-oob` fragments. Each response bumps the page's render version
  (kept in `#mw-meta`, echoed back by htmx): an event from an older render (a second
  tab on the same `/todo?3`) is ignored and the whole page is re-sent to that tab.
- Server push: `Page::invalidate()` from any thread re-renders under the session lock.
  The browser long-polls `GET /_mw/<N>/events?since=G` (each poll holds a server thread
  for at most ~5 s, then the client re-polls). All tabs of a page instance receive the
  same push. Pushes do not make the browser's view stale: a click that crosses one in
  flight is still applied.
- Requests from one session are serialized, so views never need locking.

## Routes, static files, head

```cpp
// Plain HTTP beside pages; matched before pages. method is GET/POST/PUT/PATCH/DELETE,
// pattern is a regex over the whole path, groups land in req.matches.
app.route("GET", R"(/api/hello/(\w+))", [](const mw::HttpRequest& req, mw::HttpResponse& res) {
    res.content_type = "application/json";
    res.body = std::format(R"({{"hello":"{}"}})", req.matches.at(1));
});

app.serve("/_mw/htmx-2.0.4.min.js", htmx_source, "text/javascript");  // fixed file, long cache
app.add_css(".todo.done { text-decoration: line-through; }");         // appended to the built-in CSS
app.add_script("console.log('hi')");                                  // after the built-in script
```

`HttpRequest`: `method`, `path`, `query`, `matches`, `body`, `info` (cookies, remote
addr), `headers`, `header(name)` (case-insensitive), `param(name)`.
`HttpResponse`: `status`, `body`, `content_type`, `headers`, `cookies`.

Pages see the request: `cookie(name)`, `remote_addr()`, `set_cookie({...})` in the
dispatch pass (sent with the event's response even when it redirects).

## Options

```cpp
app.options.max_pages_per_session = 20;          // oldest page instance is dropped
app.options.session_timeout = std::chrono::minutes{30};
app.options.htmx_src = "/_mw/htmx.min.js";  // default: htmx 2.0.4 compiled into mw_server
app.options.threads = 16;                        // server threads; each open tab holds one while it long-polls
app.options.max_event_polls = 12;                // default: threads - 4, so clicks always find a thread
app.options.trust_forwarded_for = true;           // behind a reverse proxy: use X-Forwarded-For
app.options.head_html = "<meta name='viewport' content='width=device-width'>";
app.options.session_store = &my_store;           // external session persistence (nullptr = in-memory)
```

htmx 2.0.4 is compiled into `mw_server` and served at `/_mw/htmx.min.js`, so pages work
offline and on devices with no internet access. To use another htmx, set
`app.options.htmx_bundle` to its source, or point `htmx_src` at a CDN. Configure with
`-DMW_EMBED_HTMX=OFF` to leave it out (about 50 KiB); you must then supply htmx yourself.

mywicked's own client script is served at `/_mw/client.js`, and scripts added with
`add_script()` at `/_mw/app.js`, so the default Content-Security-Policy (`script-src 'self'`)
needs no `'unsafe-inline'`.

`app.stop()` makes `listen()` return; callable from any thread.

### Embedding: `start()` and `invalidate()`

`app.start(host, port)` is `listen()` for programs that already have a main loop: it binds
immediately (throwing if it can't), serves on a background thread and returns the bound
port (pass 0 for a free one). `app.stop()` or the destructor shuts it down and joins the
thread; call it from your own thread, not from a handler.

`app.invalidate()` re-renders every open page instance and pushes the changed regions to
the browsers; `app.invalidate("/path")` limits it to pages mounted at that path. Call it
from any thread after your state changes. Views run on server threads, so protect state
shared with your own threads. See `examples/embed.cpp`.

## Security

- **CSRF**: every event POST carries a per-session token (embedded in `#mw-meta[data-csrf]`,
  sent as `_mw_csrf`); the server rejects mismatches with HTTP 403.
- **Session persistence**: implement `mw::SessionStore` and assign it to
  `options.session_store` to persist sessions externally (Redis, database, …).
  `load()` is called when a session cookie arrives with no in-memory entry;
  `save()` after every request that touched the session.

```cpp
// With redis-plus-plus (https://github.com/sewenew/redis-plus-plus):
#include <redis-plus-plus/redis++.h>

class RedisSessionStore : public mw::SessionStore {
public:
    explicit RedisSessionStore(std::string url) : redis_(url) {}

    std::string load(const std::string& id) override {
        auto val = redis_.get("mw:sess:" + id);
        return val.value_or("");
    }
    void save(const std::string& id, const std::string& data) override {
        redis_.set("mw:sess:" + id, data);
    }
    void remove(const std::string& id) override {
        redis_.del("mw:sess:" + id);
    }
private:
    sw::redis::Redis redis_;
};

// Usage:
//   RedisSessionStore store("redis://127.0.0.1:6379");
//   app.options.session_store = &store;
```

Note: `Session::save()` returns empty by default. To make `SessionStore` useful,
subclass `Session` and override `save()` / `restore()` to serialize your session
objects (e.g. `TodoList`, `User`), then use that subclass when constructing the session.

## Known limitations

- Each long-poll holds a server thread for up to `options.event_poll_timeout` (default 5 s).
  At most `options.max_event_polls` polls wait at once (default `threads - 4`, so 4 threads
  stay free for clicks and page loads). Tabs over the limit get 204 with `Retry-After: 2`
  and re-poll then; their pushes arrive late, never lost. Raise `options.threads` (default
  16) if you expect many tabs at once.
- Locking is per-page: requests to different page instances in the same session do not
  block each other. Session-level operations (page creation, session data) use a
  session-wide mutex.
- htmx is served by the app itself at `/_mw/htmx.min.js` (the compiled-in 2.0.4 unless
  `options.htmx_bundle` is set), so it works fully offline. Set `options.htmx_src` to a CDN
  URL or your own `serve()`d file to load it from elsewhere.

## Scaling beyond the built-in server

The built-in server (cpp-httplib) uses a thread-per-request model. For >1000 concurrent
connections, replace it with an async event-loop server:

| Library | Model | Notes |
|---|---|---|
| [Drogon](https://github.com/drogonframework/drogon) | async (epoll) | Drop-in C++ framework; move `Application` handlers to Drogon handlers |
| [Boost.Beast + Asio](https://www.boost.org/doc/libs/release/libs/beast/) | async (asio) | Header-only option; more wiring but no extra deps |
| [uWebSockets](https://github.com/uNetworking/uWebSockets) | async (libuv) | Fastest raw HTTP; C-style API |
| [mongoose](https://github.com/cesanta/mongoose) | single-thread event loop | Best for embedded (single file, ~200 KB) |

The mywicked layers (html/ui/page) are host-neutral — only `app.cpp` (the HTTP host)
needs to be ported. The `PageRuntime` event cycle and `Session` locking are unchanged.
