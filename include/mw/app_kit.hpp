#pragma once
// mw/app_kit.hpp — application kit on top of mywicked core.
//
// Ready-made building blocks for web applications:
//   - BasePage: page layout with navigation bar, content area, footer
//   - form(): validated form region
//   - modal_open / modal_dialog: modal overlay
//   - tabs(): tabbed interface with widget-state-driven selection
//   - data_table(): sortable table
//   - toast_show / toast_render: transient notifications
//   - pagination(): page navigation for lists
//
// Usage:
//   #include <mw/app_kit.hpp>
//
//   class MyPage : public mw::kit::BasePage {
//       std::string active_nav() const override { return "/"; }
//       void render_content(mw::Ui& ui) override { ui.heading("Hello"); }
//   };
//
// All components use regions for partial updates and ui.state<T>() for local
// UI state, so they work identically on the server and WebAssembly hosts.

#include "mw/mw.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace mw::kit {

namespace h = mw::html;

// ---- CSS ---------------------------------------------------------------------

// Extra styles for app_kit components. Append on the server:
//   app.add_css(mw::kit::css());
inline std::string_view css() {
    return R"css(
/* Navigation */
.mw-app-nav{display:flex;gap:.25rem;align-items:center;padding:.5rem 0;border-bottom:1px solid var(--mw-line);margin-bottom:1rem}
.mw-app-nav .mw-brand{font-weight:700;margin-right:1rem;color:var(--mw-accent);text-decoration:none}
.mw-app-nav a{padding:.25rem .6rem;border-radius:6px;text-decoration:none;color:inherit}
.mw-app-nav a:hover{background:color-mix(in srgb,currentColor 8%,transparent)}
.mw-app-nav a.active{background:var(--mw-accent);color:#fff}
.mw-app-footer{margin-top:2rem;padding-top:1rem;border-top:1px solid var(--mw-line);color:var(--mw-muted);font-size:.85em}

/* Form */
.mw-form{display:flex;flex-direction:column;gap:.75rem;max-width:28rem}
.mw-form-error{padding:.5rem .75rem;border-radius:6px;background:#b3261e;color:#fff;font-size:.9em}
.mw-form-actions{display:flex;gap:.5rem}

/* Modal */
.mw-modal-backdrop{position:fixed;inset:0;background:rgba(0,0,0,.4);display:flex;align-items:center;justify-content:center;z-index:100}
.mw-modal{background:#fff;color:#1d1d1f;border-radius:10px;padding:1.5rem;max-width:32rem;min-width:18rem;box-shadow:0 8px 32px rgba(0,0,0,.25)}
@media (prefers-color-scheme:dark){.mw-modal{background:#242428;color:#ececf0}}
.mw-modal h3{margin:0 0 .75rem}
.mw-modal-actions{display:flex;gap:.5rem;justify-content:flex-end;margin-top:1rem}

/* Tabs */
.mw-tabs-nav{display:flex;gap:.25rem;border-bottom:1px solid var(--mw-line);margin-bottom:.75rem}
.mw-tabs-nav button{font:inherit;padding:.35rem .8rem;border:none;background:transparent;color:var(--mw-muted);cursor:pointer;border-bottom:2px solid transparent;border-radius:0}
.mw-tabs-nav button:hover{color:inherit}
.mw-tabs-nav button.active{color:var(--mw-accent);border-bottom-color:var(--mw-accent)}

/* Data table */
.mw-data-table th{cursor:pointer;user-select:none;white-space:nowrap}
.mw-data-table th .mw-sort-arrow{font-size:.7em;margin-left:.2rem}
.mw-data-table tbody tr:hover{background:color-mix(in srgb,currentColor 5%,transparent)}

/* Toast */
.mw-toast{position:fixed;bottom:1rem;right:1rem;padding:.6rem 1rem;border-radius:8px;color:#fff;z-index:200;box-shadow:0 4px 16px rgba(0,0,0,.2);cursor:pointer;animation:mw-toast-in .2s ease-out}
.mw-toast.info{background:#2f6fde}
.mw-toast.success{background:#2e7d32}
.mw-toast.error{background:#b3261e}
@keyframes mw-toast-in{from{transform:translateY(1rem);opacity:0}to{transform:none;opacity:1}}

/* Pagination */
.mw-pagination{display:flex;gap:.25rem;align-items:center;flex-wrap:wrap}
.mw-pagination .mw-page-info{color:var(--mw-muted);margin:0 .5rem}
.mw-pagination button.active{background:var(--mw-accent);color:#fff;border-color:var(--mw-accent)}
)css";
}

// ---- BasePage ----------------------------------------------------------------

struct NavItem {
    std::string href;
    std::string label;
    std::string id;  // matches active_nav()
};

// Base page with navigation bar, content region, and footer.
// Subclass, override nav_items(), active_nav(), brand(), render_content().
class BasePage : public mw::Page {
public:
    void render(mw::Ui& ui) override final {
        nav_bar(ui);
        ui.region("content", [&] { render_content(ui); });
        ui.region("footer", [&] {
            render_footer(ui);
            ui.add(h::footer(h::cls("mw-app-footer")));
        });
    }

    virtual std::vector<NavItem> nav_items() const { return {}; }
    virtual std::string active_nav() const { return {}; }
    virtual std::string brand() const { return "mywicked"; }
    virtual void render_footer(mw::Ui& /*ui*/) {}

protected:
    virtual void render_content(mw::Ui& ui) = 0;

private:
    void nav_bar(mw::Ui& ui) {
        auto items = nav_items();
        auto nav = h::nav(h::cls("mw-app-nav"));
        nav.append(h::a(h::href("/"), h::cls("mw-brand"), brand()));
        const auto active = active_nav();
        for (const auto& item : items) {
            auto a = h::a(h::href(item.href), item.label);
            if (item.id == active) a.set(h::cls("active"));
            nav.append(std::move(a));
        }
        ui.add(std::move(nav));
    }
};

// ---- Form with validation ----------------------------------------------------

struct FormState {
    std::string error;
    bool submitted = false;
};

// Validated form region. `body` draws input widgets (they bind to caller state
// by reference). `validate` returns an error string or "". `on_submit` runs on success.
template <class F, class V, class S>
void form(mw::Ui& ui, FormState& fs, F&& body, V&& validate, S&& on_submit) {
    ui.region("form", [&] {
        ui.add(h::div(h::cls("mw-form")));
        body();
        if (!fs.error.empty()) {
            ui.add(h::div(h::cls("mw-form-error"), fs.error));
        }
        ui.row([&] {
            if (ui.button("Tallenna###submit")) {
                auto err = validate();
                if (err.empty()) {
                    fs.error.clear();
                    fs.submitted = true;
                    on_submit();
                } else {
                    fs.error = std::move(err);
                    fs.submitted = false;
                }
            }
        });
    });
}

// ---- Modal -------------------------------------------------------------------

// Modal dialog rendered as a fixed-position overlay when open.
// `state_key` is the ui.state key; `title` is the heading; `body` draws content;
// the dialog has a close button. The modal opens by setting the bool state to true.
template <class F>
void modal(mw::Ui& ui, bool& open, std::string_view title, F&& body) {
    if (!open) return;
    ui.region("modal", [&] {
        // Backdrop: clicking it closes the modal.
        auto backdrop = h::div(h::cls("mw-modal-backdrop"));
        if (ui.action("backdrop", backdrop)) open = false;
        ui.add(std::move(backdrop));
        // Dialog (position:fixed via backdrop flex centering)
        ui.add(h::div(h::cls("mw-modal")));
        ui.heading(std::string(title), 3);
        body();
        ui.row([&] {
            if (ui.button("Sulje###modal-close")) open = false;
        });
    });
}

// ---- Tabs --------------------------------------------------------------------

// Tabbed interface. `labels` are the tab labels. `body(index)` draws the active
// tab's content. The active tab is kept in ui.state so it survives region updates.
template <class F>
int tabs(mw::Ui& ui, const std::vector<std::string>& labels, F&& body) {
    int& active = ui.state<int>("active-tab");
    active = std::clamp(active, 0, static_cast<int>(labels.size()) - 1);

    ui.region("tabs", [&] {
        ui.row([&] {
            auto nav = h::div(h::cls("mw-tabs-nav"));
            for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
                auto btn = h::button(labels[i]);
                if (i == active) btn.set(h::cls("active"));
                if (ui.action("tab" + std::to_string(i), btn)) active = i;
                nav.append(std::move(btn));
            }
            ui.add(std::move(nav));
        });
        body(active);
    });
    return active;
}

// ---- Data table with sorting -------------------------------------------------

struct SortState {
    int column = -1;
    bool ascending = true;
};

struct Column {
    std::string label;
};

// Sortable table. `body(add_row, sort)` draws rows; sort the data by `sort`
// before calling add_row for each visible row.
template <class F>
void data_table(mw::Ui& ui, SortState& sort, const std::vector<Column>& columns, F&& body) {
    ui.region("table", [&] {
        auto tbl = h::table(h::cls("mw-table mw-data-table"));
        auto thead = h::thead();
        auto hr = h::tr();
        for (int i = 0; i < static_cast<int>(columns.size()); ++i) {
            auto th = h::th(columns[i].label);
            if (sort.column == i) {
                th.append(h::span(h::cls("mw-sort-arrow"), sort.ascending ? " ▲" : " ▼"));
            }
            if (ui.action("sort" + std::to_string(i), th)) {
                if (sort.column == i) sort.ascending = !sort.ascending;
                else { sort.column = i; sort.ascending = true; }
            }
            hr.append(std::move(th));
        }
        thead.append(std::move(hr));
        tbl.append(std::move(thead));

        auto tbody = h::tbody();
        body([&](std::vector<h::Node> cells) {
            auto tr = h::tr();
            for (auto& c : cells) tr.append(std::move(c));
            tbody.append(std::move(tr));
        }, sort);
        tbl.append(std::move(tbody));
        ui.add(std::move(tbl));
    });
}

// ---- Toast -------------------------------------------------------------------

struct ToastState {
    std::string message;
    std::string type = "info";  // info | success | error
};

inline void toast_show(ToastState& t, std::string message, std::string type = "info") {
    t.message = std::move(message);
    t.type = std::move(type);
}

// Renders the toast overlay if a message is set. Click-to-dismiss is handled by
// the client script ([data-mw-dismiss], no inline handler, so the CSP allows it);
// the message clears on the next event.
inline void toast(mw::Ui& ui, ToastState& t) {
    if (t.message.empty()) return;
    ui.region("toast", [&] {
        ui.add(h::div(h::cls("mw-toast " + t.type),
                     h::attr("data-mw-dismiss", ""),
                     t.message));
    });
}

// ---- Pagination --------------------------------------------------------------

struct PaginationState {
    int page = 0;       // 0-based
    int per_page = 20;
};

// Pagination controls. `total` = total item count. Returns the current page.
inline int pagination(mw::Ui& ui, PaginationState& p, int total) {
    int pages = std::max(1, (total + p.per_page - 1) / p.per_page);
    p.page = std::clamp(p.page, 0, pages - 1);

    ui.region("pagination", [&] {
        auto nav = h::div(h::cls("mw-pagination"));
        if (p.page > 0) {
            auto prev = h::button("‹ Edellinen");
            if (ui.action("prev", prev)) --p.page;
            nav.append(std::move(prev));
        }
        int start = std::max(0, std::min(p.page - 3, pages - 7));
        int end = std::min(pages, start + 7);
        for (int i = start; i < end; ++i) {
            auto btn = h::button(std::to_string(i + 1));
            if (i == p.page) btn.set(h::cls("active"));
            if (ui.action("page" + std::to_string(i), btn)) p.page = i;
            nav.append(std::move(btn));
        }
        if (p.page < pages - 1) {
            auto next = h::button("Seuraava ›");
            if (ui.action("next", next)) ++p.page;
            nav.append(std::move(next));
        }
        nav.append(h::span(h::cls("mw-page-info"),
            std::format("Sivu {}/{} ({} kpl)", p.page + 1, pages, total)));
        ui.add(std::move(nav));
    });
    return p.page;
}

}  // namespace mw::kit
