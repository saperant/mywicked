# Architecture & ecosystem

Where mywicked fits, what surrounds it, and how the pieces connect in production.

## The big picture

```
┌─────────────────────────────────────────────────────────┐
│  Browser                                                 │
│  ┌─────────────┐  ┌──────────────┐  ┌─────────────────┐  │
│  │  htmx       │  │  mw.js       │  │  Canvas/WebGL    │  │
│  │  (server)   │  │  (WASM host) │  │  (WASM host)    │  │
│  └──────┬──────┘  └──────┬───────┘  └─────────────────┘  │
├─────────┼────────────────┼──────────────────────────────────┤
│  Reverse proxy / CDN (nginx, Caddy, Traefik, Cloudflare) │
│  - TLS termination (Let's Encrypt)                        │
│  - Static file caching                                   │
│  - Rate limiting, IP blocking                            │
│  - Optional: OAuth2/OIDC auth (oauth2-proxy, Pocket ID)  │
├──────────────────────────────────────────────────────────┤
│  mywicked Application (C++ binary)                        │
│  ┌──────────┐  ┌───────────┐  ┌──────────────────────┐  │
│  │ mw_core  │  │ mw_server │  │ mw_wasm (optional)   │  │
│  │ html/ui/ │  │ HTTP +    │  │ runs in browser      │  │
│  │ page     │  │ sessions  │  │                      │  │
│  └──────────┘  └───────────┘  └──────────────────────┘  │
├──────────────────────────────────────────────────────────┤
│  Backend services                                        │
│  - Database (PostgreSQL, SQLite, Redis)                  │
│  - Session store (Redis via SessionStore)                │
│  - Object storage (S3, MinIO)                            │
│  - Message queue (Redis pub/sub, RabbitMQ)              │
└──────────────────────────────────────────────────────────┘
```

## mywicked's role

mywicked is the **application layer** — it does not compete with nginx or a database.
It sits between the reverse proxy and your domain logic:

| Layer | Tool | mywicked's relationship |
|---|---|---|
| Reverse proxy / CDN | nginx, Caddy, Traefik, Cloudflare | **Use together.** mywicked never replaces this. The proxy handles TLS, static files, rate limiting. |
| Web framework | Django, Rails, Express, Wt | mywicked is in this category, but lighter: no ORM, no template engine, no middleware stack. HTML is C++ code. |
| Frontend framework | React, Vue, Svelte | Alternative approach: mywicked sends HTML fragments (via htmx), not a JS bundle. WASM host is the opt-in for canvas-heavy UIs. |
| HTTP server library | cpp-httplib (default), Drogon, Boost.Beast, uWebSockets, mongoose | mywicked uses cpp-httplib by default. The `mw_core` layers are host-neutral — only `app.cpp` changes if you swap. |
| Database | PostgreSQL, SQLite, Redis | mywicked has no ORM. Recommended C++ SQL library: **[sqlpp23](https://github.com/matthiasn/sqlpp23)** — type-safe, compile-time-checked SQL with parameterized queries (prevents SQL injection by construction). Header-only, works with PostgreSQL, SQLite, MySQL. |
| Redis client | **[redis-plus-plus](https://github.com/sewenew/redis-plus-plus)** (C++ wrapper over hiredis) | Use for `SessionStore` (shared sessions across instances), pub/sub for server push, caching. hiredis is the underlying C client. Example `SessionStore` impl in [server-host.md](server-host.md). |
| Auth provider | Keycloak, Auth0, Pocket ID, oauth2-proxy | Recommended: let the reverse proxy handle auth. mywicked's `auth_gate` is a lightweight in-app check. |

## Deployment patterns

### Embedded device (e.g. toaster, sensor, industrial controller)

```
[Device on local network] → mywicked binary :8080
                           → optional: Caddy/nginx on the device for TLS (self-signed)
                           → SQLite on flash storage
```

- No external dependencies: htmx 2.0.4 is compiled in (`MW_EMBED_HTMX`)
- Small binary: ~337 KiB (MinSizeRel)
- Few threads: the default `options.threads = 16` keeps 4 free for clicks; lower it for
  a single-user panel (e.g. `threads = 6` allows 2 live tabs)
- Short poll timeout: `options.event_poll_timeout = 1s`
- Plain HTTP on a trusted LAN, or Caddy with self-signed cert for TLS — see
  [security guide](security.md#deployment-with-caddy-reverse-proxy) Option B

### Cloud / high-traffic server

```
Internet → Caddy (TLS, rate limit, optional OIDC)
        → mywicked app (localhost:8080, multiple instances behind LB)
        → PostgreSQL (read replicas)
        → Redis (SessionStore, pub/sub for push)
```

- Scale: run N app instances behind a load balancer; use Redis `SessionStore` for shared sessions
- Caddy config examples (OIDC vs self-login): [security guide](security.md#deployment-with-caddy-reverse-proxy)
- For >1000 concurrent connections per instance, swap cpp-httplib for Drogon/Boost.Beast (see [server-host.md](server-host.md#scaling-beyond-the-built-in-server))
- `options.max_event_polls` caps long-poll resource usage

### Hybrid: server + WASM

```
Server renders the page shell + data (htmx).
WASM module (mw.js) handles interactive canvas/WebGL parts in the browser.
Both share the same view code (mw_core).
```

## What mywicked does NOT do (by design)

- **No ORM / database layer** — use **[sqlpp23](https://github.com/matthiasn/sqlpp23)** (type-safe SQL, injection-safe by construction) or your own DB library
- **No Redis client** — use **[redis-plus-plus](https://github.com/sewenew/redis-plus-plus)** (hiredis-based); wire it into `SessionStore` for shared sessions
- **No template engine** — HTML is C++ code (`h::div(...)`)
- **No JS bundler / npm** — client JS is htmx + a small mw.js
- **No built-in auth** — use a proxy-level OIDC or `options.auth_gate`
- **No WebSocket server** — long-polling is used instead; add a WS library if needed
