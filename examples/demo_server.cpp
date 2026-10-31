// Server-side rendering demo: the shared pages behind HTTP, plus site navigation.
#include <mw/app.hpp>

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

int main() {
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
    app.listen("127.0.0.1", 8080);
}
