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
#include <memory>
#include <string>

namespace mw {

class Application : public PageRegistry {
public:
    struct Options {
        std::size_t max_pages_per_session = 20;
        std::chrono::minutes session_timeout{30};
        // Where pages load htmx from. To work offline, serve() a copy and point this at it.
        std::string htmx_src = "https://unpkg.com/htmx.org@2.0.4/dist/htmx.min.js";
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

    // Serves until the process is stopped.
    void listen(const std::string& host, int port);

    Options options;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mw
