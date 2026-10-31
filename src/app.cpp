#include "mw/app.hpp"

#include <httplib.h>

#include <cctype>
#include <charconv>
#include <iostream>
#include <mutex>
#include <optional>
#include <random>

namespace mw {

std::string Page::param(std::string_view name) const {
    auto it = params_.find(name);
    return it == params_.end() ? std::string() : it->second;
}

namespace {

constexpr std::string_view kCookie = "mw_sid";

constexpr std::string_view kCss = R"css(
:root{color-scheme:light dark;--fg:#1d1d1f;--muted:#6e6e73;--bg:#f7f7f8;--card:#fff;--line:#d6d6dc;--accent:#2f6fde}
@media (prefers-color-scheme:dark){:root{--fg:#ececf0;--muted:#9a9aa3;--bg:#161618;--card:#202024;--line:#3a3a41;--accent:#7aa5ff}}
*{box-sizing:border-box}
body{margin:0;font:15px/1.5 system-ui,sans-serif;color:var(--fg);background:var(--bg)}
#mw-root{max-width:40rem;margin:2rem auto;padding:0 1rem}
#mw-root,.mw-col{display:flex;flex-direction:column;align-items:flex-start;gap:.75rem}
.mw-row{display:flex;flex-wrap:wrap;align-items:center;gap:.5rem}
[data-mw-region]:not(#mw-root){display:contents}
.mw-card{align-self:stretch;padding:1rem;border:1px solid var(--line);border-radius:10px;background:var(--card)}
h1,h2,h3{margin:.25rem 0}
button{font:inherit;padding:.3rem .8rem;border:1px solid var(--line);border-radius:6px;background:var(--card);color:inherit;cursor:pointer}
button:hover{border-color:var(--accent)}
input:not([type=checkbox]){font:inherit;padding:.3rem .6rem;border:1px solid var(--line);border-radius:6px;background:var(--card);color:inherit}
.mw-field{display:flex;flex-direction:column;gap:.2rem}
.mw-field>span{font-size:.85em;color:var(--muted)}
.mw-check{display:inline-flex;align-items:center;gap:.4rem}
.mw-nav{display:flex;gap:1rem}
.mw-nav a{color:var(--accent)}
#mw-error{position:fixed;inset:auto 1rem 1rem 1rem;margin:0;padding:1rem;background:#b3261e;color:#fff;border-radius:8px;white-space:pre-wrap;cursor:pointer}
)css";

constexpr std::string_view kJs = R"js(
(() => {
  const meta = () => document.getElementById('mw-meta');
  const syncTitle = () => { const m = meta(); if (m) document.title = m.dataset.title; };
  document.addEventListener('htmx:afterSettle', syncTitle);
  document.addEventListener('htmx:oobAfterSwap', syncTitle);
  // Tell the server which render this DOM came from.
  document.addEventListener('htmx:configRequest', (e) => { const m = meta(); if (m) e.detail.parameters['_mw_v'] = m.dataset.version; });
  document.addEventListener('htmx:responseError', (e) => {
    let box = document.getElementById('mw-error');
    if (!box) { box = document.createElement('pre'); box.id = 'mw-error'; box.onclick = () => box.remove(); document.body.append(box); }
    box.textContent = e.detail.xhr.responseText || ('HTTP ' + e.detail.xhr.status);
  });
})();
)js";

struct PageSlot {
    std::unique_ptr<Page> page;
    std::uint64_t last_used = 0;
};

struct SessionEntry {
    std::mutex mtx;  // serializes requests within one session
    Session session;
    std::map<int, PageSlot> pages;
    int next_page_id = 1;
    std::uint64_t tick = 0;
    std::chrono::steady_clock::time_point last_access = std::chrono::steady_clock::now();  // guarded by Impl::mtx
};

std::string new_session_id() {
    std::random_device rd;
    std::string id;
    for (int i = 0; i < 4; ++i) id += std::format("{:08x}", rd());
    return id;
}

std::string cookie_value(const httplib::Request& req, std::string_view name) {
    auto header = req.get_header_value("Cookie");
    std::string_view rest = header;
    while (!rest.empty()) {
        auto semi = rest.find(';');
        auto part = rest.substr(0, semi);
        rest = semi == std::string_view::npos ? std::string_view() : rest.substr(semi + 1);
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        if (part.size() > name.size() && part.starts_with(name) && part[name.size()] == '=') {
            return std::string(part.substr(name.size() + 1));
        }
    }
    return {};
}

std::string url_encode(std::string_view s) {
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += std::format("%{:02X}", c);
        }
    }
    return out;
}

std::optional<int> parse_int(std::string_view s) {
    int v = 0;
    auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc() || end != s.data() + s.size() || s.empty()) return std::nullopt;
    return v;
}

std::string event_url(int page_id) { return std::format("/_mw/{}/", page_id); }

// Carries the title and render version outside #mw-root, so it can be
// swapped without touching the page's regions.
html::Node meta_node(std::string_view title, std::uint64_t version) {
    using namespace html;
    return div(id("mw-meta"), flag("hidden"), attr("data-title", std::string(title)),
               attr("data-version", std::to_string(version)));
}

}  // namespace

