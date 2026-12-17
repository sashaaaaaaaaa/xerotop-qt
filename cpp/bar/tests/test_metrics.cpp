// Metric sampler smoke tests. These read real /proc and /sys, so they assert
// plausible ranges and formatting rather than fixed values. They must pass on a
// machine without a battery, backlight or GPU as well as one with them.

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

#include "metrics/metrics.h"

namespace {

int failures = 0;

void check(bool condition, const std::string &what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

bool near(const std::string &actual, const char *expected) {
    return actual == expected;
}

} // namespace

int main() {
    using namespace xerotop::metrics;

    // GKrellM-style krell smoothing: raw at period <= 1, instant at the
    // extremes, and a proportional step toward a changed reading otherwise.
    {
        KrellSmoother raw(1);
        check(raw.update(25.0) == 25.0, "ema period 1 is raw");
        check(raw.update(75.0) == 75.0, "ema period 1 tracks each reading");
    }
    {
        KrellSmoother ema(3);
        check(ema.update(0.0) == 0.0, "ema settles at zero");
        check(ema.update(100.0) == 100.0, "ema lifts off instantly from zero");
        check(ema.update(100.0) == 100.0, "ema settles at full scale");
        ema.reset();
        check(ema.update(50.0) == 50.0, "ema reset lifts off at the reading");
        check(std::abs(ema.update(50.0) - 50.0) < 1e-9, "ema holds a steady reading");
        const double moved = ema.update(100.0);
        check(moved > 50.0 && moved < 100.0, "ema moves gradually toward a change");
        check(ema.update(200.0) <= 100.0, "ema clamps readings to full scale");
        ema.setPeriod(1);
        check(ema.update(10.0) == 10.0, "ema period change resets to raw mode");
    }

    // Rate formatting boundaries.
    check(near(formatKbps(0.0, false), "0"), "fmt_kbps raw zero");
    check(near(formatKbps(9999.4, false), "9999"), "fmt_kbps raw integer");
    check(near(formatKbps(9999.5, true), "9.8M"), "fmt_kbps human edge");
    check(near(formatKbps(10240.0, true), "10M"), "fmt_kbps whole megabytes");
    check(near(formatKbps(1024.0 * 1024.0 * 10.0, true), "10G"), "fmt_kbps gigabytes");
    check(near(formatKbps(500.0, true), "500"), "fmt_kbps human below threshold");

    check(near(formatRate(0.0), "0"), "fmt_rate zero");
    check(near(formatRate(1.0), "1.0K"), "fmt_rate kibibytes");
    check(near(formatRate(20.0), "20K"), "fmt_rate whole kibibytes");
    check(near(formatRate(1024.0), "1.0M"), "fmt_rate mebibytes");

    // CPU: one entry per online core, each a valid percentage.
    CpuCores cores;
    const std::vector<double> busy = cores.sample();
    check(!busy.empty(), "cpu sample has at least one core");
    for (double value : busy)
        check(value >= 0.0 && value <= 100.0, "cpu sample is within 0..100");

    // Aggregate CPU split (lazy/optional sampler used only by cpu_stack).
    CpuTimes times;
    const CpuBreakdown bd = times.sample();
    check(std::isfinite(bd.user) && bd.user >= 0.0 && bd.user <= 100.0, "cpu times user in range");
    check(std::isfinite(bd.sys) && bd.sys >= 0.0 && bd.sys <= 100.0, "cpu times sys in range");
    check(std::isfinite(bd.nice) && bd.nice >= 0.0 && bd.nice <= 100.0, "cpu times nice in range");
    check(std::isfinite(bd.total) && bd.total >= 0.0 && bd.total <= 100.0, "cpu times total in range");
    check(bd.total <= bd.user + bd.sys + bd.nice + 0.001, "cpu times total consistent");

    // Memory and load are always available on Linux.
    const MemoryDetail memory = memoryDetail();
    check(memory.usedPercent >= 0.0 && memory.usedPercent <= 100.0, "mem used within 0..100");
    check(memory.cachePercent >= 0.0 && memory.cachePercent <= 100.0, "mem cache within 0..100");

    const auto load = loadAverage();
    check(load.has_value(), "load average is readable");
    if (load)
        check(load->one >= 0.0 && load->five >= 0.0 && load->fifteen >= 0.0,
              "load averages are non-negative");

    const auto uptime = uptimeSeconds();
    check(uptime.has_value() && *uptime > 0.0, "uptime is positive");

    // Throughput samplers return finite, non-negative rates.
    Net net;
    net.sample(); // prime the delta
    const auto [down, up] = net.sample();
    check(std::isfinite(down) && down >= 0.0, "net down is finite and non-negative");
    check(std::isfinite(up) && up >= 0.0, "net up is finite and non-negative");

    Disk disk;
    disk.sample(); // prime the delta
    const auto [read, write] = disk.sample();
    check(std::isfinite(read) && read >= 0.0, "disk read is finite and non-negative");
    check(std::isfinite(write) && write >= 0.0, "disk write is finite and non-negative");

    // Optional hardware: assert plausibility only when present.
    if (const auto usage = diskUsage()) {
        check(usage->percent >= 0.0 && usage->percent <= 100.0, "disk usage within 0..100");
        check(usage->totalGb > 0.0, "disk capacity is positive");
    }
    if (const auto gpuStatus = gpu()) {
        check(gpuStatus->busyPercent >= 0.0 && gpuStatus->busyPercent <= 100.0,
              "gpu busy within 0..100");
        check(gpuStatus->totalGb >= gpuStatus->usedGb, "gpu used does not exceed total");
    }
    if (const auto batteryStatus = battery())
        check(batteryStatus->percent >= 0.0 && batteryStatus->percent <= 100.0,
              "battery percent within 0..100");
    if (const auto brightness = brightnessPercent())
        check(*brightness >= 0.0 && *brightness <= 100.0, "brightness within 0..100");
    if (const auto volumeStatus = volume())
        check(volumeStatus->percent >= 0.0 && volumeStatus->percent <= 100.0,
              "volume within 0..100");

    // Keyboard LEDs use the short labels the panel renders.
    for (const KeyboardLed &led : keyboardLeds())
        check(led.label == "CAP" || led.label == "NUM" || led.label == "SCR",
              "keyboard LED label is known");

    // Top processes: at most the requested count, sorted descending.
    Top top;
    top.sample(5); // prime the per-PID deltas
    const auto processes = top.sample(5);
    check(processes.size() <= 5, "top respects the requested count");
    for (std::size_t i = 1; i < processes.size(); ++i)
        check(processes[i - 1].second >= processes[i].second, "top is sorted by cpu");

    if (failures == 0)
        std::cout << "metrics tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
