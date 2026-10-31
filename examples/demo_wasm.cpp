// WebAssembly demo: the shared pages, plus a clock that updates itself
// through Page::invalidate(). Mounted into web/index.html by web/mw.js.
#include <mw/wasm.hpp>

#include <emscripten/eventloop.h>

#include "demo_pages.hpp"

// State that changes outside of events: a timer bumps it and asks for a re-render.
class ClockPage : public mw::Page {
public:
    ~ClockPage() override { emscripten_clear_interval(timer_); }

    void on_init() override {
        timer_ = emscripten_set_interval([](void* self) { static_cast<ClockPage*>(self)->tick(); }, 1000, this);
    }

    void render(mw::Ui& ui) override {
        ui.heading("Stopwatch");
        ui.region("time", [&] { ui.textf("{:02}:{:02}", seconds_ / 60, seconds_ % 60); });
        ui.row([&] {
            // "###toggle" keeps the widget id stable while its label changes.
            if (ui.button(running_ ? "Pause###toggle" : "Resume###toggle")) running_ = !running_;
            if (ui.button("Reset")) seconds_ = 0;
        });
    }

private:
    void tick() {
        if (!running_) return;
        ++seconds_;
        invalidate();
    }

    int seconds_ = 0;
    bool running_ = true;
    long timer_ = 0;
};

int main() {
    auto& host = mw::wasm::host();
    host.mount<demo::Counter>("counter", demo::counter_view, "Counter");
    host.mount<demo::TodoPage>("todo");
    host.mount<ClockPage>("clock");
}
