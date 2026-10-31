#pragma once
// Pages shared by the server demo and the WebAssembly demo. Nothing here knows
// which host runs it.
#include <mw/mw.hpp>

#include <algorithm>
#include <optional>

namespace demo {

using mw::Ui;
namespace h = mw::html;

// ---- Counter -----------------------------------------------------------------

struct Counter {
    int count = 0;
};

inline void counter_view(Ui& ui, Counter& c) {
    ui.heading("Counter");
    // Only this region is re-sent when the count changes.
    ui.region("value", [&] { ui.textf("Count: {}", c.count); });
    ui.row([&] {
        if (ui.button("-")) --c.count;
        if (ui.button("+")) ++c.count;
        if (ui.button("Reset")) c.count = 0;
    });
}

// ---- Todo --------------------------------------------------------------------

struct Todo {
    int id;
    std::string text;
    bool done = false;
};

// Session state: shared by every page (server) or every mounted UI (WebAssembly).
struct TodoList {
    std::vector<Todo> items;
    int next_id = 1;
};

// A component is just a function. Its private `editing` flag lives in
// ui.state<>() under the item's ID scope, so the page never sees it.
// Returns true when the user asks to delete the item.
inline bool todo_item(Ui& ui, Todo& t) {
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

class TodoPage : public mw::Page {
public:
    std::string title() const override { return std::format("Todo ({})", open_count()); }

    void render(Ui& ui) override {
        auto& list = session().get<TodoList>();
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

    std::string draft_;  // page state
};

inline constexpr std::string_view kCss = ".todo.done{text-decoration:line-through;color:var(--mw-muted)}";

}  // namespace demo
