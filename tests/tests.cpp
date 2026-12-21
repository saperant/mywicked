// Layer 0 and 1 tests. They drive views with the same two-pass cycle as
// mw::Application, minus HTTP.
#include <mw/mw.hpp>

#include <functional>
#include <iostream>

namespace h = mw::html;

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

// DOM id of the element whose opening tag precedes `marker`.
static std::string id_before(const std::string& html, std::string_view marker) {
    auto pos = html.find(marker);
    auto start = html.rfind(" id=\"", pos) + 5;
    return html.substr(start, html.find('"', start) - start);
}

struct Harness {
    std::function<void(mw::Ui&)> view;
    mw::StateStore store;
    mw::RegionTracker regions;

    std::string open() {
        mw::Ui ui(mw::Pass::Render, nullptr, "/ev/", store);
        view(ui);
        store.sweep();
        return regions.full(ui);
    }

    std::string fire(const mw::Event& ev) {
        {
            mw::Ui dispatch(mw::Pass::Dispatch, &ev, "/ev/", store);
            view(dispatch);
        }
        mw::Ui ui(mw::Pass::Render, &ev, "/ev/", store);
        view(ui);
        store.sweep();
        return regions.delta(ui);
    }
};

static void test_html() {
    using namespace h;
    auto s = to_string(div(cls("a\"b"), "x<y", raw("<b>"), input(checked()), el("script", "a<b")));
    CHECK(s == R"(<div class="a&quot;b">x&lt;y<b><input checked><script>a<b</script></div>)");
    CHECK(to_string(button(hx::post("/x"), hx::swap(hx::Swap::OuterHTML), "Go")) ==
          R"(<button hx-post="/x" hx-swap="outerHTML">Go</button>)");
}

static void test_counter_sends_only_changed_region() {
    int count = 0;
    Harness app{[&](mw::Ui& ui) {
        ui.heading("Counter");
        ui.region("value", [&] { ui.textf("Count: {}", count); });
        if (ui.button("+")) ++count;
    }};
    auto page = app.open();
    CHECK(contains(page, "Count: 0"));

    auto delta = app.fire({.target = id_before(page, ">+</button>")});
    CHECK(count == 1);
    CHECK(contains(delta, "Count: 1"));  // the render pass already sees the new value
    CHECK(contains(delta, "hx-swap-oob"));
    CHECK(!contains(delta, "mw-root"));  // unchanged root is not re-sent

    CHECK(app.fire({.target = "nothing"}).empty());
}

static void test_input_binding() {
    std::string name, greeting;
    Harness app{[&](mw::Ui& ui) {
        ui.input_text("Name", name);
        if (ui.button("Greet")) greeting = "Hi " + name;
        ui.text(greeting);
    }};
    auto page = app.open();
    auto input_id = id_before(page, " name=\"");
    auto delta = app.fire({.target = id_before(page, ">Greet<"), .values = {{input_id, "Bob"}}});
    CHECK(name == "Bob");
    CHECK(contains(delta, "Hi Bob"));
    CHECK(contains(delta, R"(value="Bob")"));
}

static void test_cleared_input_is_resent() {
    std::string draft;
    std::vector<std::string> items;
    Harness app{[&](mw::Ui& ui) {
        ui.region("add", [&] {
            if (ui.input_text("##new", draft, {.submit_on_enter = true})) {
                items.push_back(draft);
                draft.clear();
            }
        });
        ui.region("other", [&] { ui.text("static"); });
    }};
    auto page = app.open();
    auto id = id_before(page, " name=\"");
    // The server rendered value="" before and after, but the browser shows
    // "milk", so the region must still be swapped.
    auto delta = app.fire({.target = id, .values = {{id, "milk"}}});
    CHECK(items.size() == 1);
    CHECK(contains(delta, R"(value="")"));
    CHECK(!contains(delta, "static"));
}

static void test_checkbox() {
    bool on = false;
    Harness app{[&](mw::Ui& ui) { ui.checkbox("On", on); }};
    auto page = app.open();
    auto id = id_before(page, " type=\"checkbox\"");
    app.fire({.target = id, .values = {{id, "1"}, {id + "~", "0"}}});
    CHECK(on);
    // Another widget's event carries the box's state too, in any order.
    app.fire({.target = "elsewhere", .values = {{id + "~", "0"}, {id, "1"}}});
    CHECK(on);
    app.fire({.target = id, .values = {{id + "~", "0"}}});  // unticked: only the marker
    CHECK(!on);
    app.fire({.target = id, .values = {{id, "0"}}});  // an explicit 0 still works
    CHECK(!on);
}

