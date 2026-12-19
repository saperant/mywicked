# Security guide

Threat model, built-in protections, and a production checklist for mywicked apps.

## Threat model

| Threat | Mitigation in mywicked | What you must add |
|---|---|---|
| XSS (cross-site scripting) | All text/attributes escaped automatically by `escape_text`/`escape_attr` | Use `h::raw()` only for trusted content |
| CSRF (cross-site request forgery) | Per-session token in `#mw-meta[data-csrf]`, validated constant-time on every POST (403 on mismatch) | Enable `secure_cookies` behind HTTPS |
| Session fixation | `rotate_session(req, res)` regenerates session ID + CSRF token | Call it after successful login |
| Clickjacking | `X-Frame-Options: SAMEORIGIN` + CSP `frame-ancestors 'self'` | — |
| MIME sniffing | `X-Content-Type-Options: nosniff` | — |
| Info leakage via referrer | `Referrer-Policy: strict-origin-when-cross-origin` | — |
| Timing attacks on tokens | Constant-time CSRF comparison | — |
| Unauthorized access | `options.auth_gate` checks session before serving any page | Implement login flow; use reverse proxy OIDC for production |
| DoS via resource exhaustion | `options.max_event_polls` caps concurrent long-polls; `options.threads` caps total | Reverse proxy rate limiting; `max_pages_per_session` limits page instances |
| Data interception | — (mywicked does not do TLS) | **Always use HTTPS in production** — terminate TLS at Caddy/nginx |

## Built-in protections (automatic)

Every HTML and event response includes:

```
Content-Security-Policy: default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; ...
X-Frame-Options: SAMEORIGIN
X-Content-Type-Options: nosniff
Referrer-Policy: strict-origin-when-cross-origin
```

Session cookie: `HttpOnly; SameSite=Lax; Path=/` (+ `Secure` when `options.secure_cookies = true`).

## Configuration reference

```cpp
mw::Application app;

// HTTPS deployments: mark cookies Secure, enable HSTS
app.options.secure_cookies = true;
app.options.hsts = true;

// Custom CSP (adjust for your app's needs)
app.options.content_security_policy =
    "default-src 'self'; script-src 'self'; style-src 'self'; ...";

// Resource limits
app.options.max_event_polls = 200;           // cap concurrent long-polls
app.options.event_poll_timeout = std::chrono::seconds(3);
app.options.threads = 128;                    // total server threads
app.options.max_pages_per_session = 10;     // page instances per session

// Auth gate: require login for all pages
app.options.auth_gate = [](const mw::Session& s) {
    return s.get<bool>("mw:auth");
};
```

## Login flow with session rotation

```cpp
struct User {
    int id = 0;
    std::string name;
    bool admin = false;
};

// Auth gate: a session is "logged in" when User::id > 0
app.options.auth_gate = [](const mw::Session& s) {
    return s.get<User>().id > 0;
};

app.route("POST", R"(/login)", [&](const mw::HttpRequest& req, mw::HttpResponse& res) {
    auto form = parse_form(req.body);
    std::string user = form["user"], pass = form["pass"];

    // SQL with sqlpp23 (see architecture.md) — always parameterized:
    //   auto result = db(select(user.id, user.name).from(users).where(users.name == user and users.pass_hash == hash(pass)));
    
    if (auto row = db_lookup(user, pass)) {  // your DB call
        // Identify the user in the session — this is the canonical way:
        // session().get<User>() returns the session-scoped User struct.
        // All pages in this session now see the same User.
        // (In a route handler, access the session via the page machinery or
        //  store user id in a cookie-backed session — see below.)
        app.rotate_session(req, res);  // prevent session fixation
        res.headers.push_back({"HX-Redirect", "/dashboard"});
    } else {
        res.status = 401;
        res.body = "Invalid credentials";
    }
});
```

### Identifying the user in pages

Inside a `Page`, the session is available via `session()`:

```cpp
class DashboardPage : public mw::Page {
    void render(mw::Ui& ui) override {
        auto& user = session().get<User>();   // session-scoped, shared across pages
        ui.heading(std::format("Welcome, {}", user.name));
        if (user.admin) ui.text("Admin panel...");
    }
};
```

`Session::get<T>()` returns a single instance of `T` per session — this is how you
identify the logged-in user in code after login. Store the user ID/name/roles in a
struct (e.g. `User`), put it in the session, and every page reads it via `session().get<User>()`.

For persistence across server restarts, subclass `Session` and override
`save()`/`restore()` to serialize `User`, and use a `SessionStore` (e.g. Redis —
see architecture.md).

## Production checklist

- [ ] **HTTPS everywhere** — terminate TLS at Caddy/nginx, never expose plain HTTP
- [ ] `options.secure_cookies = true` + `options.hsts = true`
- [ ] `app.rotate_session()` after login
- [ ] `options.auth_gate` set (or proxy-level OIDC)
- [ ] `options.max_event_polls` set to protect the thread pool
- [ ] Reverse proxy rate limiting enabled
- [ ] Database access uses prepared statements (no string-concatenated SQL)
- [ ] `options.session_store` backed by Redis (not in-memory) for multi-instance
- [ ] Secrets (DB passwords, API keys) in environment variables, never in code
- [ ] `options.htmx_bundle` populated (no CDN dependency in production)
- [ ] Regular dependency updates (cpp-httplib, htmx)
- [ ] Log and monitor 401/403 rates for attack detection

## What to do if you're unsure

Default to the reverse proxy for security (TLS, rate limiting, auth) and keep the
mywicked app on localhost. This is the safest deployment: the app never faces the
internet directly.
