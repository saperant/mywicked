// Demo: a counter (a state struct + view function) and a todo list that uses
// all three state scopes (session, page, widget).
#include <mw/mw.hpp>

#include <algorithm>
#include <optional>

using namespace mw;
namespace h = mw::html;

static void nav(Ui& ui) {
    // Layer 0 nodes can be dropped into any view.
    ui.add(h::nav(h::cls("mw-nav"), h::a(h::href("/"), "Counter"), h::a(h::href("/todo"), "Todo")));
}

// ---- Counter -----------------------------------------------------------------

struct Counter {
    int count = 0;
};

static void counter_view(Ui& ui, Counter& c) {
    nav(ui);
    ui.heading("Counter");
    // Only this region is re-sent when the count changes.
    ui.region("value", [&] { ui.textf("Count: {}", c.count); });
    ui.row([&] {
        if (ui.button("-")) --c.count;
        if (ui.button("+")) ++c.count;
        if (ui.button("Reset")) c.count = 0;
    });
    ui.text("Reloading keeps the count (page state); the nav link starts a fresh page instance.");
}

// ---- Todo --------------------------------------------------------------------

struct Todo {
    int id;
    std::string text;
    bool done = false;
};

// Session state: survives navigating between pages.
struct TodoList {
    std::vector<Todo> items;
    int next_id = 1;
};

// A component is just a function. Its private `editing` flag lives in
// ui.state<>() under the item's ID scope, so the page never sees it.
// Returns true when the user asks to delete the item.
static bool todo_item(Ui& ui, Todo& t) {
    auto scope = ui.push_id(t.id);
    bool& editing = ui.state<bool>("editing");
    bool remove = false;
    ui.row([&] {
        ui.checkbox("##done", t.done);
        if (editing) {
            bool submitted = ui.input_text("##text", t.text, {.submit_on_enter = true});
            if (ui.button("Save") || submitted) editing = false;
        } else {
            ui.add(h::span(h::cls(t.done ? "todo done" : "todo"), t.text));
            if (ui.button("Edit")) editing = true;
        }
        if (ui.button("Delete")) remove = true;
    });
    return remove;
}

class TodoPage : public Page {
public:
    std::string title() const override { return std::format("Todo ({})", open_count()); }

    void render(Ui& ui) override {
        auto& list = session().get<TodoList>();
        nav(ui);
        ui.heading("Todo");

        ui.region("add", [&] {
            ui.row([&] {
                bool submitted =
                    ui.input_text("##new", draft_, {.placeholder = "What needs doing?", .submit_on_enter = true});
                // Widget first: `submitted || ui.button(...)` would skip drawing the button.
                if (ui.button("Add") || submitted) add(list);
            });
        });

        ui.region("items", [&] {
            std::optional<int> removed;
            for (auto& t : list.items) {
                if (todo_item(ui, t)) removed = t.id;
            }
            if (removed) std::erase_if(list.items, [&](const Todo& t) { return t.id == *removed; });
            if (list.items.empty()) ui.text("Nothing to do.");
        });

        ui.region("footer", [&] {
            ui.row([&] {
                ui.textf("{} open", open_count());
                if (ui.button("Clear completed")) std::erase_if(list.items, [](const Todo& t) { return t.done; });
            });
        });
    }

private:
    int open_count() const {
        const auto& items = session().get<TodoList>().items;
        return static_cast<int>(std::ranges::count_if(items, [](const Todo& t) { return !t.done; }));
    }

    void add(TodoList& list) {
        if (draft_.empty()) return;
        list.items.push_back({list.next_id++, draft_});
        draft_.clear();
    }

    std::string draft_;  // page state: kept across reloads of this page instance
};

int main() {
    Application app;
    app.add_css(".todo.done{text-decoration:line-through;color:var(--muted)}");
    app.mount<Counter>("/", counter_view, "Counter");
    app.mount<TodoPage>("/todo");
    app.listen("127.0.0.1", 8080);
}
