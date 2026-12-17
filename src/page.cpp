#include "mw/page.hpp"

namespace mw {

std::string Page::param(std::string_view name) const {
    auto it = params_.find(name);
    return it == params_.end() ? std::string() : it->second;
}

std::string Page::cookie(std::string_view name) const {
    auto it = request_->cookies.find(name);
    return it == request_->cookies.end() ? std::string() : it->second;
}

std::string set_cookie_header(const Cookie& c) {
    std::string out = std::format("{}={}; Path={}", c.name, c.value, c.path);
    if (c.max_age >= 0) out += std::format("; Max-Age={}", c.max_age);
    if (c.http_only) out += "; HttpOnly";
    if (c.secure) out += "; Secure";
    if (!c.same_site.empty()) out += "; SameSite=" + c.same_site;
    return out;
}

const PageRegistry::Factory* PageRegistry::find(std::string_view name) const {
    for (const auto& [n, factory] : pages_) {
        if (n == name) return &factory;
    }
    return nullptr;
}

void PageRegistry::add(std::string name, Factory factory) { pages_.emplace_back(std::move(name), std::move(factory)); }

PageRuntime::PageRuntime(std::unique_ptr<Page> page, Session& session, Options opts)
    : page_(std::move(page)), opts_(std::move(opts)) {
    page_->session_ = &session;
    page_->params_ = opts_.params;
    page_->request_ = &opts_.request;
    page_->on_init();
}

PageRuntime::Update PageRuntime::run(const Event* ev, bool dispatch,
                                     const std::function<std::string(const Ui&)>& emit) {
    page_->redirect_.clear();
    page_->cookies_.clear();
    if (dispatch) {
        Ui ui(Pass::Dispatch, ev, opts_.event_url, store_, opts_.root_id);
        page_->render(ui);
    }
    Update up;
    if (page_->redirect_.empty()) {
        Ui ui(Pass::Render, ev, opts_.event_url, store_, opts_.root_id);
        page_->render(ui);
        store_.sweep();
        if (page_->redirect_.empty()) up.html = emit(ui);
    }
    up.redirect = page_->redirect_;
    up.cookies = std::move(page_->cookies_);
    page_->cookies_.clear();
    ++version_;
    if (max_versions_ > 0) {
        history_[version_] = page_->save();
        while (history_.size() > max_versions_) history_.erase(history_.begin());
    }
    return up;
}

PageRuntime::Update PageRuntime::render() {
    auto up = run(nullptr, false, [&](const Ui& ui) { return regions_.full(ui); });
    settled_ = version_;
    return up;
}

PageRuntime::Update PageRuntime::handle(const Event& ev) {
    auto up = run(&ev, true, [&](const Ui& ui) { return regions_.delta(ui); });
    settled_ = version_;
    return up;
}

PageRuntime::Update PageRuntime::refresh() {
    return run(nullptr, false, [&](const Ui& ui) { return regions_.delta(ui); });
}

PageRuntime::Update PageRuntime::resync() {
    auto up = run(nullptr, false, [&](const Ui& ui) { return regions_.full(ui, true); });
    settled_ = version_;
    return up;
}

void PageRuntime::enable_history(std::size_t max_versions) {
    max_versions_ = max_versions;
    history_[version_] = page_->save();
}

bool PageRuntime::has_version(std::uint64_t v) const {
    return history_.contains(v);
}

PageRuntime::Update PageRuntime::render_at(std::uint64_t v) {
    auto it = history_.find(v);
    if (it == history_.end()) return render();  // unknown version: render latest
    // Snapshot current state so we can restore it after the read-only render.
    auto current_state = page_->save();
    page_->restore(it->second);
    // Read-only render: save/restore version, settled and history so render_at
    // does not advance the page or pollute the history.
    auto saved_version = version_;
    auto saved_settled = settled_;
    auto saved_max = max_versions_;
    max_versions_ = 0;
    auto up = run(nullptr, false, [&](const Ui& ui) { return regions_.full(ui); });
    version_ = saved_version;
    settled_ = saved_settled;
    max_versions_ = saved_max;
    page_->restore(current_state);  // put the current state back
    return up;
}

std::string PageRuntime::save() const {
    // Simple framing: session state and page state separated by a newline.
    // Empty session save means an empty first line.
    auto s = page_->session_->save();
    auto p = page_->save();
    return std::to_string(s.size()) + ":" + s + p;
}

void PageRuntime::restore(std::string_view data) {
    if (data.empty()) return;
    auto colon = data.find(':');
    if (colon == std::string_view::npos) return;
    auto len = std::stoull(std::string(data.substr(0, colon)));
    if (len > data.size() - colon - 1) return;
    page_->session_->restore(data.substr(colon + 1, len));
    page_->restore(data.substr(colon + 1 + len));
}

std::string_view default_css() {
    return R"css(
.mw-root{--mw-accent:#2f6fde;--mw-line:color-mix(in srgb,currentColor 22%,transparent);--mw-muted:color-mix(in srgb,currentColor 62%,transparent)}
.mw-root,.mw-col{display:flex;flex-direction:column;align-items:flex-start;gap:.75rem}
.mw-row{display:flex;flex-wrap:wrap;align-items:center;gap:.5rem}
.mw-root [data-mw-region]{display:contents}
.mw-card{align-self:stretch;padding:1rem;border:1px solid var(--mw-line);border-radius:10px}
.mw-root :is(h1,h2,h3){margin:.25rem 0}
.mw-root button{font:inherit;padding:.3rem .8rem;border:1px solid var(--mw-line);border-radius:6px;background:transparent;color:inherit;cursor:pointer}
.mw-root button:hover{border-color:var(--mw-accent)}
.mw-root :is(input:not([type=checkbox]),select,textarea){font:inherit;padding:.3rem .6rem;border:1px solid var(--mw-line);border-radius:6px;background:transparent;color:inherit}
.mw-root canvas{display:block;max-width:100%;height:auto}
.mw-field{display:flex;flex-direction:column;gap:.2rem}
.mw-field>span{font-size:.85em;color:var(--mw-muted)}
.mw-field-label{font-size:.85em;color:var(--mw-muted)}
.mw-check{display:inline-flex;align-items:center;gap:.4rem}
.mw-radio-group{display:flex;flex-direction:column;gap:.3rem}
.mw-table{border-collapse:collapse;width:100%}
.mw-table th,.mw-table td{padding:.3rem .6rem;border-bottom:1px solid var(--mw-line);text-align:left}
.mw-table th{color:var(--mw-muted);font-weight:600}
#mw-error{position:fixed;inset:auto 1rem 1rem 1rem;margin:0;padding:1rem;background:#b3261e;color:#fff;border-radius:8px;white-space:pre-wrap;cursor:pointer;z-index:1000}
)css";
}

}  // namespace mw