static void test_duplicate_ids_throw() {
    Harness app{[](mw::Ui& ui) {
        ui.button("X");
        ui.button("X");
    }};
    bool threw = false;
    try {
        app.open();
    } catch (const std::logic_error&) {
        threw = true;
    }
    CHECK(threw);

    Harness ok{[](mw::Ui& ui) {
        ui.button("X##1");
        ui.button("X##2");
        for (int i = 0; i < 2; ++i) {
            auto scope = ui.push_id(i);
            ui.button("X");
        }
    }};
    ok.open();
}

static void test_widget_state_lifetime() {
    std::vector<int> items{1, 2};
    Harness app{[&](mw::Ui& ui) {
        for (int id : items) {
            auto scope = ui.push_id(id);
            int& clicks = ui.state<int>("clicks");
            if (ui.button("Click")) ++clicks;
            ui.textf("item {} clicks {}", id, clicks);
        }
    }};
    auto page = app.open();
    auto delta = app.fire({.target = id_before(page, ">Click<")});
    CHECK(contains(delta, "item 1 clicks 1"));
    CHECK(contains(delta, "item 2 clicks 0"));
    CHECK(app.store.size() == 2);

    items = {2};  // item 1 unmounts: its state is dropped
    app.fire({.target = "nothing"});
    CHECK(app.store.size() == 1);
}

struct Counter {
    int n = 0;
};

static void counter_view(mw::Ui& ui, Counter& c) {
    ui.region("value", [&] { ui.textf("n={}", c.n); });
    if (ui.button("+")) ++c.n;
}

static void test_page_runtime() {
    mw::PageRegistry registry;
    registry.mount<Counter>("counter", counter_view);
    mw::Session session;
    mw::PageRuntime rt((*registry.find("counter"))(), session, {.root_id = "app", .event_url = "/ev/"});

    auto page = rt.render().html;
    CHECK(contains(page, R"(<div id="app" class="mw-root")"));
    CHECK(rt.version() == 1);

    auto up = rt.handle({.target = id_before(page, ">+</button>")});
    CHECK(contains(up.html, "n=1"));
    CHECK(!contains(up.html, R"(id="app")"));
    CHECK(rt.version() == 2);

    auto resync = rt.resync().html;
    CHECK(contains(resync, R"(<div id="app" class="mw-root")") && contains(resync, "hx-swap-oob"));
}

static void test_roots_have_distinct_ids() {
    mw::Session session;
    auto make = [&](std::string root) {
        return mw::PageRuntime(std::make_unique<mw::StatePage<Counter>>(counter_view, "c"), session,
                               {.root_id = std::move(root)});
    };
    auto a = make("a").render().html;
    auto b = make("b").render().html;
    CHECK(id_before(a, ">+</button>") != id_before(b, ">+</button>"));
}

class Ticker : public mw::Page {
public:
    void render(mw::Ui& ui) override { ui.textf("ticks={}", ticks); }
    void tick() {
        ++ticks;
        invalidate();
    }
    int ticks = 0;
};

static void test_invalidate_refresh() {
    mw::Session session;
    auto page = std::make_unique<Ticker>();
    auto* ticker = page.get();
    mw::PageRuntime rt(std::move(page), session, {});
    int calls = 0;
    rt.on_invalidate([&] { ++calls; });
    rt.render();
    ticker->tick();
    CHECK(calls == 1);
    CHECK(contains(rt.refresh().html, "ticks=1"));
}

static void test_pushes_keep_views_current() {
    mw::Session session;
    auto page = std::make_unique<Ticker>();
    auto* ticker = page.get();
    mw::PageRuntime rt(std::move(page), session, {});
    rt.render();
    auto seen = rt.version();  // what the browser shows
    ticker->tick();
    rt.refresh();  // pushed
    CHECK(rt.version() > seen);
    CHECK(rt.current(seen));           // a click that crossed the push is not stale
    CHECK(rt.current(rt.version()));   // nor one after it
    rt.resync();                       // an event response settles the view
    CHECK(!rt.current(seen));          // an older view now is stale
}

