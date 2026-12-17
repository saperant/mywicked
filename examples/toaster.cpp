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
#include <chrono>
#include <cmath>
#include <thread>

namespace h = mw::html;
namespace kit = mw::kit;

// ---- Domain model ------------------------------------------------------------

struct ToasterState {
    int target_temp = 180;       // °C
    int darkness = 3;            // 1-7
    bool toasting = false;
    int remaining_sec = 0;
    std::string last_toast;      // info message
};

// ---- Pages -------------------------------------------------------------------

class ToasterPage : public kit::BasePage {
public:
    std::string brand() const override { return "🍞 ToasterOS"; }
    std::string active_nav() const override { return "/"; }
    std::vector<kit::NavItem> nav_items() const override {
        return {{"/", "Ohjaus", "/"}, {"/history", "Historia", "/history"}};
    }

protected:
    void render_content(mw::Ui& ui) override {
        auto& s = session().get<ToasterState>();
        ui.heading("Leivänpaahdin");

        // Status card
        ui.region("status", [&] {
            ui.card([&] {
                if (s.toasting) {
                    ui.textf("Paahdetaan… {} s jäljellä", s.remaining_sec);
                    if (ui.button("Keskeytä")) {
                        s.toasting = false;
                        s.remaining_sec = 0;
                    }
                } else {
                    ui.text("Valmis. Aseta lämpötila ja tummuus, niin paahda.");
                }
            });
        });

        // Controls
        ui.region("controls", [&] {
            ui.card([&] {
                ui.heading("Asetukset", 3);
                ui.input_number("Lämpötila (°C)", s.target_temp, {.min = 100, .max = 250, .step = 5});
            });
        });

        // Darkness as radio group for better UX
        ui.region("darkness", [&] {
            static std::string dark_str;
            if (dark_str.empty()) dark_str = std::to_string(s.darkness);
            ui.card([&] {
                ui.heading("Tummuus", 3);
                ui.radio_group("Tummuus", dark_str,
                    {{"1", "1"}, {"2", "2"}, {"3", "3"}, {"4", "4"},
                     {"5", "5"}, {"6", "6"}, {"7", "7"}});
                s.darkness = std::stoi(dark_str);
            });
        });

        // Start button
        ui.region("start", [&] {
            if (!s.toasting) {
                if (ui.button("▶ Käynnistä paahto", {.cls = "mw-primary"})) {
                    s.toasting = true;
                    s.remaining_sec = 30 + s.darkness * 15;
                    s.last_toast = std::format("Paahto käynnistetty: {}°C, tummuus {}",
                                               s.target_temp, s.darkness);
                }
            }
        });

        // Toast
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
        return {{"/", "Ohjaus", "/"}, {"/history", "Historia", "/history"}};
    }

protected:
    void render_content(mw::Ui& ui) override {
        ui.heading("Paahtohistoria");
        auto& history = session().get<std::vector<std::string>>();
        if (history.empty()) {
            ui.text("Ei vielä paahtoja.");
            return;
        }
        static kit::SortState sort;
        kit::data_table(ui, sort, {{"Merkintä"}}, [&](auto add_row, const kit::SortState& s) {
            auto sorted = history;
            if (s.column == 0) {
                std::sort(sorted.begin(), sorted.end());
                if (!s.ascending) std::reverse(sorted.begin(), sorted.end());
            }
            for (const auto& entry : sorted) {
                add_row({h::td(entry)});
            }
        });
    }
};

// ---- Background ticker (server push demo) -----------------------------------

// A background thread that counts down the toaster and pushes updates.
struct Ticker {
    std::thread thread;
    std::atomic<bool> running{false};
    mw::Application* app = nullptr;

    void start(mw::Application& a) {
        app = &a;
        running = true;
        thread = std::thread([this] {
            while (running) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                // In a real app, we'd invalidate the specific page here.
                // For the demo, the countdown is driven by the page itself.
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
    app.listen(host, port);
}
