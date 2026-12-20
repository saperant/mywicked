// toaster.cpp — reference embedded web UI: a toaster's control panel.
//
// Demonstrates mw::kit on a small, fast server binary suitable for an embedded
// device (ESP32, Raspberry Pi, etc.). The whole UI is a single binary serving
// HTML + htmx; no JavaScript framework, no build step on the client.
//
// Build (optimized for size):
//   cmake -S . -B build -DCMAKE_BUILD_TYPE=MinSizeRel
//   cmake --build build --target toaster -j
//
// Run:
//   ./build/toaster [host] [port]     # default 0.0.0.0:8080

#include <mw/app.hpp>
#include <mw/app_kit.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace h = mw::html;
namespace kit = mw::kit;

// ---- Device state ------------------------------------------------------------

// The toaster is one device, shared by every browser that opens its panel. The
// device thread below and the views (on server threads) both use it, under `mtx`.
struct Toaster {
    std::mutex mtx;
    int target_temp = 180;  // °C
    int darkness = 3;       // 1-7
    bool toasting = false;
    int remaining_sec = 0;
    std::vector<std::string> history;  // finished or cancelled toasts
};

Toaster toaster;

// ---- Pages -------------------------------------------------------------------

class ToasterPage : public kit::BasePage {
public:
    std::string brand() const override { return "🍞 ToasterOS"; }
    std::string active_nav() const override { return "/"; }
    std::vector<kit::NavItem> nav_items() const override {
        return {{"/", "Control", "/"}, {"/history", "History", "/history"}};
    }

protected:
    void render_content(mw::Ui& ui) override {
        std::lock_guard lock(toaster.mtx);
        auto& t = toaster;
        ui.heading("Toaster");

        // Status card: the device thread pushes the countdown here every second.
        ui.region("status", [&] {
            ui.card([&] {
                if (t.toasting) {
                    ui.textf("Toasting… {} s left", t.remaining_sec);
                    if (ui.button("Cancel")) {
                        t.toasting = false;
                        t.remaining_sec = 0;
                        t.history.push_back(std::format("Cancelled: {} °C, darkness {}", t.target_temp, t.darkness));
                        kit::toast_show(toast_, "Toasting cancelled");
                    }
                } else {
                    ui.text("Ready. Set the temperature and darkness, then start.");
                }
            });
        });

        // Controls
        ui.region("controls", [&] {
            ui.card([&] {
                ui.heading("Settings", 3);
                ui.input_number("Temperature (°C)", t.target_temp, {.min = 100, .max = 250, .step = 5});
            });
        });

        // Darkness as a radio group
        ui.region("darkness", [&] {
            auto dark = std::to_string(t.darkness);
            ui.card([&] {
                ui.heading("Darkness", 3);
                ui.radio_group("Darkness", dark,
                               {{"1", "1"}, {"2", "2"}, {"3", "3"}, {"4", "4"}, {"5", "5"}, {"6", "6"}, {"7", "7"}});
                t.darkness = std::stoi(dark);
            });
        });

        // Start button
        ui.region("start", [&] {
            if (!t.toasting) {
                if (ui.button("▶ Start toasting", {.cls = "mw-primary"})) {
                    t.toasting = true;
                    t.remaining_sec = 30 + t.darkness * 15;
                    kit::toast_show(toast_, std::format("Started: {} °C, darkness {}", t.target_temp, t.darkness),
                                    "success");
                }
            }
        });

        kit::toast(ui, toast_);
    }

    void render_footer(mw::Ui& ui) override {
        ui.text("ToasterOS v1.0 · mywicked embedded demo");
    }

private:
    kit::ToastState toast_;
};

class HistoryPage : public kit::BasePage {
public:
    std::string brand() const override { return "🍞 ToasterOS"; }
    std::string active_nav() const override { return "/history"; }
    std::vector<kit::NavItem> nav_items() const override {
        return {{"/", "Control", "/"}, {"/history", "History", "/history"}};
    }

protected:
    void render_content(mw::Ui& ui) override {
        ui.heading("Toasting history");
        std::vector<std::string> history;
        {
            std::lock_guard lock(toaster.mtx);
            history = toaster.history;
        }
        ui.region("history", [&] {
            if (history.empty()) {
                ui.text("No toasts yet.");
                return;
            }
            kit::data_table(ui, sort_, {{"Entry"}}, [&](auto add_row, const kit::SortState& s) {
                auto sorted = history;
                if (s.column == 0) {
                    std::sort(sorted.begin(), sorted.end());
                    if (!s.ascending) std::reverse(sorted.begin(), sorted.end());
                }
                for (const auto& entry : sorted) add_row({h::td(entry)});
            });
        });
    }

private:
    kit::SortState sort_;
};

// ---- Device thread (server push) -----------------------------------------------

// Runs the countdown once a second, like firmware would, and pushes each change to
// every open panel with Application::invalidate().
struct DeviceThread {
    std::thread thread;
    std::atomic<bool> running{false};

    void start(mw::Application& app) {
        running = true;
        thread = std::thread([this, &app] {
            while (running) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                bool changed = false, finished = false;
                {
                    std::lock_guard lock(toaster.mtx);
                    if (toaster.toasting) {
                        changed = true;
                        if (--toaster.remaining_sec <= 0) {
                            toaster.toasting = false;
                            toaster.remaining_sec = 0;
                            toaster.history.push_back(
                                std::format("Done: {} °C, darkness {}", toaster.target_temp, toaster.darkness));
                            finished = true;
                        }
                    }
                }
                if (finished) app.invalidate();       // control panel and history
                else if (changed) app.invalidate("/");  // just the countdown
            }
        });
    }
    void stop() {
        running = false;
        if (thread.joinable()) thread.join();
    }
};

int main(int argc, char** argv) {
    mw::Application app;
    app.add_css(kit::css());
    app.add_css(".mw-primary{background:var(--mw-accent);color:#fff;border-color:var(--mw-accent)}"
                ".mw-card{max-width:24rem}");

    app.mount<ToasterPage>("/");
    app.mount<HistoryPage>("/history");

    // API route for health check (embedded monitoring)
    app.route("GET", R"(/api/status)", [](const mw::HttpRequest&, mw::HttpResponse& res) {
        res.content_type = "application/json";
        res.body = R"({"status":"ok"})";
    });

    std::string host = argc > 1 ? argv[1] : "0.0.0.0";
    int port = argc > 2 ? std::stoi(argv[2]) : 8080;
    DeviceThread device;
    device.start(app);
    app.listen(host, port);
    device.stop();
}