static void test_action_and_value() {
    int clicks = 0;
    std::string with;
    Harness app{[&](mw::Ui& ui) {
        auto row = h::el("tr", h::td("a row"));
        if (ui.action("row-1", row)) {
            ++clicks;
            if (auto v = ui.value("shift")) with = *v;
        }
        ui.add(std::move(row));
    }};
    auto page = app.open();
    CHECK(contains(page, "<tr id=\""));
    CHECK(contains(page, "hx-post=\"/ev/w"));
    auto id = id_before(page, "><td>a row");
    app.fire({.target = id, .values = {{"shift", "true"}}});
    CHECK(clicks == 1);
    CHECK(with == "true");
    app.fire({.target = "other"});
    CHECK(clicks == 1);
}

static void test_unscoped_regions_keep_widget_ids() {
    bool wrap = false;
    Harness app{[&](mw::Ui& ui) {
        auto body = [&] { ui.button("Go###go"); };
        if (wrap) ui.region("outer", body, {.scope = false});
        else body();
    }};
    auto plain = id_before(app.open(), ">Go</button>");
    wrap = true;
    auto wrapped = id_before(app.open(), ">Go</button>");
    CHECK(plain == wrapped);
}

// DOM id of the element named by `name="..."` that follows `marker`.
static std::string name_after(const std::string& html, std::string_view marker) {
    auto pos = html.find(marker);
    auto start = html.find(" name=\"", pos) + 7;
    return html.substr(start, html.find('"', start) - start);
}

static void test_select() {
    std::string v = "b";
    Harness app{[&](mw::Ui& ui) { ui.select("Pick", v, {{"a", "A"}, {"b", "B"}}); }};
    auto page = app.open();
    CHECK(contains(page, R"(<option value="b" selected>B</option>)"));
    CHECK(contains(page, R"(hx-trigger="change")"));
    auto id = name_after(page, "<select");
    app.fire({.target = id, .values = {{id, "a"}}});
    CHECK(v == "a");
    app.fire({.target = id, .values = {{id, "zzz"}}});  // not an option: ignored
    CHECK(v == "a");
}

static void test_input_number() {
    int v = 5;
    Harness app{[&](mw::Ui& ui) { ui.input_number("N", v, {.min = 0, .max = 10}); }};
    auto page = app.open();
    CHECK(contains(page, R"(type="number" value="5")"));
    auto id = name_after(page, "<input");
    app.fire({.target = "x", .values = {{id, "42"}}});
    CHECK(v == 10);  // clamped
    app.fire({.target = "x", .values = {{id, "abc"}}});
    CHECK(v == 10);  // ignored
    auto out = app.fire({.target = "x", .values = {{id, "3"}}});
    CHECK(v == 3);
}

static void test_textarea_and_link() {
    std::string v = "a<b";
    Harness app{[&](mw::Ui& ui) {
        ui.textarea("##t", v);
        ui.link("Home", "/home?x=1&y=2");
    }};
    auto page = app.open();
    CHECK(contains(page, "a&lt;b</textarea>"));
    CHECK(contains(page, R"(<a href="/home?x=1&amp;y=2">Home</a>)"));
    auto id = name_after(page, "<textarea");
    app.fire({.target = "x", .values = {{id, "new"}}});
    CHECK(v == "new");
}

class CookiePage : public mw::Page {
public:
    void on_init() override { seen = cookie("token"); }
    void render(mw::Ui& ui) override {
        ui.textf("addr={}", remote_addr());
        if (ui.button("Login")) {
            set_cookie({.name = "token", .value = "abc", .max_age = 60});
            redirect("/home");
        }
    }
    std::string seen;
};

static void test_cookies() {
    mw::Session session;
    auto page = std::make_unique<CookiePage>();
    auto* p = page.get();
    mw::PageRuntime rt(std::move(page), session,
                       {.event_url = "/ev/", .request = {.cookies = {{"token", "old"}}, .remote_addr = "1.2.3.4"}});
    CHECK(p->seen == "old");
    auto html = rt.render().html;
    CHECK(contains(html, "addr=1.2.3.4"));
    rt.set_request({.remote_addr = "5.6.7.8"});
    auto up = rt.handle({.target = id_before(html, ">Login</button>")});
    CHECK(up.redirect == "/home");
    CHECK(up.cookies.size() == 1);
    CHECK(mw::set_cookie_header(up.cookies.at(0)) == "token=abc; Path=/; Max-Age=60; HttpOnly; SameSite=Lax");
    CHECK(rt.render().cookies.empty());
    CHECK(contains(rt.render().html, "addr=5.6.7.8"));
}

