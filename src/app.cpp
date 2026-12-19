#include "mw/app.hpp"

#include <httplib.h>

#include <cctype>
#include <charconv>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <optional>
#include <random>

namespace mw {

namespace {

constexpr std::string_view kCookie = "mw_sid";

// Full-page chrome; widget styles come from default_css().
constexpr std::string_view kPageCss = R"css(
:root{color-scheme:light dark}
*{box-sizing:border-box}
body{margin:0;font:15px/1.5 system-ui,sans-serif;color:#1d1d1f;background:#f7f7f8}
@media (prefers-color-scheme:dark){body{color:#ececf0;background:#161618}}
body>.mw-root{max-width:40rem;margin:2rem auto;padding:0 1rem}
.mw-nav{display:flex;gap:1rem}
.mw-nav a{color:var(--mw-accent)}
)css";

constexpr std::string_view kJs = R"js(
(() => {
  const meta = () => document.getElementById('mw-meta');
  const syncTitle = () => { const m = meta(); if (m) document.title = m.dataset.title; };
  document.addEventListener('htmx:afterSettle', syncTitle);
  document.addEventListener('htmx:oobAfterSwap', syncTitle);
  // Tell the server which render this DOM came from, plus the CSRF token.
  document.addEventListener('htmx:configRequest', (e) => {
    const m = meta();
    if (!m) return;
    e.detail.parameters['_mw_v'] = m.dataset.version;
    if (m.dataset.csrf) e.detail.parameters['_mw_csrf'] = m.dataset.csrf;
  });
  // Server push: Page::invalidate() sends the changed regions over an event stream.
  // They are out-of-band fragments, applied like htmx applies them, keeping focus
  // and the caret of an input that is replaced.
  const apply = (html) => {
    const t = document.createElement('template');
    t.innerHTML = html;
    for (const el of [...t.content.children]) {
      const cur = el.id && document.getElementById(el.id);
      if (!cur) continue;
      el.removeAttribute('hx-swap-oob');
      const active = document.activeElement;
      const keep = active && active.id && cur.contains(active)
        ? { id: active.id, start: active.selectionStart, end: active.selectionEnd } : null;
      cur.replaceWith(el);
      if (window.htmx) htmx.process(el);
      if (keep) {
        const again = document.getElementById(keep.id);
        if (again) { again.focus(); try { again.setSelectionRange(keep.start, keep.end); } catch (_) {} }
      }
    }
    syncTitle();
  };
  // Server push via long-polling: GET the event URL with ?since=<generation>,
  // apply the response, then re-poll immediately. Each poll holds a server
  // thread for at most ~5 s; 204 means nothing new, 410 means the page expired.
  const m = meta();
  if (m && m.dataset.events) {
    let since = 0;
    let polling = true;
    const poll = async () => {
      while (polling) {
        try {
          const r = await fetch(m.dataset.events + '?since=' + since);
          if (r.status === 410) { polling = false; return; }
          if (r.status === 200) {
            apply(await r.text());
            const cur = meta();
            if (cur) since = Number(cur.dataset.version) || since;
          }
        } catch (_) { /* network error: retry after a pause */ }
        if (!polling) return;
        await new Promise(r => setTimeout(r, 100));
      }
    };
    poll();
    // Stop polling when the page is hidden for a long time is left to the browser's
    // fetch lifecycle; the server times out idle polls in ~5 s.
  }
  document.addEventListener('htmx:responseError', (e) => {
    let box = document.getElementById('mw-error');
    if (!box) { box = document.createElement('pre'); box.id = 'mw-error'; box.onclick = () => box.remove(); document.body.append(box); }
    box.textContent = e.detail.xhr.responseText || ('HTTP ' + e.detail.xhr.status);
  });
})();
)js";

// Invalidation from any thread, fanned out to every connected event stream of
// this page instance (one per browser tab). Each stream tracks the last
// generation it sent; poke() bumps the generation and wakes all waiters.
struct Push {
    std::mutex mtx;
    std::condition_variable cv;
    std::uint64_t generation = 0;

    void poke() {
        {
            std::lock_guard lock(mtx);
            ++generation;
        }
        cv.notify_all();
    }
};

struct PageSlot {
    std::mutex mtx;  // serializes access to this page instance (finer-grained than session mtx)
    std::unique_ptr<PageRuntime> runtime;
    std::string mount;
    std::uint64_t last_used = 0;
    std::shared_ptr<Push> push = std::make_shared<Push>();
};

struct SessionEntry {
    std::mutex mtx;  // serializes requests within one session
    Session session;
    std::map<int, PageSlot> pages;
    int next_page_id = 1;
    std::uint64_t tick = 0;
    std::string csrf_token;  // generated on session creation
    std::chrono::steady_clock::time_point last_access = std::chrono::steady_clock::now();  // guarded by Impl::mtx
};

std::string new_random_token() {
    std::random_device rd;
    std::string id;
    for (int i = 0; i < 4; ++i) id += std::format("{:08x}", rd());
    return id;
}

std::string new_session_id() { return new_random_token(); }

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

Params all_cookies(const httplib::Request& req) {
    Params out;
    auto header = req.get_header_value("Cookie");
    std::string_view rest = header;
    while (!rest.empty()) {
        auto semi = rest.find(';');
        auto part = rest.substr(0, semi);
        rest = semi == std::string_view::npos ? std::string_view() : rest.substr(semi + 1);
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        auto eq = part.find('=');
        if (eq == std::string_view::npos || eq == 0) continue;
        out.emplace(std::string(part.substr(0, eq)), std::string(part.substr(eq + 1)));
    }
    return out;
}

void add_cookies(httplib::Response& res, const std::vector<Cookie>& cookies) {
    // Several headers of one name are allowed; httplib keeps them all.
    for (const auto& c : cookies) res.headers.emplace("Set-Cookie", set_cookie_header(c));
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

// Carries the title, render version, event stream and CSRF token outside
// #mw-root, so it can be swapped without touching the page's regions.
html::Node meta_node(std::string_view title, std::uint64_t version, int page_id,
                      std::string_view csrf_token = {}) {
    using namespace html;
    auto n = div(id("mw-meta"), flag("hidden"), attr("data-title", std::string(title)),
                 attr("data-version", std::to_string(version)),
                 attr("data-events", std::format("/_mw/{}/events", page_id)));
    if (!csrf_token.empty()) n.set(attr("data-csrf", std::string(csrf_token)));
    return n;
}

}  // namespace

struct Application::Impl {
    explicit Impl(Application& a) : app(a), css(std::string(default_css()) + std::string(kPageCss)) {}

    Application& app;
    std::string css;
    std::string scripts;
    struct Asset {
        std::string path, body, type;
    };
    std::vector<Asset> assets;

    struct Route {
        std::string method, pattern;
        RouteHandler handler;
    };
    std::vector<Route> routes;

    std::mutex server_mtx;
    std::mutex poll_count_mtx;
    std::size_t poll_count = 0;
    httplib::Server* server = nullptr;
    bool stopping = false;

    std::mutex mtx;
    std::unordered_map<std::string, std::shared_ptr<SessionEntry>> sessions;

    RequestInfo request_info(const httplib::Request& req) const {
        RequestInfo info{all_cookies(req), req.remote_addr};
        if (app.options.trust_forwarded_for) {
            auto fwd = req.get_header_value("X-Forwarded-For");
            if (!fwd.empty()) {
                auto comma = fwd.find(',');
                info.remote_addr = fwd.substr(0, comma);
                while (!info.remote_addr.empty() && info.remote_addr.back() == ' ') info.remote_addr.pop_back();
            }
        }
        return info;
    }

    void handle_route(const Route& r, const httplib::Request& req, httplib::Response& res) const {
        HttpRequest in;
        in.method = req.method;
        in.path = req.path;
        for (const auto& [k, v] : req.params) in.query.insert_or_assign(k, v);
        for (const auto& m : req.matches) in.matches.push_back(m.str());
        in.body = req.body;
        in.info = request_info(req);
        for (const auto& [k, v] : req.headers) in.headers.emplace_back(k, v);
        HttpResponse out;
        r.handler(in, out);
        set_security_headers(res);
        res.status = out.status;
        for (const auto& [k, v] : out.headers) res.headers.emplace(k, v);
        add_cookies(res, out.cookies);
        res.set_content(out.body, out.content_type);
    }

    std::shared_ptr<SessionEntry> find_session(const httplib::Request& req) {
        auto id = cookie_value(req, kCookie);
        auto now = std::chrono::steady_clock::now();
        {
            std::lock_guard lock(mtx);
            // A linear sweep per request is fine at prototype scale.
            std::erase_if(sessions,
                          [&](const auto& kv) { return now - kv.second->last_access > app.options.session_timeout; });
            auto it = sessions.find(id);
            if (it != sessions.end()) {
                it->second->last_access = now;
                return it->second;
            }
        }
        // Not in memory: try the external store.
        if (app.options.session_store && !id.empty()) {
            auto data = app.options.session_store->load(id);
            if (!data.empty()) {
                auto s = std::make_shared<SessionEntry>();
                s->csrf_token = new_random_token();
                s->session.restore(data);
                std::lock_guard lock(mtx);
                sessions[id] = s;
                s->last_access = now;
                return s;
            }
        }
        return nullptr;
    }

    std::shared_ptr<SessionEntry> open_session(const httplib::Request& req, httplib::Response& res) {
        if (auto s = find_session(req)) return s;
        auto id = new_session_id();
        auto s = std::make_shared<SessionEntry>();
        s->csrf_token = new_random_token();
        {
            std::lock_guard lock(mtx);
            sessions[id] = s;
        }
        res.set_header("Set-Cookie", cookie_header(id));
        return s;
    }

    void persist_session(const std::string& id, SessionEntry& s) {
        if (app.options.session_store) {
            app.options.session_store->save(id, s.session.save());
        }
    }

    // OWASP-recommended security headers on every response.
    void set_security_headers(httplib::Response& res) const {
        const auto& o = app.options;
        if (!o.content_security_policy.empty())
            res.set_header("Content-Security-Policy", o.content_security_policy);
        if (!o.referrer_policy.empty())
            res.set_header("Referrer-Policy", o.referrer_policy);
        res.set_header("X-Content-Type-Options", "nosniff");
        res.set_header("X-Frame-Options", "SAMEORIGIN");
        if (o.hsts)
            res.set_header("Strict-Transport-Security", "max-age=31536000; includeSubDomains");
    }

    // Constant-time comparison to avoid timing attacks on tokens.
    static bool constant_time_equal(std::string_view a, std::string_view b) {
        if (a.size() != b.size()) return false;
        unsigned char diff = 0;
        for (std::size_t i = 0; i < a.size(); ++i) diff |= static_cast<unsigned char>(a[i] ^ b[i]);
        return diff == 0;
    }

    // Regenerate the session ID (call after login to prevent session fixation).
    // Returns the new ID; the caller must set the new cookie.
    std::string rotate_session_id(const httplib::Request& req, httplib::Response& res) {
        auto old_id = cookie_value(req, kCookie);
        std::shared_ptr<SessionEntry> entry;
        {
            std::lock_guard lock(mtx);
            auto it = sessions.find(old_id);
            if (it == sessions.end()) return {};
            entry = it->second;
            sessions.erase(it);
        }
        auto new_id = new_session_id();
        {
            std::lock_guard lock(mtx);
            sessions[new_id] = entry;
        }
        entry->csrf_token = new_random_token();  // also rotate CSRF token
        res.set_header("Set-Cookie", cookie_header(new_id));
        return new_id;
    }

    std::string cookie_header(std::string_view id) const {
        std::string flags = "Path=/; HttpOnly; SameSite=Lax";
        if (app.options.secure_cookies) flags += "; Secure";
        return std::format("{}={}; {}", kCookie, id, flags);
    }

    void evict_pages(SessionEntry& s) const {
        while (s.pages.size() > app.options.max_pages_per_session) {
            auto oldest = std::ranges::min_element(s.pages, {}, [](const auto& kv) { return kv.second.last_used; });
            s.pages.erase(oldest);
        }
    }

    std::string document(std::string_view title, const std::string& root_html, std::uint64_t version = 0,
                         int page_id = 0, std::string_view csrf_token = {}) const {
        using namespace html;
        auto doc = el("html", attr("lang", "en"),
                      el("head", el("meta", attr("charset", "utf-8")),
                         el("meta", name("viewport"), attr("content", "width=device-width, initial-scale=1")),
                         el("title", title), el("script", attr("src", app.options.htmx_src)), el("style", css),
                         raw(app.options.head_html)),
                      el("body", raw(root_html), meta_node(title, version, page_id, csrf_token),
                         el("script", std::string(kJs)),
                         el("script", raw(scripts))));
        return "<!doctype html>" + to_string(doc);
    }

    // GET <mount>[?N]: render page instance N, or create one and redirect to it.
    void handle_get(const std::string& path, const Factory& factory, const httplib::Request& req,
                    httplib::Response& res) {
        set_security_headers(res);
        auto entry = open_session(req, res);

        // Auth gate: if configured, require a logged-in session before serving any page.
        if (app.options.auth_gate && !app.options.auth_gate(entry->session)) {
            res.status = 401;
            res.set_content("Unauthorized", "text/plain; charset=utf-8");
            return;
        }

        // Wicket-style URLs: a bare numeric key (`/todo?3`) names the page instance.
        // `?3.7` names page instance 3 at version 7 (back button).
        std::optional<int> page_id;
        std::optional<std::uint64_t> page_version;
        Params params;
        for (const auto& [k, v] : req.params) {
            if (auto n = v.empty() ? parse_int(k) : std::nullopt) {
                page_id = n;
            } else if (auto dot = k.find('.'); dot != std::string::npos) {
                auto pid = parse_int(k.substr(0, dot));
                auto ver = parse_int(k.substr(dot + 1));
                if (pid && ver && *ver > 0) {
                    page_id = *pid;
                    page_version = static_cast<std::uint64_t>(*ver);
                } else {
                    params.insert_or_assign(k, v);
                }
            } else {
                params.insert_or_assign(k, v);
            }
        }

        PageSlot* slot = nullptr;
        {
            // Session lock only for page map access — not held during render.
            std::lock_guard slock(entry->mtx);
            if (page_id) {
                auto it = entry->pages.find(*page_id);
                if (it != entry->pages.end() && it->second.mount == path) slot = &it->second;
            }
            if (!slot) {
                int id = entry->next_page_id++;
                auto url = std::format("{}?{}", path, id);
                for (const auto& [k, v] : params) url += std::format("&{}={}", url_encode(k), url_encode(v));
                PageRuntime::Options opts{
                    .event_url = event_url(id), .params = std::move(params), .request = request_info(req)};
                auto runtime = std::make_unique<PageRuntime>(factory(), entry->session, std::move(opts));
                if (app.options.page_history_versions > 0) runtime->enable_history(app.options.page_history_versions);
                auto push = std::make_shared<Push>();
                runtime->on_invalidate([push] { push->poke(); });
                auto [it, inserted] = entry->pages.try_emplace(id);
                it->second.runtime = std::move(runtime);
                it->second.mount = path;
                it->second.last_used = ++entry->tick;
                it->second.push = std::move(push);
                slot = &it->second;
                evict_pages(*entry);
                res.set_redirect(url);
                return;
            }
            slot->last_used = ++entry->tick;
        }

        // Page-level lock for the actual render — other pages in the same session proceed.
        std::lock_guard plock(slot->mtx);
        PageRuntime* runtime = slot->runtime.get();
        int runtime_id = page_id.value_or(0);
        runtime->set_request(request_info(req));
        // Back-button: ?N.M renders version M of page N (read-only snapshot).
        PageRuntime::Update up = page_version && runtime->has_version(*page_version)
                                      ? runtime->render_at(*page_version)
                                      : runtime->render();
        add_cookies(res, up.cookies);
        if (!up.redirect.empty()) {
            res.set_redirect(up.redirect);
            return;
        }
        res.set_header("Cache-Control", "no-store");
        res.set_content(document(runtime->title(), up.html, runtime->version(), runtime_id, entry->csrf_token),
                        "text/html; charset=utf-8");
        persist_session(cookie_value(req, kCookie), *entry);
    }

    // POST /_mw/<page>/<widget>: run the event, send changed regions.
    void handle_event(const httplib::Request& req, httplib::Response& res) {
        set_security_headers(res);
        auto page_id = parse_int(req.matches[1].str());
        auto entry = find_session(req);
        if (!entry || !page_id) {
            res.set_header("HX-Refresh", "true");
            return;
        }
        if (app.options.auth_gate && !app.options.auth_gate(entry->session)) {
            res.status = 401;
            res.set_content("Unauthorized", "text/plain; charset=utf-8");
            return;
        }
        PageSlot* slot = nullptr;
        {
            std::lock_guard slock(entry->mtx);
            auto it = entry->pages.find(*page_id);
            if (it == entry->pages.end()) {
                // Expired page: reloading its URL creates a fresh instance.
                res.set_header("HX-Refresh", "true");
                return;
            }
            // CSRF: the token from the page's meta must match the session's (constant-time).
            auto csrf_it = req.params.find("_mw_csrf");
            if (csrf_it == req.params.end() || !constant_time_equal(csrf_it->second, entry->csrf_token)) {
                res.status = 403;
                res.set_content("CSRF token mismatch", "text/plain; charset=utf-8");
                return;
            }
            it->second.last_used = ++entry->tick;
            slot = &it->second;
        }

        // Page-level lock for event handling + render.
        std::lock_guard plock(slot->mtx);
        PageRuntime& runtime = *slot->runtime;

        Event ev;
        ev.target = req.matches[2].str();
        for (const auto& [k, v] : req.params) {
            if (k == "_mw_csrf") continue;  // not a widget value
            ev.values.insert_or_assign(k, v);  // last value wins
        }

        // Another tab showing this page instance has rendered since this DOM was
        // drawn, so the event may refer to UI that is gone and the tracker no
        // longer knows what this tab shows. Drop the event and resync instead.
        auto v = ev.values.find("_mw_v");
        std::uint64_t seen = 0;
        bool stale = v == ev.values.end() || std::from_chars(v->second.data(), v->second.data() + v->second.size(), seen).ec != std::errc() ||
                     !runtime.current(seen);

        runtime.set_request(request_info(req));
        auto up = stale ? runtime.resync() : runtime.handle(ev);
        add_cookies(res, up.cookies);
        if (!up.redirect.empty()) {
            res.set_header("HX-Redirect", up.redirect);
            return;
        }
        auto meta = meta_node(runtime.title(), runtime.version(), *page_id, entry->csrf_token);
        meta.set(html::hx::swap_oob());
        res.set_content(up.html + html::to_string(meta), "text/html; charset=utf-8");
        persist_session(cookie_value(req, kCookie), *entry);
    }

    // GET /_mw/<page>/events?since=G: long-poll for the next invalidate after
    // generation G. Returns the changed regions (200) or 204 (timeout, ~5 s).
    // The client re-polls immediately, so each request holds a server thread for
    // at most a few seconds instead of for the whole time the tab is open.
    void handle_events(const httplib::Request& req, httplib::Response& res) {
        set_security_headers(res);
        auto page_id = parse_int(req.matches[1].str());
        auto entry = find_session(req);
        PageSlot* slot = nullptr;
        std::shared_ptr<Push> push;
        if (entry && page_id) {
            std::lock_guard slock(entry->mtx);
            if (auto it = entry->pages.find(*page_id); it != entry->pages.end()) {
                slot = &it->second;
                push = it->second.push;
            }
        }
        if (!slot) {  // the page expired
            res.status = 410;  // Gone: client stops polling
            return;
        }
        std::uint64_t since = 0;
        if (auto it = req.params.find("since"); it != req.params.end())
            std::from_chars(it->second.data(), it->second.data() + it->second.size(), since);

        std::uint64_t gen;
        {
            std::unique_lock lock(push->mtx);
            push->cv.wait_for(lock, app.options.event_poll_timeout, [&] { return push->generation > since; });
            gen = push->generation;
        }
        if (gen <= since) {  // timeout: nothing new
            res.status = 204;
            return;
        }
        // Page-level lock for the refresh — other pages in the same session are not blocked.
        std::lock_guard plock(slot->mtx);
        if (!slot->runtime) {  // page was evicted while we waited
            res.status = 410;
            return;
        }
        auto html_out = guarded_refresh(*slot->runtime);
        if (html_out.empty()) {  // another poller already rendered this generation
            res.status = 204;
            return;
        }
        auto meta = meta_node(slot->runtime->title(), slot->runtime->version(), *page_id, entry->csrf_token);
        meta.set(html::hx::swap_oob());
        res.set_header("Cache-Control", "no-store");
        res.set_content(html_out + html::to_string(meta), "text/html; charset=utf-8");
    }

    static std::string guarded_refresh(PageRuntime& runtime) {
        try {
            return runtime.refresh().html;
        } catch (const std::exception& e) {
            std::cerr << "mywicked: refresh: " << e.what() << '\n';
            return {};
        }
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

Application::Application() : impl_(std::make_unique<Impl>(*this)) {}
Application::~Application() = default;

void Application::add_css(std::string_view css) { impl_->css += css; }

void Application::add_script(std::string_view js) { impl_->scripts += js; }

void Application::serve(std::string path, std::string body, std::string content_type) {
    impl_->assets.push_back({std::move(path), std::move(body), std::move(content_type)});
}

void Application::route(std::string method, std::string pattern, RouteHandler handler) {
    impl_->routes.push_back({std::move(method), std::move(pattern), std::move(handler)});
}

std::string Application::rotate_session(const HttpRequest& req, HttpResponse& res) {
    // Build a minimal httplib::Request from the HttpRequest to reuse the impl.
    httplib::Request hreq;
    if (!req.headers.empty()) {
        std::string cookie_header;
        for (const auto& [k, v] : req.headers) {
            if (k == "Cookie") cookie_header = v;
            hreq.headers.emplace(k, v);
        }
    }
    // Reconstruct cookie from the HttpRequest headers
    std::string cookie_str;
    for (const auto& [k, v] : req.headers) if (k == "Cookie") cookie_str = v;
    httplib::Request hreq2;
    hreq2.headers.emplace("Cookie", cookie_str);
    httplib::Response hres;
    auto new_id = impl_->rotate_session_id(hreq2, hres);
    for (const auto& [k, v] : hres.headers) res.headers.push_back({k, v});
    return new_id;
}

void Application::stop() {
    std::lock_guard lock(impl_->server_mtx);
    impl_->stopping = true;
    if (impl_->server) impl_->server->stop();
}

void Application::listen(const std::string& host, int port) {
    httplib::Server server;
    // Every open page holds a thread for its event stream.
    server.new_task_queue = [n = options.threads] { return new httplib::ThreadPool(n); };
    for (const auto& r : impl_->routes) {
        auto h = [this, &r](const httplib::Request& req, httplib::Response& res) {
            impl_->guarded(res, true, [&] { impl_->handle_route(r, req, res); });
        };
        if (r.method == "GET") server.Get(r.pattern, h);
        else if (r.method == "POST") server.Post(r.pattern, h);
        else if (r.method == "PUT") server.Put(r.pattern, h);
        else if (r.method == "PATCH") server.Patch(r.pattern, h);
        else if (r.method == "DELETE") server.Delete(r.pattern, h);
        else throw std::invalid_argument("mw::Application::route: unsupported method " + r.method);
    }
    for (const auto& [path, factory] : pages()) {
        server.Get(path, [this, path, factory](const httplib::Request& req, httplib::Response& res) {
            impl_->guarded(res, false, [&] { impl_->handle_get(path, factory, req, res); });
        });
    }
    for (const auto& a : impl_->assets) {
        server.Get(a.path, [&a](const httplib::Request&, httplib::Response& res) {
            res.set_header("Cache-Control", "public, max-age=31536000, immutable");
            res.set_content(a.body, a.type);
        });
    }
    server.Get(R"(/_mw/htmx.min.js)", [this](const httplib::Request&, httplib::Response& res) {
        if (options.htmx_bundle.empty()) {
            res.status = 404;
            res.set_content("htmx bundle not set; configure options.htmx_bundle or options.htmx_src", "text/plain");
            return;
        }
        res.set_header("Cache-Control", "public, max-age=31536000, immutable");
        res.set_content(options.htmx_bundle, "application/javascript; charset=utf-8");
    });
    server.Get(R"(/_mw/(\d+)/events)", [this](const httplib::Request& req, httplib::Response& res) {
        // Cap concurrent long-polls to protect the thread pool.
        if (options.max_event_polls > 0) {
            std::lock_guard lock(impl_->poll_count_mtx);
            if (impl_->poll_count >= options.max_event_polls) {
                res.status = 204;  // client retries immediately
                return;
            }
            ++impl_->poll_count;
            res.set_header("X-mw-poll", "1");  // marker so we can decrement on completion
        }
        struct PollGuard {
            Application::Impl* impl;
            ~PollGuard() {
                if (impl) {
                    std::lock_guard lock(impl->poll_count_mtx);
                    if (impl->poll_count > 0) --impl->poll_count;
                }
            }
        } guard{options.max_event_polls > 0 ? impl_.get() : nullptr};
        impl_->handle_events(req, res);
    });
    server.Post(R"(/_mw/(\d+)/([\w-]+))", [this](const httplib::Request& req, httplib::Response& res) {
        impl_->guarded(res, true, [&] { impl_->handle_event(req, res); });
    });

    {
        std::lock_guard lock(impl_->server_mtx);
        if (impl_->stopping) return;
        impl_->server = &server;
    }
    std::cout << "mywicked listening on http://" << host << ':' << port << std::endl;
    bool ok = server.listen(host, port);
    {
        std::lock_guard lock(impl_->server_mtx);
        impl_->server = nullptr;
        if (impl_->stopping) return;
    }
    if (!ok) throw std::runtime_error(std::format("cannot listen on {}:{}", host, port));
}

std::string HttpRequest::header(std::string_view name) const {
    auto lower = [](unsigned char c) { return static_cast<char>(std::tolower(c)); };
    for (const auto& [k, v] : headers) {
        if (k.size() == name.size() && std::equal(k.begin(), k.end(), name.begin(), [&](char a, char b) {
                return lower(a) == lower(b);
            }))
            return v;
    }
    return {};
}

std::string HttpRequest::param(std::string_view name) const {
    auto it = query.find(name);
    return it == query.end() ? std::string() : it->second;
}

}  // namespace mw
