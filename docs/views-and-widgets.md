# Views and widgets

A view is a function re-run on every event. Widgets append HTML to the tree and
*return* what happened to them:

```cpp
void todo_view(mw::Ui& ui, Todo& t) {
    ui.region("items", [&] {
        if (ui.button("Delete")) remove = true;   // true in the Dispatch pass
    });
}
```

## The event cycle

1. Every widget posts to `<event_url><widget-id>` along with every input value in
   its root.
2. The view runs twice:
   - **Dispatch**: applies input values; the widget that fired returns `true`;
     its HTML is thrown away.
   - **Render**: draws the new state. No IMGUI one-frame lag.
3. `RegionTracker` hashes each region's own content (nested regions stubbed out) and
   returns only changed regions as `hx-swap-oob` fragments. A region is also re-sent
   when one of its inputs no longer matches what the browser shows (e.g. a field
   cleared after submit).

Hosts only move events in and HTML out.

## IDs

As in Dear ImGui: the label hashed with the enclosing `push_id()` / `region()` scopes.

- `"Edit##3"` shows "Edit" and hashes the whole label; `"Edit###x"` hashes only "x"
  (useful when the label changes, e.g. "Pause###toggle").
- Duplicate IDs in one scope throw. Use `push_id(item.id)` in loops; never loop indices.
- `region(name, body, {.scope = false})` opens no scope, so widgets keep their ids when
  regions are added or moved around them (for views generated from data whose shape
  changes).

```cpp
for (auto& item : items) {
    auto scope = ui.push_id(item.id);
    if (ui.button("Delete")) to_remove.push_back(item.id);
}
```

## Regions

```cpp
ui.region("name", [&] { /* ... */ });                          // div, opens an ID scope
ui.region("name", body, {.tag = "section", .cls = "card"});    // custom tag/class
ui.region("name", body, {.scope = false});                     // no ID scope
```

Regions are the unit of partial update: only changed regions are re-sent.

## Widget reference

All widgets take a label; `##`/`###` control the id (see above).

| Widget | Signature | Returns |
|---|---|---|
| Text | `ui.text(s)`, `ui.textf("Count: {}", n)` | — |
| Heading | `ui.heading("Title", level = 2)` | — |
| Button | `ui.button("+", {.cls = "primary", .disabled = false, .confirm = "Sure?"})` | `true` when clicked (Dispatch) |
| Checkbox | `ui.checkbox("Done", done)` | `true` when the value changed |
| Text input | `ui.input_text("Name", name, {.placeholder = "…", .submit_on_enter = true, .trigger = "input changed delay:300ms", .type = "text"})` | `true` when the value changed (or when submitted, with `submit_on_enter`) |
| Number | `ui.input_number("N", n, {.min = 0, .max = 10, .step = 1, .post_on_change = false})` | `true` when changed; clamped, unparsable input ignored |
| Select | `ui.select("Pick", v, {{"a", "A"}, {"b", "B"}}, {.post_on_change = true})` | `true` when changed; unknown values ignored |
| Radio group | `ui.radio_group("Pick", v, {{"a", "A"}, {"b", "B"}}, {.post_on_change = true})` | `true` when changed; unknown values ignored |
| Textarea | `ui.textarea("Notes", s, {.rows = 4, .trigger = "…"})` | `true` when changed |
| Table | `ui.table({"Name", "Age"}, [&](auto add_row) { add_row({h::td("Alice"), h::td("30")}); })` | — |
| Link | `ui.link("Home", "/home")` | — (navigation, not an event) |
| Canvas | `ui.canvas("sim", 480, 320, {.context = "2d", .cls = "…", .fallback = "…"})` | the canvas' DOM id (draw on it in WASM — [wasm-host.md](wasm-host.md)) |

Inputs without a trigger simply travel with the next event on the page
(`ui.value(name)` reads what an event carried, for `hx-vals` too).

### Any element as a button

```cpp
namespace h = mw::html;
auto row = h::el("tr", h::td("a row"));
if (ui.action("row-7", row)) { /* clicked */ }
ui.add(std::move(row));
```

`ui.action(key, node)` gives the element an id and an `hx-post`, and returns `true`
in the Dispatch pass when it fired.

### Layout helpers

```cpp
ui.row([&] { ui.button("-"); ui.button("+"); });      // flex row
ui.column([&] { /* ... */ });                          // flex column
ui.card([&] { /* ... */ });                            // section.mw-card
ui.el("div", {h::cls("x")}, [&] { /* custom element */ });
ui.add(h::div(h::cls("raw"), "layer 0 markup"));       // see html-layer.md
```

## Gotchas

- Short-circuiting skips widgets: write `ui.button("Add") || submitted`, not
  `submitted || ui.button("Add")`.
- Don't erase from a container while iterating it in the view; record and erase after
  the loop.
- Side effects belong in the dispatch pass (inside `if (ui.button(...))`), which is
  where events fire.
- `ui.state<T>("key")` is scoped per region: the same key in two regions is two
  independent values. Use page/session state for cross-region sharing.
- Regions render top-to-bottom. A widget in region B sees the *previous* render's
  value for state changed in region A during the same dispatch pass.
- Widget labels are IDs: identical labels in the same scope collide. Use
  `Label##key` (shows "Label", hashes whole label) or `Label###key` (hashes only "key").
- `ui.value("name")` collects only inputs inside the same root element.
