// Benchmark: HTML generation hot path.
#include <mw/mw.hpp>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

using namespace mw;
namespace h = html;

static double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Todo { int id; std::string text; bool done; };

static void bench_render(int iterations) {
    std::vector<Todo> items;
    for (int i = 0; i < 50; ++i) items.push_back({i, std::format("Todo item number {}", i), i % 3 == 0});
    auto t0 = now_ms();
    std::string html_out;
    for (int it = 0; it < iterations; ++it) {
        html_out.clear();
        auto root = h::div(h::id("mw-root"), h::cls("mw-root"));
        root.append(h::nav(h::cls("mw-nav"), h::a(h::href("/"), "Home"), h::a(h::href("/todo"), "Todo")));
        for (auto& t : items) {
            auto row = h::div(h::cls("todo"));
            row.append(h::input(h::type("checkbox"), h::name("cb"), h::value("1")));
            row.append(h::span(t.text));
            row.append(h::button(h::hx::post("/del"), "X"));
            root.append(std::move(row));
        }
        root.append(h::input(h::type("text"), h::name("new"), h::placeholder("Add...")));
        root.append(h::button(h::hx::post("/add"), "Add"));
        html_out = h::to_string(root);
    }
    auto t1 = now_ms();
    std::printf("render 50 items: %d iters, %.2f ms, %.3f ms/iter, %zu B/iter (%.0f MB/s)\n",
                iterations, t1 - t0, (t1 - t0) / iterations, html_out.size(),
                html_out.size() * iterations / (t1 - t0) / 1000.0);
}

static void bench_escape_plain(int iterations) {
    std::string s = "Hello world this is a plain string without special chars at all";
    std::string out;
    auto t0 = now_ms();
    for (int i = 0; i < iterations; ++i) { out.clear(); h::escape_text(s, out); }
    auto t1 = now_ms();
    std::printf("escape_text (plain): %d iters, %.4f µs/iter\n", iterations, (t1-t0)*1000.0/iterations);
}

static void bench_escape_special(int iterations) {
    std::string s = "Hello <world> & \"friends\"";
    std::string out;
    auto t0 = now_ms();
    for (int i = 0; i < iterations; ++i) { out.clear(); h::escape_text(s, out); }
    auto t1 = now_ms();
    std::printf("escape_text (special): %d iters, %.4f µs/iter\n", iterations, (t1-t0)*1000.0/iterations);
}

static void bench_page_event(int iterations) {
    Session session;
    PageRegistry reg;
    struct S { int n = 0; std::vector<Todo> items; };
    reg.mount<S>("t", [](Ui& ui, S& st) {
        ui.region("list", [&] {
            for (auto& t : st.items) {
                auto sc = ui.push_id(t.id);
                ui.checkbox("##done", t.done);
                ui.text(t.text);
                if (ui.button("Del")) {}
            }
        });
        ui.region("count", [&] { ui.textf("n={}", st.n); });
        if (ui.button("+")) ++st.n;
    });
    auto& st = session.get<S>();
    for (int i = 0; i < 50; ++i) st.items.push_back({i, std::format("Todo item {}", i), false});
    auto rt = PageRuntime((*reg.find("t"))(), session, {});
    auto full = rt.render();
    std::printf("full render: %zu B\n", full.html.size());

    auto t0 = now_ms();
    std::string last_html;
    for (int i = 0; i < iterations; ++i) {
        st.n = i;
        auto up = rt.handle({.target = "x"});
        last_html = up.html;
    }
    auto t1 = now_ms();
    std::printf("event+delta (50 items): %d iters, %.2f ms, %.4f ms/iter, last delta %zu B\n",
                iterations, t1-t0, (t1-t0)/iterations, last_html.size());
}

int main() {
    std::printf("=== mywicked HTML benchmark ===\n\n");
    bench_escape_plain(1000000);
    bench_escape_special(1000000);
    bench_render(10000);
    bench_page_event(10000);
    return 0;
}