class PersistPage : public mw::Page {
public:
    void render(mw::Ui& ui) override { ui.textf("n={}", n); }
    std::string save() const override { return std::to_string(n); }
    void restore(std::string_view data) override {
        int v = 0;
#ifdef __EMSCRIPTEN__
        // emscripten 3.1.61 libc++ lacks std::from_chars for int; use strtol.
        v = static_cast<int>(std::strtol(std::string(data).c_str(), nullptr, 10));
#else
        auto [end, ec] = std::from_chars(data.data(), data.data() + data.size(), v);
        if (ec == std::errc()) n = v;
        return;
#endif
        n = v;
    }
    int n = 0;
};

class PersistSession : public mw::Session {
public:
    std::string save() const override { return token; }
    void restore(std::string_view data) override { token = std::string(data); }
    std::string token = "default";
};

static void test_save_restore() {
    PersistSession session;
    auto page = std::make_unique<PersistPage>();
    auto* p = page.get();
    mw::PageRuntime rt(std::move(page), session, {});

    rt.render();
    p->n = 42;
    session.token = "abc123";
    auto saved = rt.save();
    CHECK(!saved.empty());

    // A fresh runtime restores from the saved string.
    PersistSession session2;
    auto page2 = std::make_unique<PersistPage>();
    auto* p2 = page2.get();
    mw::PageRuntime rt2(std::move(page2), session2, {});
    rt2.restore(saved);
    CHECK(p2->n == 42);
    CHECK(session2.token == "abc123");

    // Empty restore is a no-op.
    mw::PageRuntime rt3(std::make_unique<PersistPage>(), session, {});
    rt3.restore("");
    CHECK(contains(rt3.render().html, "n=0"));
}

static void test_page_version_history() {
    mw::Session session;
    auto page = std::make_unique<PersistPage>();
    auto* p = page.get();
    mw::PageRuntime rt(std::move(page), session, {});
    rt.enable_history(10);

    rt.render();
    p->n = 1;
    rt.handle({.target = "x"});  // version 2
    p->n = 2;
    rt.handle({.target = "x"});  // version 3
    CHECK(rt.version() == 3);
    CHECK(rt.has_version(1));
    CHECK(rt.has_version(2));
    CHECK(rt.has_version(3));

    // render_at(2) shows the state as of version 2 without changing current version.
    auto up = rt.render_at(2);
    CHECK(contains(up.html, "n=1"));
    CHECK(rt.version() == 3);  // version unchanged

    // render_at with unknown version falls back to latest.
    auto up2 = rt.render_at(99);
    CHECK(contains(up2.html, "n=2"));

    // History is capped.
    mw::PageRuntime rt2(std::make_unique<PersistPage>(), session, {});
    rt2.enable_history(2);
    for (int i = 0; i < 5; ++i) rt2.handle({.target = "x"});
    CHECK(rt2.version() == 5);
    CHECK(!rt2.has_version(1));
    CHECK(!rt2.has_version(2));
    CHECK(rt2.has_version(4));
    CHECK(rt2.has_version(5));
}

static void test_radio_group() {
    std::string v = "a";
    Harness app{[&](mw::Ui& ui) {
        ui.radio_group("Pick", v, {{"a", "Apple"}, {"b", "Banana"}, {"c", "Cherry"}});
    }};
    auto page = app.open();
    CHECK(contains(page, R"(type="radio")"));
    CHECK(contains(page, R"(value="a" checked)"));
    CHECK(contains(page, R"(hx-trigger="change")"));
    CHECK(contains(page, ">Banana</label>"));
    // Find the group name (the shared name attribute of all radios)
    auto pos = page.find(R"(type="radio")");
    auto name_start = page.find("name=\"", pos) + 6;
    auto group_name = page.substr(name_start, page.find('"', name_start) - name_start);
    app.fire({.target = "x", .values = {{group_name, "b"}}});
    CHECK(v == "b");
    app.fire({.target = "x", .values = {{group_name, "zzz"}}});  // not an option
    CHECK(v == "b");
}

