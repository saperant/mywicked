// Tests for the WebAssembly canvas view runtime (mw/canvas_view.hpp), run under node.
#include <mw/canvas_view.hpp>

#include <iostream>
#include <string>
#include <vector>

extern "C" {
int mw_canvas_create(const char* view, const char* canvas_id);
int mw_canvas_params(int handle, const char* query);
int mw_canvas_frame(int handle, double t, double dt);
void mw_canvas_destroy(int handle);
}

static int failures = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK(" #cond ") failed\n"; \
            ++failures;                                                                \
        }                                                                              \
    } while (0)

static std::vector<std::string> calls;

struct Probe : mw::wasm::CanvasView {
    void start(const std::string& id) override { calls.push_back("start " + id); }
    void params(const mw::wasm::CanvasParams& p) override { calls.push_back("params " + p.get("x")); }
    void frame(double, double) override {
        calls.push_back("frame");
        if (fail) throw std::runtime_error("boom");
    }
    ~Probe() override { calls.push_back("destroy"); }
    bool fail = false;
};
MW_CANVAS_VIEW("probe", Probe);

struct Other : mw::wasm::CanvasView {};
MW_CANVAS_VIEW("other", Other);

int main() {
    using mw::wasm::CanvasParams;
    auto p = CanvasParams::parse("speed=0.5&color=%23e8743b&label=a%20b%26c&plus=a+b&on=1&bad=1x&empty=&flag");
    CHECK(p.number("speed") == 0.5);
    CHECK(p.get("label") == "a b&c");
    CHECK(p.get("plus") == "a b");
    CHECK(p.flag("on") && !p.flag("missing") && p.flag("missing", true));
    CHECK(p.number("bad", 7) == 7 && p.number("missing", 3) == 3 && p.number("empty", 4) == 4);
    CHECK(p.has("flag") && p.get("flag").empty());
    auto c = p.color("color");
    CHECK(c.r > 0.9f && c.r < 0.92f && c.b > 0.22f && c.b < 0.24f);
    auto short_hex = CanvasParams::parse("c=%23fff").color("c", {0, 0, 0});
    CHECK(short_hex.r == 1 && short_hex.g == 1 && short_hex.b == 1);
    CHECK(CanvasParams::parse("c=red").color("c", {0, 0.5f, 0}).g == 0.5f);
    CHECK(CanvasParams::parse("a=1") == CanvasParams::parse("a=1&"));

    // The first registered view is the default.
    int h = mw_canvas_create("", "c1");
    CHECK(h > 0);
    CHECK(mw_canvas_params(h, "x=42") == 0);
    CHECK(mw_canvas_frame(h, 0, 0) == 0);
    mw_canvas_destroy(h);
    CHECK((calls == std::vector<std::string>{"start c1", "params 42", "frame", "destroy"}));

    CHECK(mw_canvas_create("missing", "c2") == 0);
    CHECK(mw_canvas_frame(12345, 0, 0) == -1);
    int o = mw_canvas_create("other", "c3");
    CHECK(o > 0 && o != h);
    mw_canvas_destroy(o);

    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all canvas view tests passed\n";
}
