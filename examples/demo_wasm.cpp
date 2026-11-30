// WebAssembly demo: the shared pages, a clock that updates itself through
// Page::invalidate(), and a physics simulation drawn on a <canvas> entirely
// on the device. Mounted into web/index.html by web/mw.js.
#include <mw/wasm.hpp>

#include <emscripten.h>
#include <emscripten/eventloop.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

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

// Balls under gravity, simulated and drawn in WebAssembly. The <canvas>
// element comes from Ui::canvas(); per-frame drawing goes straight to the
// 2D context via mw::wasm::canvas2d() — no HTML round-trips.
class PhysicsPage : public mw::Page {
public:
    ~PhysicsPage() override { emscripten_clear_interval(timer_); }

    void on_init() override {
        reset();
        timer_ = emscripten_set_interval([](void* self) { static_cast<PhysicsPage*>(self)->tick(); }, 16, this);
        // A region swap replaces the <canvas> element (pixels are not HTML):
        // redraw when web/mw.js reports the new element.
        mw::wasm::on_canvas_attached([this](const std::string& id) {
            if (id == canvas_id_) draw();
        });
    }

    void render(mw::Ui& ui) override {
        ui.heading("Physics");
        ui.region("hud", [&] { ui.textf("{} balls · {:.0f} fps", balls_.size(), fps_); });
        canvas_id_ = ui.canvas("sim", kW, kH, {.cls = "mw-canvas", .fallback = "This demo needs <canvas>."});
        ui.row([&] {
            if (ui.button(running_ ? "Pause###toggle" : "Resume###toggle")) running_ = !running_;
            if (ui.button("Add 5")) add_balls(5);
            if (ui.button("Reset")) reset();
        });
    }

private:
    struct Ball {
        double x, y, vx, vy, r;
    };

    static constexpr int kW = 480, kH = 320;
    static constexpr double kGravity = 900, kRestitution = 0.82;

    void tick() {
        double now = emscripten_get_now();
        double dt = std::clamp((now - last_) / 1000.0, 0.0, 0.05);
        last_ = now;
        if (dt > 0) fps_ = fps_ * 0.9 + (1.0 / dt) * 0.1;
        if (running_) step(dt);
        draw();
        hud_ += dt;
        if (hud_ > 0.25) {  // the text HUD only needs a few updates per second
            hud_ = 0;
            invalidate();
        }
    }

    void step(double dt) {
        for (auto& b : balls_) {
            b.vy += kGravity * dt;
            b.x += b.vx * dt;
            b.y += b.vy * dt;
            if (b.x < b.r) { b.x = b.r; b.vx = std::abs(b.vx) * kRestitution; }
            if (b.x > kW - b.r) { b.x = kW - b.r; b.vx = -std::abs(b.vx) * kRestitution; }
            if (b.y < b.r) { b.y = b.r; b.vy = std::abs(b.vy) * kRestitution; }
            if (b.y > kH - b.r) {
                b.y = kH - b.r;
                b.vy = -std::abs(b.vy) * kRestitution;
                if (b.vy < 30) b.vy = 0;  // settled
            }
        }
        for (std::size_t i = 0; i < balls_.size(); ++i)
            for (std::size_t j = i + 1; j < balls_.size(); ++j) collide(balls_[i], balls_[j]);
    }

    static void collide(Ball& a, Ball& b) {
        double dx = b.x - a.x, dy = b.y - a.y;
        double min = a.r + b.r, d2 = dx * dx + dy * dy;
        if (d2 >= min * min || d2 == 0) return;
        double d = std::sqrt(d2), nx = dx / d, ny = dy / d;
        double overlap = min - d;
        a.x -= nx * overlap / 2;
        a.y -= ny * overlap / 2;
        b.x += nx * overlap / 2;
        b.y += ny * overlap / 2;
        double p = a.vx * nx + a.vy * ny - b.vx * nx - b.vy * ny;  // equal masses
        a.vx -= p * nx;
        a.vy -= p * ny;
        b.vx += p * nx;
        b.vy += p * ny;
    }

    void draw() {
        if (canvas_id_.empty()) return;
        auto c = mw::wasm::canvas2d(canvas_id_);
        c.fill_style("#1b1916");
        c.fill_rect(0, 0, kW, kH);
        c.fill_style("#ece6dd");
        for (const auto& b : balls_) {
            c.begin_path();
            c.arc(b.x, b.y, b.r, 0, 6.2832);
            c.fill();
        }
    }

    void add_balls(int n) {
        static std::mt19937 rng{42};
        std::uniform_real_distribution<double> x(60, kW - 60), v(-120, 120), r(6, 16);
        for (int i = 0; i < n && balls_.size() < 40; ++i) {
            double rad = r(rng);
            balls_.push_back({x(rng), 20 + rad, v(rng), std::abs(v(rng)), rad});
        }
    }

    void reset() {
        balls_.clear();
        add_balls(8);
    }

    std::vector<Ball> balls_;
    std::string canvas_id_;
    bool running_ = true;
    double fps_ = 0, last_ = 0, hud_ = 0;
    long timer_ = 0;
};

int main() {
    auto& host = mw::wasm::host();
    host.mount<demo::Counter>("counter", demo::counter_view, "Counter");
    host.mount<demo::TodoPage>("todo");
    host.mount<ClockPage>("clock");
    host.mount<PhysicsPage>("physics");
}
