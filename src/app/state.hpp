#pragma once
// What the media threads report and what the API reads (SPECIFICATION §8). One mutex, small copies.
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>

namespace frc {

// The one input route (§5): set by IS-05, saved in routes.json.
struct Route {
    bool enable = false;
    std::string domainId, flowId, senderId;
    bool operator==(const Route&) const = default;
};

std::string routeJson(const Route& route);
std::optional<Route> parseRoutes(const std::string& body);   // {"routes":[{...}]}
std::optional<Route> loadRoute(const std::string& stateDir);
bool saveRoute(const std::string& stateDir, const Route& route);
// senders.json (§6): the sender's IS-05 master_enable; on when there is no file.
bool loadSenderEnabled(const std::string& stateDir);
bool saveSenderEnabled(const std::string& stateDir, bool enabled);

struct InputView {
    // not_routed, waiting, running, holding, no_signal, format_mismatch
    std::string state = "not_routed";
    std::string reason;
    Route route;
    std::string label, format;
    std::uint64_t grains = 0, resyncs = 0;
    double latencyMs = 0;   // now − origin time of the newest grain
};

struct ConverterView {
    std::string mode = "motion";            // configured
    std::string modeEffective = "motion";   // what runs (blend without a GPU)
    std::string reason;                     // why the two differ
    std::string gpu;                        // device name, empty without one
    int delayMs = 0;
    std::string deinterlace;                // interlaced input: motion_adaptive (GPU) or line_average (CPU); else empty
    std::string conversion;                 // "1080i59.94 → 1080p50" once an input is open
    double lastMs = 0, avgMs = 0, maxMs = 0;   // per output picture, wall time
    std::uint64_t interpolated = 0, copied = 0, fallbackLate = 0, pairsMissing = 0, deinterlaced = 0;
};

struct OutputView {
    std::string domainId, flowId;
    std::string format;   // "1080p50"
    bool enabled = true;    // false: IS-05 has switched the sender off, no flow on purpose
    bool writing = false;
    std::uint64_t frames = 0, late = 0, repeated = 0;
};

struct NmosView {
    bool enabled = false;
    bool registered = true;   // now; true without a registry
    bool registeredOnce = true;   // at least once since the start (/readyz)
    std::string registry;     // host:port, empty without one
    std::string nodeId;
    std::uint64_t activations = 0;
};

class AppState {
public:
    void setInput(const InputView& v) { std::lock_guard l{mu_}; input_ = v; }
    InputView input() const { std::lock_guard l{mu_}; return input_; }
    void setConverter(const ConverterView& v) { std::lock_guard l{mu_}; conv_ = v; }
    ConverterView converter() const { std::lock_guard l{mu_}; return conv_; }
    void setOutput(const OutputView& v) { std::lock_guard l{mu_}; output_ = v; }
    OutputView output() const { std::lock_guard l{mu_}; return output_; }
    void setNmos(const NmosView& v) { std::lock_guard l{mu_}; nmos_ = v; }
    NmosView nmos() const { std::lock_guard l{mu_}; return nmos_; }
    void setRoute(const Route& r) { std::lock_guard l{mu_}; route_ = r; }
    Route route() const { std::lock_guard l{mu_}; return route_; }
    // What IS-05 (or the restored senders.json) wants; the writer thread follows it.
    void setSenderEnabled(bool on) { std::lock_guard l{mu_}; senderEnabled_ = on; }
    bool senderEnabled() const { std::lock_guard l{mu_}; return senderEnabled_; }
    // Heartbeats for /livez (steady clock).
    using Clock = std::chrono::steady_clock;
    void beatConverter(Clock::time_point at = Clock::now()) { std::lock_guard l{mu_}; convBeat_ = at; }
    void beatWriter(Clock::time_point at = Clock::now()) { std::lock_guard l{mu_}; writerBeat_ = at; }
    void setStopping() { std::lock_guard l{mu_}; stopping_ = true; }   // the threads end on purpose
    bool stopping() const { std::lock_guard l{mu_}; return stopping_; }
    Clock::time_point converterBeat() const { std::lock_guard l{mu_}; return convBeat_; }
    Clock::time_point writerBeat() const { std::lock_guard l{mu_}; return writerBeat_; }

private:
    mutable std::mutex mu_;
    InputView input_;
    ConverterView conv_;
    OutputView output_;
    NmosView nmos_;
    Route route_;
    bool senderEnabled_ = true, stopping_ = false;
    Clock::time_point convBeat_{}, writerBeat_{};
};

}  // namespace frc
