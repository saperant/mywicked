# Application kit (`mw/app_kit.hpp`)

Ready-made building blocks for building web applications with mywicked.
Header-only, works on both server and WebAssembly hosts.

```cpp
#include <mw/app_kit.hpp>
// On the server, add the CSS:
app.add_css(mw::kit::css());
```

## BasePage — page layout with navigation

```cpp
class DashboardPage : public mw::kit::BasePage {
public:
    std::string brand() const override { return "MyApp"; }
    std::string active_nav() const override { return "/dashboard"; }
    std::vector<mw::kit::NavItem> nav_items() const override {
        return {
            {"/dashboard", "Dashboard", "/dashboard"},
            {"/users", "Users", "/users"},
            {"/settings", "Settings", "/settings"},
        };
    }
protected:
    void render_content(mw::Ui& ui) override {
        ui.heading("Dashboard");
        // page content here
    }
    void render_footer(mw::Ui& ui) override {
        ui.text("© 2025 MyApp");
    }
};

app.mount<DashboardPage>("/dashboard");
```

`BasePage::render()` draws: nav bar → `region("content")` → `region("footer")`.
The content region gets partial updates automatically.

## form() — validated form

```cpp
struct LoginState { std::string user, pass, error; };
mw::kit::FormState fs;

mw::kit::form(ui, fs,
    [&] {
        ui.input_text("User", state.user);
        ui.input_text("Pass", state.pass, {.type = "password"});
    },
    [&] -> std::string {
        if (state.user.empty()) return "User required";
        if (state.pass.size() < 8) return "Password too short";
        return "";
    },
    [&] { /* on valid submit: log in */ }
);
```

## modal() — dialog overlay

```cpp
bool& show_settings = ui.state<bool>("settings-open");
if (ui.button("Settings")) show_settings = true;

mw::kit::modal(ui, show_settings, "Settings", [&] {
    ui.checkbox("Enable feature X", some_flag);
    ui.input_number("Timeout (s)", timeout, {.min = 1, .max = 60});
});
```

## tabs() — tabbed interface

```cpp
int active = mw::kit::tabs(ui, {"Overview", "Details", "History"}, [&](int i) {
    if (i == 0) ui.text("Overview content");
    if (i == 1) ui.text("Details content");
    if (i == 2) ui.text("History content");
});
```

## data_table() — sortable table

```cpp
mw::kit::SortState sort;
mw::kit::data_table(ui, sort, {{"Name"}, {"Age"}, {"City"}}, [&](auto add_row, const auto& s) {
    auto rows = get_rows();  // your domain data
    // sort rows by s.column / s.ascending
    for (auto& r : rows)
        add_row({h::td(r.name), h::td(std::to_string(r.age)), h::td(r.city)});
});
```

## toast() — notification

```cpp
mw::kit::ToastState toast;
// ...on some event:
mw::kit::toast_show(toast, "Saved!", "success");
// In the view:
mw::kit::toast(ui, toast);
```

## pagination() — list pagination

```cpp
mw::kit::PaginationState page;
int current = mw::kit::pagination(ui, page, total_items);
// slice your data: [current * per_page, (current+1) * per_page)
```

## Reference app: toaster

`examples/toaster.cpp` — a complete embedded web UI for a toaster:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=MinSizeRel && cmake --build build --target toaster -j
./build/toaster 0.0.0.0 8080   # 337 KiB binary, <1 ms responses
```
