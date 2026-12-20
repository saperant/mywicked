// Server-side rendering demo: the shared pages behind HTTP, plus site navigation.
#include <mw/app.hpp>

#include <string>

#include "demo_pages.hpp"

namespace h = mw::html;

static void nav(mw::Ui& ui) {
    // Layer 0 nodes can be dropped into any view.
    ui.add(h::nav(h::cls("mw-nav"), h::a(h::href("/"), "Counter"), h::a(h::href("/todo"), "Todo")));
}

// Page composition is plain inheritance, as with Wicket's base pages.
class ServerTodoPage : public demo::TodoPage {
    void render(mw::Ui& ui) override {
        nav(ui);
        TodoPage::render(ui);
    }
};

int main(int argc, char** argv) {
    mw::Application app;
    app.add_css(demo::kCss);
    app.mount<demo::Counter>(
        "/",
        [](mw::Ui& ui, demo::Counter& c) {
            nav(ui);
            demo::counter_view(ui, c);
        },
        "Counter");
    app.mount<ServerTodoPage>("/todo");
    // Plain routes sit beside pages, for JSON APIs and health checks.
    app.route("GET", R"(/api/hello/(\w+))", [](const mw::HttpRequest& req, mw::HttpResponse& res) {
        res.content_type = "application/json";
        res.body = std::format(R"({{"hello":"{}"}})", req.matches.at(1));
    });
    app.listen(argc > 1 ? argv[1] : "127.0.0.1", argc > 2 ? std::stoi(argv[2]) : 8080);
}