struct Application::Impl {
    explicit Impl(const Options& o) : options(o) {}

    const Options& options;
    std::vector<std::pair<std::string, Factory>> routes;
    std::string css{kCss};

    std::mutex mtx;
    std::unordered_map<std::string, std::shared_ptr<SessionEntry>> sessions;

    std::shared_ptr<SessionEntry> find_session(const httplib::Request& req) {
        auto id = cookie_value(req, kCookie);
        auto now = std::chrono::steady_clock::now();
        std::lock_guard lock(mtx);
        // A linear sweep per request is fine at prototype scale.
        std::erase_if(sessions, [&](const auto& kv) { return now - kv.second->last_access > options.session_timeout; });
        auto it = sessions.find(id);
        if (it == sessions.end()) return nullptr;
        it->second->last_access = now;
        return it->second;
    }

    std::shared_ptr<SessionEntry> open_session(const httplib::Request& req, httplib::Response& res) {
        if (auto s = find_session(req)) return s;
        auto id = new_session_id();
        auto s = std::make_shared<SessionEntry>();
        {
            std::lock_guard lock(mtx);
            sessions[id] = s;
        }
        res.set_header("Set-Cookie", std::format("{}={}; Path=/; HttpOnly; SameSite=Lax", kCookie, id));
        return s;
    }

    void evict_pages(SessionEntry& s) const {
        while (s.pages.size() > options.max_pages_per_session) {
            auto oldest = std::ranges::min_element(s.pages, {}, [](const auto& kv) { return kv.second.last_used; });
            s.pages.erase(oldest);
        }
    }

    std::string document(std::string_view title, const std::string& root_html, std::uint64_t version = 0) const {
        using namespace html;
        auto doc = el("html", attr("lang", "en"),
                      el("head", el("meta", attr("charset", "utf-8")),
                         el("meta", name("viewport"), attr("content", "width=device-width, initial-scale=1")),
                         el("title", title), el("script", attr("src", options.htmx_src)), el("style", css)),
                      el("body", raw(root_html), meta_node(title, version), el("script", std::string(kJs))));
        return "<!doctype html>" + to_string(doc);
    }

    static void prepare(Page& page, SessionEntry& s) {
        page.session_ = &s.session;
        page.redirect_.clear();
    }

    // GET <mount>[?N]: render page instance N, or create one and redirect to it.
    void handle_get(const std::string& path, const Factory& factory, const httplib::Request& req,
                    httplib::Response& res) {
        auto entry = open_session(req, res);
        std::lock_guard lock(entry->mtx);

        // Wicket-style URLs: a bare numeric key (`/todo?3`) names the page instance.
        std::optional<int> page_id;
        std::map<std::string, std::string, std::less<>> params;
        for (const auto& [k, v] : req.params) {
            if (auto n = v.empty() ? parse_int(k) : std::nullopt) {
                page_id = n;
            } else {
                params.insert_or_assign(k, v);
            }
        }

        Page* page = nullptr;
        if (page_id) {
            auto it = entry->pages.find(*page_id);
            if (it != entry->pages.end() && it->second.page->mount_ == path) {
                it->second.last_used = ++entry->tick;
                page = it->second.page.get();
            }
        }

        if (!page) {
            auto fresh = factory();
            fresh->mount_ = path;
            fresh->params_ = params;
            prepare(*fresh, *entry);
            fresh->on_init();
            int id = entry->next_page_id++;
            entry->pages[id] = {std::move(fresh), ++entry->tick};
            evict_pages(*entry);
            auto url = std::format("{}?{}", path, id);
            for (const auto& [k, v] : params) url += std::format("&{}={}", url_encode(k), url_encode(v));
            res.set_redirect(url);
            return;
        }

        prepare(*page, *entry);
        Ui ui(Pass::Render, nullptr, event_url(*page_id), page->store_);
        page->render(ui);
        page->store_.sweep();
        if (!page->redirect_.empty()) {
            res.set_redirect(page->redirect_);
            return;
        }
        auto body = page->regions_.full(ui);
        res.set_header("Cache-Control", "no-store");
        res.set_content(document(page->title(), body, ++page->version_), "text/html; charset=utf-8");
    }

