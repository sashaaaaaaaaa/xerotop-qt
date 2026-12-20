// Native metric samplers. Everything reads /proc, /sys or a system API
// directly (ALSA for volume, statvfs for disk usage) — no polling subprocesses.
// Ported from src/metrics.rs; behaviour (parsing, smoothing, fallbacks) matches.

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace xerotop::metrics {

/// GKrellM-compatible exponential moving average for krell positions.
/// Mirrors `exp_MA()` in gkrellm's src/krell.c: weight = 2/(period+1), with
/// instant settle at zero/full scale and a fast liftoff from zero.
class KrellSmoother {
public:
    explicit KrellSmoother(int period = 3);

    /// Feed a reading (clamped to [0, fullScale]) and return the smoothed value.
    double update(double reading, double fullScale = 100.0);
    void setPeriod(int period);
    void reset();

    int period() const { return m_period; }
    double value() const { return m_ema; }

private:
    int m_period;
    double m_ema = 0.0;
    double m_lastReading = 0.0;
};

/// Per-core CPU busy %, from the `cpuN` lines of /proc/stat.
class CpuCores {
public:
    CpuCores();

    /// Busy % per core since the previous call.
    std::vector<double> sample();

private:
    std::vector<std::pair<std::uint64_t, std::uint64_t>> m_prev; // idle, total

    static std::vector<std::pair<std::uint64_t, std::uint64_t>> raw();
};

struct CpuBreakdown {
    double user = 0.0;
    double sys = 0.0;
    double nice = 0.0;
    double total = 0.0; // busy percent (matches CpuCores aggregate definition)
};

/// Raw jiffies from one `cpu`/`cpuN` line of /proc/stat.
struct CpuTicks {
    std::uint64_t user = 0;
    std::uint64_t nice = 0;
    std::uint64_t system = 0;
    std::uint64_t idleAll = 0; // idle + iowait
    std::uint64_t total = 0;
};

/// Parse a single /proc/stat CPU line. Other lines produce an empty optional.
std::optional<CpuTicks> parseCpuTicks(const std::string &line);

/// Select the aggregate `cpu` line when `core` is negative, otherwise the
/// `core`-th `cpuN` line in /proc/stat order (the same mapping CpuCores uses).
CpuTicks cpuTicksFromStat(const std::string &text, int core);

/// Split two tick snapshots into GKrellM-style user/sys/nice percentages.
CpuBreakdown cpuBreakdown(const CpuTicks &previous, const CpuTicks &current);

/// CPU busy split (user/sys/nice) for the aggregate line or one core.
/// Created only when cpu_stack is enabled.
class CpuTimes {
public:
    explicit CpuTimes(int core = -1);

    /// Percent of total CPU time per class since the previous call.
    CpuBreakdown sample();

private:
    int m_core = -1;
    CpuTicks m_prev;
};

struct KeyboardLed {
    std::string label;
    bool on = false;
};

/// Caps/num/scroll lock LEDs present on the system.
std::vector<KeyboardLed> keyboardLeds();

/// System uptime in seconds.
std::optional<double> uptimeSeconds();

struct LoadAverage {
    double one = 0.0;
    double five = 0.0;
    double fifteen = 0.0;
};

std::optional<LoadAverage> loadAverage();

struct MemoryDetail {
    double usedPercent = 0.0;
    double cachePercent = 0.0;
};

/// Memory breakdown from /proc/meminfo; "used" is (MemTotal - MemAvailable).
MemoryDetail memoryDetail();

struct BatteryStatus {
    double percent = 0.0;
    std::string status;
};

std::optional<BatteryStatus> battery();

std::optional<double> brightnessPercent();

struct VolumeStatus {
    double percent = 0.0;
    bool muted = false;
};

std::optional<VolumeStatus> volume();
void addVolume(double deltaPercent);
void toggleMute();

/// Adjust backlight by `deltaPercent` through brightnessctl (the /sys node is
/// root-owned; brightnessctl handles permissions via logind/udev).
void addBrightness(double deltaPercent);

struct GpuStatus {
    double busyPercent = 0.0;
    double usedGb = 0.0;
    double totalGb = 0.0;
};

std::optional<GpuStatus> gpu();

struct DiskUsage {
    double percent = 0.0;
    double usedGb = 0.0;
    double totalGb = 0.0;
};

std::optional<DiskUsage> diskUsage();

/// Network throughput in KB/s for the default-route interface, falling back to
/// all non-loopback interfaces when no default route is visible.
class Net {
public:
    Net();

    /// (down, up) KB/s since the previous call.
    std::pair<double, double> sample();

private:
    std::pair<std::uint64_t, std::uint64_t> m_prev;
    std::chrono::steady_clock::time_point m_at;

    static std::optional<std::string> defaultInterface();
    static std::pair<std::uint64_t, std::uint64_t> raw();
};

/// Disk throughput in KB/s, preferring physical whole-disk devices so
/// dm-crypt/LVM/loop/zram do not double-count the underlying IO.
class Disk {
public:
    Disk();

    /// (read, write) KB/s since the previous call.
    std::pair<double, double> sample();

private:
    std::pair<std::uint64_t, std::uint64_t> m_prev;
    std::chrono::steady_clock::time_point m_at;

    static std::pair<std::uint64_t, std::uint64_t> raw();
};

/// Top processes by instantaneous CPU %, from per-PID /proc deltas (no `ps`).
class Top {
public:
    Top();

    /// Up to `count` (command, cpu %) pairs, busiest first. 100% = one core.
    std::vector<std::pair<std::string, double>> sample(std::size_t count);

private:
    std::unordered_map<int, std::uint64_t> m_prev; // pid -> utime+stime ticks
    std::unordered_map<int, double> m_ema;         // pid -> smoothed cpu %
    std::uint64_t m_prevTotal = 0;
    double m_ncpu = 1.0;
};

/// Format a KB/s rate: integer up to 9999, then 9.9M / 999M / 9.9G / 999G.
std::string formatKbps(double kbPerSecond, bool humanReadable);

/// Disk throughput formatting (bytes scale: B / K / M).
std::string formatRate(double kbPerSecond);

} // namespace xerotop::metrics
