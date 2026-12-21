#pragma once
// Layer 2 server host: serves pages over HTTP, with htmx in the browser.
//
//   struct Counter { int n = 0; };
//   mw::Application app;
//   app.mount<Counter>("/", [](mw::Ui& ui, Counter& c) {
//       if (ui.button("+")) ++c.n;
//   });
//   app.listen("127.0.0.1", 8080);
//
// Each visit creates a page instance at a Wicket-style `/path?N` URL, so a
// reload keeps its state. Requests from one session are serialized, so views
// never need locking.

#include "mw/page.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace httplib {
class Server;
}

namespace mw {

// A plain HTTP request for route() handlers (JSON APIs, health checks, files).
struct HttpRequest {
    std::string method;
    std::string path;
    Params query;                      // query string and urlencoded form fields
    std::vector<std::string> matches;  // regex groups of the route pattern; [0] is the whole path
    std::string body;
    RequestInfo info;                  // cookies, client address
    std::vector<std::pair<std::string, std::string>> headers;

    // First header with this name (case-insensitive), or "".
    std::string header(std::string_view name) const;
    std::string param(std::string_view name) const;
};

struct HttpResponse {
    int status = 200;
    std::string body;
    std::string content_type = "text/plain; charset=utf-8";
    std::vector<std::pair<std::string, std::string>> headers;
    std::vector<Cookie> cookies;
};

using RouteHandler = std::function<void(const HttpRequest&, HttpResponse&)>;

// Makes a WebAssembly canvas module available to every Application in the
// process, served at /_mw/wasm/<name>.js and /_mw/wasm/<name>.wasm for
// Ui::wasm_canvas(). mywicked_add_wasm_module() in CMake calls it at startup
// with the files it compiled into the program; call it yourself to serve a
// module built elsewhere. The bytes are copied; a second call with the same
// name replaces the module, also while serving.
void register_wasm_module(std::string_view name, std::string_view js, std::string_view wasm);

// Pluggable session persistence. The default (nullptr) keeps sessions in
// memory. Implement load/save to persist sessions externally (Redis, DB, …).
// save() is called after every request that touched the session; load() is
// called when a session cookie arrives but no in-memory entry exists.
class SessionStore {
public:
    virtual ~SessionStore() = default;
    // Opaque serialized session data (format is up to the implementation).
    virtual std::string load(const std::string& /*session_id*/) { return {}; }
    virtual void save(const std::string& /*session_id*/, const std::string& /*data*/) {}
    virtual void remove(const std::string& /*session_id*/) {}
};

class Application : public PageRegistry {
public:
    struct Options {
        std::size_t max_pages_per_session = 20;
        // Page version history depth for back-button support (?N.M URLs). 0 = disabled.
        std::size_t page_history_versions = 20;
        std::chrono::minutes session_timeout{30};
        // Where pages load htmx from. Default: served by the app itself at
        // /_mw/htmx.min.js from `htmx_bundle` (offline-friendly). Set to a CDN URL
        // or serve() your own copy to override.
        std::string htmx_src = "/_mw/htmx.min.js";
        // The htmx JavaScript served at /_mw/htmx.min.js when htmx_src points there.
        // Empty = the htmx 2.0.4 compiled into mw_server (CMake option MW_EMBED_HTMX, on by
        // default); 404 if that was turned off.
        std::string htmx_bundle;
        // Server threads. Each open tab holds one while its long poll waits; clicks and
        // page loads need free ones. 16 suits a small board; raise it for many tabs.
        std::size_t threads = 16;
        // Max concurrent long-poll event streams across all sessions. Excess polls get a
        // 204 with Retry-After, and that tab re-polls a couple of seconds later (it misses
        // no pushes, they arrive late). Unset = threads - 4, so 4 threads always stay free
        // for clicks and page loads. 0 = unlimited.
        std::optional<std::size_t> max_event_polls;
        // How long a long-poll waits for an invalidate before returning 204.
        std::chrono::seconds event_poll_timeout{5};
        // Security headers sent with every HTML response. Set to empty to disable.
        // 'wasm-unsafe-eval' lets pages compile WebAssembly (Ui::wasm_canvas());
        // it does not allow eval() of JavaScript.
        // Defaults are safe for most deployments; behind a TLS-terminating proxy
        // you may want HSTS enabled.
        std::string content_security_policy =
            "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; style-src 'self' 'unsafe-inline'; "
            "img-src 'self' data:; connect-src 'self'; frame-ancestors 'self'; "
            "base-uri 'self'; form-action 'self'";
        std::string referrer_policy = "strict-origin-when-cross-origin";
        bool hsts = false;  // enable when serving over HTTPS
        // Mark the session cookie Secure (sent only over HTTPS). Enable behind TLS.
        bool secure_cookies = false;
        // Require a logged-in session for all mounted pages. The page decides what
        // "logged in" means via Session::get<bool>("mw:auth"). nullptr = no auth gate.
        std::function<bool(const Session&)> auth_gate = nullptr;
        // Take the client address from X-Forwarded-For (behind a reverse proxy).
        bool trust_forwarded_for = false;
        // Extra markup for every page's <head> (meta tags, icons, fonts).
        std::string head_html;
        // External session persistence; nullptr = in-memory only.
        SessionStore* session_store = nullptr;
    };

    Application();
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Appended to the built-in stylesheet on every page.
    void add_css(std::string_view css);
    // Run on every page after the built-in script.
    void add_script(std::string_view js);
    // A fixed file at `path` (say a copy of htmx), with a long cache lifetime: give
    // the path a version, as "/_mw/htmx-2.0.4.min.js".
    void serve(std::string path, std::string body, std::string content_type);

    // A handler outside the page machinery. `method` is GET, POST, PUT, PATCH or
    // DELETE; `pattern` is a regex matched against the whole path, its groups
    // land in HttpRequest::matches. Routes are matched before pages.
    void route(std::string method, std::string pattern, RouteHandler handler);

    // Rotate the caller's session ID and CSRF token (call after successful login
    // to prevent session fixation). Sets a new Set-Cookie header on `res`.
    // Returns the new session ID, or empty if no session exists.
    std::string rotate_session(const HttpRequest& req, HttpResponse& res);

    // Serves until stop() is called or the process ends.
    void listen(const std::string& host, int port);
    // Embedding: binds now and serves on a background thread, so the caller keeps its own
    // main loop. Port 0 picks a free port. Returns the bound port; throws if binding fails.
    // stop() (or the destructor) shuts the server down and joins the thread; call it from
    // your own thread, not from a view or route handler.
    int start(const std::string& host, int port);
    // Makes listen() return, or ends a start()ed server. Callable from any thread.
    void stop();

    // Re-renders every open page instance, or only those mounted at `mount`, and pushes the
    // changed regions to their browsers. Call it from any thread after your program's state
    // changes. Views run on server threads, so guard state they share with your own threads.
    void invalidate(std::string_view mount = {});

    Options options;

private:
    void configure_(httplib::Server& server);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mw
