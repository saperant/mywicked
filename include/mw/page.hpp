#pragma once
// Layer 2 core: Wicket-style pages and state, independent of any host.
//
// State lives at three scopes:
//   - Session: Page::session().get<T>(); shared by every page of a visitor.
//   - Page:    members of a Page subclass (or the S of a state view).
//   - Widget:  Ui::state<T>() inside components; lives as long as the widget.
//
// PageRuntime runs a page's request cycle (dispatch pass, render pass, region
// diff) and returns HTML. Hosts only move events in and HTML out:
//   - mw/app.hpp:  HTTP server, htmx in the browser
//   - mw/wasm.hpp: WebAssembly module, web/mw.js in the browser

#include "mw/ui.hpp"

#include <concepts>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mw {

class Session {
public:
    // The session's single instance of T, default-constructed on first use.
    template <class T>
    T& get() {
        auto& p = values_[typeid(T)];
        if (!p) p = std::make_shared<T>();
        return *static_cast<T*>(p.get());
    }

private:
    std::unordered_map<std::type_index, std::shared_ptr<void>> values_;
};

using Params = std::map<std::string, std::string, std::less<>>;

class Page {
public:
    virtual ~Page() = default;

    virtual std::string title() const { return "mywicked"; }
    // Called once after construction, with session() and param() available.
    virtual void on_init() {}
    virtual void render(Ui& ui) = 0;

protected:
    Session& session() const { return *session_; }
    // Parameter the page was created with (URL query on the server, mount
    // options in WebAssembly).
    std::string param(std::string_view name) const;
    // Navigate the browser elsewhere once this event finishes.
    void redirect(std::string url) { redirect_ = std::move(url); }
    // Ask the host to re-render after state changed outside an event, e.g.
    // from a timer or a background job. The server host pushes the changed
    // regions over the page's event stream; it may be called from any thread
    // there (the re-render itself runs under the session lock).
    void invalidate() {
        if (invalidate_) invalidate_();
    }

private:
    friend class PageRuntime;

    Session* session_ = nullptr;
    Params params_;
    std::string redirect_;
    std::function<void()> invalidate_;
};

// A page made of a plain state struct and a view function.
template <class S>
class StatePage final : public Page {
public:
    using View = std::function<void(Ui&, S&)>;

    StatePage(View view, std::string title) : view_(std::move(view)), title_(std::move(title)) {}

    std::string title() const override { return title_; }
    void render(Ui& ui) override { view_(ui, state_); }

private:
    View view_;
    std::string title_;
    S state_{};
};

// Named page factories; the server uses URL paths as names.
class PageRegistry {
public:
    using Factory = std::function<std::unique_ptr<Page>()>;

    template <class P>
        requires std::derived_from<P, Page>
    void mount(std::string name) {
        add(std::move(name), [] { return std::make_unique<P>(); });
    }

    template <class S>
    void mount(std::string name, std::function<void(Ui&, S&)> view, std::string title = "mywicked") {
        add(std::move(name), [view = std::move(view), title = std::move(title)] {
            return std::make_unique<StatePage<S>>(view, title);
        });
    }

    const Factory* find(std::string_view name) const;
    const std::vector<std::pair<std::string, Factory>>& pages() const { return pages_; }

private:
    void add(std::string name, Factory factory);

    std::vector<std::pair<std::string, Factory>> pages_;
};

// One live page instance and everything needed to update its browser view.
class PageRuntime {
public:
    struct Options {
        std::string root_id = "mw-root";
        std::string event_url;  // widgets post to event_url + widget id
        Params params;
    };

    struct Update {
        std::string html;      // a full root or out-of-band fragments
        std::string redirect;  // non-empty: navigate here instead
    };

    PageRuntime(std::unique_ptr<Page> page, Session& session, Options opts);

    // Full root for a fresh browser view; resets region tracking.
    Update render();
    // Applies a browser event and returns the changed regions.
    Update handle(const Event& ev);
    // Re-renders after invalidate() and returns the changed regions.
    Update refresh();
    // Full root as an out-of-band swap, for a browser whose DOM is unknown.
    Update resync();

    // Incremented by every update; lets hosts detect stale browser views.
    std::uint64_t version() const { return version_; }
    // Whether a browser view at version `v` is current: it has seen the last
    // render or event response. Pushed refreshes since then do not make it stale,
    // so a click that crosses a push in flight is still applied.
    bool current(std::uint64_t v) const { return v >= settled_ && v <= version_; }
    std::string title() const { return page_->title(); }
    const std::string& root_id() const { return opts_.root_id; }

    void on_invalidate(std::function<void()> callback) { page_->invalidate_ = std::move(callback); }

private:
    Update run(const Event* ev, bool dispatch, const std::function<std::string(const Ui&)>& emit);

    std::unique_ptr<Page> page_;
    Options opts_;
    StateStore store_;
    RegionTracker regions_;
    std::uint64_t version_ = 0;
    std::uint64_t settled_ = 0;  // version_ after the last render, event or resync
};

// Widget styles shared by every host. Scoped under .mw-root and derived from
// currentColor, so embedded UIs inherit the surrounding site's colors and font.
std::string_view default_css();

}  // namespace mw