    // POST /_mw/<page>/<widget>: dispatch pass, render pass, send changed regions.
    void handle_event(const httplib::Request& req, httplib::Response& res) {
        auto page_id = parse_int(req.matches[1].str());
        auto entry = find_session(req);
        if (!entry || !page_id) {
            res.set_header("HX-Refresh", "true");
            return;
        }
        std::lock_guard lock(entry->mtx);
        auto it = entry->pages.find(*page_id);
        if (it == entry->pages.end()) {
            // Expired page: reloading its URL creates a fresh instance.
            res.set_header("HX-Refresh", "true");
            return;
        }
        it->second.last_used = ++entry->tick;
        Page& page = *it->second.page;

        Event ev;
        ev.target = req.matches[2].str();
        for (const auto& [k, v] : req.params) ev.values.insert_or_assign(k, v);

        // Another tab showing this page instance has rendered since this DOM was
        // drawn, so the event may refer to UI that is gone and the tracker no
        // longer knows what this tab shows. Drop the event and resync instead.
        auto v = ev.values.find("_mw_v");
        bool stale = v == ev.values.end() || v->second != std::to_string(page.version_);

        auto url = event_url(*page_id);
        prepare(page, *entry);
        if (!stale) {
            Ui dispatch(Pass::Dispatch, &ev, url, page.store_);
            page.render(dispatch);
        }
        Ui ui(Pass::Render, stale ? nullptr : &ev, url, page.store_);
        if (page.redirect_.empty()) {
            page.render(ui);
            page.store_.sweep();
        }
        if (!page.redirect_.empty()) {
            res.set_header("HX-Redirect", page.redirect_);
            return;
        }

        auto out = stale ? page.regions_.full(ui, true) : page.regions_.delta(ui);
        auto meta = meta_node(page.title(), ++page.version_);
        meta.set(html::hx::swap_oob());
        out += html::to_string(meta);
        res.set_content(out, "text/html; charset=utf-8");
    }

    template <class F>
    void guarded(httplib::Response& res, bool htmx, F&& f) const {
        try {
            f();
        } catch (const std::exception& e) {
            std::cerr << "mywicked: " << e.what() << '\n';
            res.status = 500;
            if (htmx) {
                res.set_content(e.what(), "text/plain; charset=utf-8");
            } else {
                res.set_content(document("Error", html::to_string(html::pre(e.what()))), "text/html; charset=utf-8");
            }
        }
    }
};

Application::Application() : impl_(std::make_unique<Impl>(options)) {}
Application::~Application() = default;

void Application::add_route(std::string path, Factory factory) {
    impl_->routes.emplace_back(std::move(path), std::move(factory));
}

void Application::add_css(std::string_view css) { impl_->css += css; }

void Application::listen(const std::string& host, int port) {
    httplib::Server server;
    for (const auto& [path, factory] : impl_->routes) {
        server.Get(path, [this, path, factory](const httplib::Request& req, httplib::Response& res) {
            impl_->guarded(res, false, [&] { impl_->handle_get(path, factory, req, res); });
        });
    }
    server.Post(R"(/_mw/(\d+)/([\w-]+))", [this](const httplib::Request& req, httplib::Response& res) {
        impl_->guarded(res, true, [&] { impl_->handle_event(req, res); });
    });

    std::cout << "mywicked listening on http://" << host << ':' << port << std::endl;
    if (!server.listen(host, port)) throw std::runtime_error(std::format("cannot listen on {}:{}", host, port));
}

}  // namespace mw
