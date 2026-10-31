#pragma once
// Layer 2: Wicket-style pages, sessions and state.
//
// State lives on the server at three scopes:
//   - Session: Page::session().get<T>(); shared by every page of a visitor.
//   - Page:    members of a Page subclass (or the S of a state view); one
//              instance per visit, kept across reloads via its ?N URL.
//   - Widget:  Ui::state<T>() inside components; lives as long as the widget.
//
//   struct Counter { int n = 0; };
//   app.mount<Counter>("/", [](mw::Ui& ui, Counter& c) {
//       if (ui.button("+")) ++c.n;
//   });
//
// Requests from one session are serialized, so views never need locking.

#include "mw/ui.hpp"

#include <chrono>
#include <concepts>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <typeindex>
#include <unordered_map>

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

class Page {
public:
    virtual ~Page() = default;

    virtual std::string title() const { return "mywicked"; }
    // Called once after construction, with session() and param() available.
    virtual void on_init() {}
    virtual void render(Ui& ui) = 0;

protected:
    Session& session() const { return *session_; }
    // Query parameter from the URL that created this page instance.
    std::string param(std::string_view name) const;
    // Navigate the browser elsewhere once this request finishes.
    void redirect(std::string url) { redirect_ = std::move(url); }

private:
    friend class Application;

    Session* session_ = nullptr;
    std::map<std::string, std::string, std::less<>> params_;
    std::string redirect_;
    std::string mount_;
    std::uint64_t version_ = 0;  // bumped on every response; the browser echoes it back
    StateStore store_;
    RegionTracker regions_;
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

class Application {
public:
    struct Options {
        std::size_t max_pages_per_session = 20;
        std::chrono::minutes session_timeout{30};
        std::string htmx_src = "https://unpkg.com/htmx.org@2.0.4/dist/htmx.min.js";
    };

    Application();
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    template <class P>
        requires std::derived_from<P, Page>
    void mount(std::string path) {
        add_route(std::move(path), [] { return std::make_unique<P>(); });
    }

    template <class S>
    void mount(std::string path, std::function<void(Ui&, S&)> view, std::string title = "mywicked") {
        add_route(std::move(path), [view = std::move(view), title = std::move(title)] {
            return std::make_unique<StatePage<S>>(view, title);
        });
    }

    // Appended to the built-in stylesheet on every page.
    void add_css(std::string_view css);

    // Serves until the process is stopped.
    void listen(const std::string& host, int port);

    Options options;

private:
    using Factory = std::function<std::unique_ptr<Page>()>;
    void add_route(std::string path, Factory factory);

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mw