static void test_table() {
    Harness app{[&](mw::Ui& ui) {
        ui.table({"Name", "Age"}, [&](auto add_row) {
            add_row({h::td("Alice"), h::td("30")});
            add_row({h::td("Bob"), h::td("25")});
        });
    }};
    auto page = app.open();
    CHECK(contains(page, "<table"));
    CHECK(contains(page, "<th>Name</th>"));
    CHECK(contains(page, "<th>Age</th>"));
    CHECK(contains(page, "<td>Alice</td>"));
    CHECK(contains(page, "<td>25</td>"));
    CHECK(contains(page, "</table>"));
}

static void test_canvas_widget() {
    std::string canvas_id;
    int w = 320;
    Harness app{[&](mw::Ui& ui) {
        canvas_id = ui.canvas("sim", w, 200, {.context = "2d", .cls = "board", .fallback = "No canvas"});
        if (ui.button("Go")) {
        }
    }};
    auto page = app.open();
    CHECK(contains(page, "<canvas"));
    CHECK(contains(page, R"(id=")" + canvas_id + R"(")"));
    CHECK(contains(page, R"(width="320")"));
    CHECK(contains(page, R"(height="200")"));
    CHECK(contains(page, R"(data-mw-canvas="2d")"));
    CHECK(contains(page, R"(class="board")"));
    CHECK(contains(page, ">No canvas</canvas>"));

    // An event that changes nothing does not re-send the root, so the browser
    // keeps the canvas element and its drawing buffer.
    CHECK(app.fire({.target = "nothing"}).empty());

    // Changing an attribute re-sends the region; the browser then replaces the
    // element and web/mw.js reports the new one (canvasAttached) for a redraw.
    w = 640;
    auto delta = app.fire({.target = "nothing"});
    CHECK(contains(delta, R"(width="640")"));
    CHECK(contains(delta, "hx-swap-oob"));

    Harness dup{[](mw::Ui& ui) {
        ui.canvas("sim", 1, 1);
        ui.canvas("sim", 2, 2);
    }};
    bool threw = false;
    try {
        dup.open();
    } catch (const std::logic_error&) {
        threw = true;
    }
    CHECK(threw);
}

static void test_wasm_canvas_widget() {
    double speed = 0.5;
    std::string id;
    Harness app{[&](mw::Ui& ui) {
        ui.region("scene", [&] {
            id = ui.wasm_canvas("cube", "scene3d", 480, 320,
                                {{"speed", std::format("{}", speed)}, {"color", "#e8743b"}, {"label", "a b&c"}},
                                {.view = "cube", .fallback = "No WebGL"});
        });
        if (ui.button("Go")) {
        }
    }};
    auto page = app.open();
    CHECK(contains(page, R"(<canvas id=")" + id + R"(")"));
    CHECK(contains(page, R"(data-mw-wasm="scene3d")"));
    CHECK(contains(page, R"(data-mw-view="cube")"));
    CHECK(contains(page, R"(hx-preserve="true")"));
    // Form-encoded parameters on the wrapper, which is re-sent when they change.
    CHECK(contains(page, R"(data-mw-params="speed=0.5&amp;color=%23e8743b&amp;label=a%20b%26c")"));
    CHECK(contains(page, ">No WebGL</canvas>"));

    CHECK(app.fire({.target = "nothing"}).empty());
    speed = 2;
    auto delta = app.fire({.target = "nothing"});
    CHECK(contains(delta, "speed=2&amp;"));
    CHECK(contains(delta, R"(hx-preserve="true")"));
}

int main() {
    test_html();
    test_select();
    test_input_number();
    test_textarea_and_link();
    test_cookies();
    test_unscoped_regions_keep_widget_ids();
    test_pushes_keep_views_current();
    test_action_and_value();
    test_page_runtime();
    test_roots_have_distinct_ids();
    test_invalidate_refresh();
    test_counter_sends_only_changed_region();
    test_input_binding();
    test_cleared_input_is_resent();
    test_checkbox();
    test_duplicate_ids_throw();
    test_widget_state_lifetime();
    test_save_restore();
    test_page_version_history();
    test_radio_group();
    test_table();
    test_canvas_widget();
    test_wasm_canvas_widget();
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all tests passed\n";
}
