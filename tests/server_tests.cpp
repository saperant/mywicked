// HTTP-level tests for mw::Application: a real server on a free port, driven the way a
// browser with htmx drives it (page load, event posts with the CSRF token, long polls).
#include <mw/app.hpp>

#include <httplib.h>

#include <atomic>
#include <future>
#include <thread>
#include <iostream>
#include <regex>
#include <string>

static int failures = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK(" #cond ") failed\n"; \
            ++failures;                                                                \
        }                                                                              \
    } while (0)

static bool contains(const std::string& haystack, std::string_view needle) {
    return haystack.find(needle) != std::string::npos;
}

static std::string match(const std::string& s, const std::string& pattern) {
    std::smatch m;
    return std::regex_search(s, m, std::regex(pattern)) ? m[1].str() : std::string();
}

struct Counter {
    int count = 0;
};

static std::atomic<int> external{0};  // state owned by "the program", not the page

static void counter_view(mw::Ui& ui, Counter& c) {
    ui.region("value", [&] { ui.textf("Count: {}", c.count); });
    ui.region("external", [&] { ui.textf("External: {}", external.load()); });
    if (ui.button("+")) ++c.count;
}

static void other_view(mw::Ui& ui, Counter&) { ui.text("other"); }

int main() {
    mw::Application app;
    app.options.event_poll_timeout = std::chrono::seconds(1);
    app.mount<Counter>("/", counter_view, "Counter");
    app.mount<Counter>("/other", other_view, "Other");
    app.add_script("window.mwTestScript = 1;");

    int port = app.start("127.0.0.1", 0);
    CHECK(port > 0);

    httplib::Client http("127.0.0.1", port);
    http.set_read_timeout(5, 0);

#ifdef MW_EMBED_HTMX
    // htmx is compiled in and served by the app, so pages work with no setup.
    {
        auto r = http.Get("/_mw/htmx.min.js");
        CHECK(r && r->status == 200);
        CHECK(r && r->body.size() > 10000 && contains(r->body, "htmx"));
    }
#endif
    // The client script and add_script() code are files, not inline scripts.
    {
        auto r = http.Get("/_mw/client.js");
        CHECK(r && r->status == 200 && contains(r->body, "_mw_csrf"));
        auto a = http.Get("/_mw/app.js");
        CHECK(a && a->status == 200 && contains(a->body, "mwTestScript"));
    }

    // WebAssembly canvas modules registered with the process are served with the
    // right types, revalidated by ETag; unknown ones are 404.
    {
        mw::register_wasm_module("testmod", "export default 1;", std::string("\0asm\1\0\0\0", 8));
        auto js = http.Get("/_mw/wasm/testmod.js");
        CHECK(js && js->status == 200 && js->body == "export default 1;");
        CHECK(js && contains(js->get_header_value("Content-Type"), "javascript"));
        auto wasm = http.Get("/_mw/wasm/testmod.wasm");
        CHECK(wasm && wasm->status == 200 && wasm->body.size() == 8);
        CHECK(wasm && wasm->get_header_value("Content-Type") == "application/wasm");
        auto etag = wasm ? wasm->get_header_value("ETag") : "";
        CHECK(!etag.empty());
        auto again = http.Get("/_mw/wasm/testmod.wasm", {{"If-None-Match", etag}});
        CHECK(again && again->status == 304);
        auto missing = http.Get("/_mw/wasm/nope.js");
        CHECK(missing && missing->status == 404);
    }

    // GET / creates page instance 1 and redirects there, setting the session cookie.
    std::string cookie;
    {
        auto r = http.Get("/");
        CHECK(r && r->status >= 300 && r->status < 400);
        CHECK(r && r->get_header_value("Location") == "/?1");
        cookie = r ? match(r->get_header_value("Set-Cookie"), "(mw_sid=[0-9a-f]+)") : "";
        CHECK(!cookie.empty());
    }
    httplib::Headers with_cookie{{"Cookie", cookie}};

    std::string page;
    {
        auto r = http.Get("/?1", with_cookie);
        CHECK(r && r->status == 200);
        page = r ? r->body : "";
        CHECK(contains(page, "Count: 0"));
        // The default CSP allows only same-origin scripts, so the page must have no inline script.
        CHECK(r && contains(r->get_header_value("Content-Security-Policy"), "script-src 'self'"));
        // ...and WebAssembly compilation, for wasm_canvas(), without JavaScript eval.
        CHECK(r && contains(r->get_header_value("Content-Security-Policy"), "'wasm-unsafe-eval'"));
        CHECK(r && !contains(r->get_header_value("Content-Security-Policy"), "'unsafe-eval'"));
        CHECK(!std::regex_search(page, std::regex("<script>[^<]")));
        CHECK(contains(page, "src=\"/_mw/client.js\""));
        CHECK(contains(page, "src=\"/_mw/app.js\""));
    }
    auto csrf = match(page, "data-csrf=\"([0-9a-f]+)\"");
    auto version = match(page, "data-version=\"([0-9]+)\"");
    auto plus = match(page, "hx-post=\"(/_mw/1/w[0-9a-f]+)\"[^>]*>\\+<");
    CHECK(!csrf.empty());
    CHECK(!version.empty());
    CHECK(!plus.empty());

    // An event without the CSRF token is rejected.
    {
        auto r = http.Post(plus, with_cookie, httplib::Params{{"_mw_v", version}});
        CHECK(r && r->status == 403);
    }
    // A click with the token applies and returns only the changed region.
    {
        auto r = http.Post(plus, with_cookie, httplib::Params{{"_mw_csrf", csrf}, {"_mw_v", version}});
        CHECK(r && r->status == 200);
        CHECK(r && contains(r->body, "Count: 1"));
        CHECK(r && !contains(r->body, "External:"));
    }

    // invalidate() pushes the program's state to the page's long poll.
    external = 5;
    app.invalidate();
    {
        auto r = http.Get("/_mw/1/events?since=0", with_cookie);
        CHECK(r && r->status == 200);
        CHECK(r && contains(r->body, "External: 5"));
        // The client polls on from the push generation, not the render version.
        CHECK(r && r->get_header_value("X-MW-Generation") == "1");
    }
    // invalidate("/other") leaves pages mounted elsewhere alone: the poll times out.
    external = 6;
    app.invalidate("/other");
    {
        auto r = http.Get("/_mw/1/events?since=1", with_cookie);
        CHECK(r && r->status == 204);
    }
    app.invalidate("/");
    {
        auto r = http.Get("/_mw/1/events?since=1", with_cookie);
        CHECK(r && r->status == 200 && contains(r->body, "External: 6"));
    }

    // Poll cap: with 6 threads, only 2 long polls may wait (4 threads stay free), the
    // rest are told to come back later, and clicks still get through.
    {
        mw::Application small;
        small.options.threads = 6;
        small.options.event_poll_timeout = std::chrono::seconds(3);
        small.mount<Counter>("/", counter_view);
        int sp = small.start("127.0.0.1", 0);
        httplib::Client c("127.0.0.1", sp);
        auto first = c.Get("/");
        httplib::Headers ck{{"Cookie", first ? match(first->get_header_value("Set-Cookie"), "(mw_sid=[0-9a-f]+)") : ""}};
        auto body = c.Get("/?1", ck);
        std::string html = body ? body->body : "";
        auto poll = [&] {
            httplib::Client pc("127.0.0.1", sp);
            pc.set_read_timeout(10, 0);
            return pc.Get("/_mw/1/events?since=100", ck);
        };
        auto p1 = std::async(std::launch::async, poll);
        auto p2 = std::async(std::launch::async, poll);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        auto p3 = c.Get("/_mw/1/events?since=100", ck);
        CHECK(p3 && p3->status == 204 && p3->get_header_value("Retry-After") == "2");
        auto click = c.Post(match(html, "hx-post=\"(/_mw/1/w[0-9a-f]+)\"[^>]*>\\+<"), ck,
                            httplib::Params{{"_mw_csrf", match(html, "data-csrf=\"([0-9a-f]+)\"")},
                                            {"_mw_v", match(html, "data-version=\"([0-9]+)\"")}});
        CHECK(click && click->status == 200 && contains(click->body, "Count: 1"));
        p1.get();
        p2.get();
        small.stop();
    }

    // stop() shuts the background server down and joins its thread.
    app.stop();
    {
        httplib::Client after("127.0.0.1", port);
        after.set_connection_timeout(1, 0);
        CHECK(!after.Get("/_mw/client.js"));
    }

    // stop() right after start() must not be lost (it once left the server running forever).
    for (int i = 0; i < 20; ++i) {
        mw::Application quick;
        quick.mount<Counter>("/", counter_view);
        CHECK(quick.start("127.0.0.1", 0) > 0);
        quick.stop();
    }

    if (failures) {
        std::cerr << failures << " server check(s) failed\n";
        return 1;
    }
    std::cout << "server tests passed\n";
    return 0;
}
