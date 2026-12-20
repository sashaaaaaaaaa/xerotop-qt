#include "metrics.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include <dirent.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <alsa/asoundlib.h>

namespace xerotop::metrics {
namespace {

std::string readFile(const std::string &path) {
    std::ifstream file(path);
    if (!file)
        return {};
    std::ostringstream out;
    out << file.rdbuf();
    return out.str();
}

std::uint64_t readU64(const std::string &path) {
    const std::string text = readFile(path);
    if (text.empty())
        return 0;
    try {
        return std::stoull(text);
    } catch (...) {
        return 0;
    }
}

std::optional<double> readDouble(const std::string &path) {
    const std::string text = readFile(path);
    if (text.empty())
        return std::nullopt;
    try {
        return std::stod(text);
    } catch (...) {
        return std::nullopt;
    }
}

std::string trim(std::string text) {
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    text.erase(text.begin(), std::find_if(text.begin(), text.end(), notSpace));
    text.erase(std::find_if(text.rbegin(), text.rend(), notSpace).base(), text.end());
    return text;
}

std::vector<std::string> splitWhitespace(const std::string &line) {
    std::istringstream in(line);
    std::vector<std::string> out;
    for (std::string token; in >> token;)
        out.push_back(std::move(token));
    return out;
}

std::string formatFixed(double value, int precision) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", precision, value);
    return buf;
}

std::uint64_t totalJiffies() {
    const std::string text = readFile("/proc/stat");
    std::istringstream in(text);
    std::string line;
    std::getline(in, line);
    std::uint64_t total = 0;
    bool first = true;
    for (const std::string &token : splitWhitespace(line)) {
        if (first) {
            first = false;
            continue;
        }
        try {
            total += std::stoull(token);
        } catch (...) {
        }
    }
    return total;
}

double numCpus() {
    const std::string text = readFile("/proc/stat");
    std::istringstream in(text);
    std::string line;
    int count = 0;
    while (std::getline(in, line)) {
        if (line.size() > 3 && line.rfind("cpu", 0) == 0 && std::isdigit(static_cast<unsigned char>(line[3])))
            ++count;
    }
    return static_cast<double>(std::max(1, count));
}

// ALSA Master mixer helpers. Each call opens and closes the mixer; volume is
// polled once per panel tick (1 s), and the open is cheap compared to a
// subprocess. The Rust version kept a Rust mixer per call too.
struct MixerHandle {
    snd_mixer_t *mixer = nullptr;
    snd_mixer_elem_t *elem = nullptr;

    MixerHandle() = default;
    MixerHandle(const MixerHandle &) = delete;
    MixerHandle &operator=(const MixerHandle &) = delete;
    ~MixerHandle() {
        if (mixer)
            snd_mixer_close(mixer);
    }

    bool open() {
        if (snd_mixer_open(&mixer, 0) < 0)
            return false;
        if (snd_mixer_attach(mixer, "default") < 0)
            return false;
        if (snd_mixer_selem_register(mixer, nullptr, nullptr) < 0)
            return false;
        if (snd_mixer_load(mixer) < 0)
            return false;
        snd_mixer_selem_id_t *id = nullptr;
        snd_mixer_selem_id_alloca(&id);
        snd_mixer_selem_id_set_index(id, 0);
        snd_mixer_selem_id_set_name(id, "Master");
        elem = snd_mixer_find_selem(mixer, id);
        return elem != nullptr;
    }
};

void setVolumeAll(snd_mixer_elem_t *elem, long value) {
    snd_mixer_selem_set_playback_volume_all(elem, value);
}

void setSwitchAll(snd_mixer_elem_t *elem, int on) {
    snd_mixer_selem_set_playback_switch_all(elem, on);
}

} // namespace

// ---- cpu ------------------------------------------------------------------

KrellSmoother::KrellSmoother(int period) : m_period(period) {}

void KrellSmoother::setPeriod(int period) {
    if (period == m_period)
        return;
    m_period = period;
    reset();
}

void KrellSmoother::reset() {
    m_ema = 0.0;
    m_lastReading = 0.0;
}

double KrellSmoother::update(double reading, double fullScale) {
    reading = std::clamp(reading, 0.0, fullScale);

    // Settle instantly at the extremes, and lift off without lag from zero —
    // exactly the special cases gkrellm applies before its EMA math.
    if ((reading == 0.0 && m_lastReading == 0.0) ||
        (reading >= fullScale && m_lastReading >= fullScale)) {
        m_ema = reading;
    } else if (m_lastReading == 0.0) {
        m_ema = reading;
    } else if (m_period <= 1) {
        m_ema = reading;
    } else {
        const double weight = 2.0 / (m_period + 1.0);
        m_ema += weight * (reading - m_ema);
        m_ema = std::clamp(m_ema, 0.0, fullScale);
    }
    m_lastReading = reading;
    return m_ema;
}

CpuCores::CpuCores() : m_prev(raw()) {}

std::vector<std::pair<std::uint64_t, std::uint64_t>> CpuCores::raw() {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> out;
    const std::string text = readFile("/proc/stat");
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (line.size() < 4 || line.rfind("cpu", 0) != 0 ||
            !std::isdigit(static_cast<unsigned char>(line[3])))
            continue;
        const std::vector<std::string> tokens = splitWhitespace(line);
        std::uint64_t idle = 0;
        std::uint64_t total = 0;
        int index = 0;
        for (std::size_t i = 1; i < tokens.size(); ++i, ++index) {
            std::uint64_t value = 0;
            try {
                value = std::stoull(tokens[i]);
            } catch (...) {
            }
            if (index == 3 || index == 4)
                idle += value;
            total += value;
        }
        out.emplace_back(idle, total);
    }
    return out;
}

std::vector<double> CpuCores::sample() {
    const auto current = raw();
    std::vector<double> out;
    out.reserve(current.size());
    for (std::size_t i = 0; i < current.size(); ++i) {
        const auto [idle, total] = current[i];
        const auto prev = i < m_prev.size() ? m_prev[i] : std::pair<std::uint64_t, std::uint64_t>{0, 0};
        const double di = static_cast<double>(idle >= prev.first ? idle - prev.first : 0);
        const double dt = static_cast<double>(total >= prev.second ? total - prev.second : 0);
        out.push_back(dt > 0.0 ? std::clamp((1.0 - di / dt) * 100.0, 0.0, 100.0) : 0.0);
    }
    m_prev = current;
    return out;
}

namespace {

bool isCpuCoreToken(const std::string &token) {
    if (token.size() <= 3 || token.compare(0, 3, "cpu") != 0)
        return false;
    return std::all_of(token.begin() + 3, token.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
}

} // namespace

std::optional<CpuTicks> parseCpuTicks(const std::string &line) {
    const std::vector<std::string> tokens = splitWhitespace(line);
    if (tokens.empty() || (tokens[0] != "cpu" && !isCpuCoreToken(tokens[0])))
        return std::nullopt;
    // /proc/stat: cpu user nice system idle iowait irq softirq steal ...
    CpuTicks out;
    for (std::size_t i = 1; i < tokens.size(); ++i) {
        std::uint64_t value = 0;
        try { value = std::stoull(tokens[i]); } catch (...) {}
        out.total += value;
        if (i == 1) out.user = value;
        else if (i == 2) out.nice = value;
        else if (i == 3) out.system = value;
        else if (i == 4 || i == 5) out.idleAll += value;
    }
    return out;
}

CpuTicks cpuTicksFromStat(const std::string &text, int core) {
    std::istringstream in(text);
    std::string line;
    int seen = 0;
    while (std::getline(in, line)) {
        const std::vector<std::string> tokens = splitWhitespace(line);
        if (tokens.empty())
            continue;
        const bool match = core < 0 ? tokens[0] == "cpu"
                                    : isCpuCoreToken(tokens[0]) && seen++ == core;
        if (!match)
            continue;
        return parseCpuTicks(line).value_or(CpuTicks{});
    }
    return {};
}

CpuBreakdown cpuBreakdown(const CpuTicks &previous, const CpuTicks &current) {
    const double dt = static_cast<double>(
        current.total >= previous.total ? current.total - previous.total : 0);
    const auto delta = [](std::uint64_t cur, std::uint64_t prev) {
        return static_cast<double>(cur >= prev ? cur - prev : 0);
    };
    CpuBreakdown out;
    if (dt > 0.0) {
        out.user = std::clamp(delta(current.user, previous.user) / dt * 100.0, 0.0, 100.0);
        out.nice = std::clamp(delta(current.nice, previous.nice) / dt * 100.0, 0.0, 100.0);
        const double sysRaw =
            std::clamp(delta(current.system, previous.system) / dt * 100.0, 0.0, 100.0);
        const double idleAll = delta(current.idleAll, previous.idleAll);
        const double busy = std::clamp((dt - idleAll) / dt * 100.0, 0.0, 100.0);
        // GKrellM-style split: sys absorbs irq/softirq/steal/guest so the
        // stacked total matches CpuCores busy (total - idle - iowait).
        out.total = busy;
        out.sys = std::clamp(busy - out.user - out.nice, 0.0, 100.0);
        // Never report less than explicit system time.
        if (out.sys < sysRaw)
            out.sys = std::min(sysRaw, std::max(0.0, 100.0 - out.user - out.nice));
        if (out.user + out.nice + out.sys > 100.0)
            out.sys = std::max(0.0, 100.0 - out.user - out.nice);
    }
    return out;
}

CpuTimes::CpuTimes(int core)
    : m_core(core), m_prev(cpuTicksFromStat(readFile("/proc/stat"), core)) {}

CpuBreakdown CpuTimes::sample() {
    const CpuTicks current = cpuTicksFromStat(readFile("/proc/stat"), m_core);
    const CpuBreakdown out = cpuBreakdown(m_prev, current);
    m_prev = current;
    return out;
}

// ---- keyboard / uptime / load --------------------------------------------

std::vector<KeyboardLed> keyboardLeds() {
    struct Entry {
        std::string name;
        std::string path;
    };
    std::vector<Entry> entries;
    if (DIR *dir = opendir("/sys/class/leds")) {
        while (dirent *entry = readdir(dir)) {
            const std::string name = entry->d_name;
            if (name == "." || name == "..")
                continue;
            entries.push_back({name, std::string("/sys/class/leds/") + name});
        }
        closedir(dir);
    }

    const std::array<std::pair<const char *, const char *>, 3> wanted = {{
        {"::capslock", "CAP"},
        {"::numlock", "NUM"},
        {"::scrolllock", "SCR"},
    }};

    std::vector<KeyboardLed> out;
    for (const auto &[suffix, label] : wanted) {
        for (const Entry &entry : entries) {
            if (entry.name.size() >= std::strlen(suffix) &&
                entry.name.compare(entry.name.size() - std::strlen(suffix), std::strlen(suffix),
                                   suffix) == 0) {
                out.push_back({label, readU64(entry.path + "/brightness") > 0});
                break;
            }
        }
    }
    return out;
}

std::optional<double> uptimeSeconds() {
    std::istringstream in(readFile("/proc/uptime"));
    double value = 0.0;
    if (!(in >> value))
        return std::nullopt;
    return value;
}

std::optional<LoadAverage> loadAverage() {
    std::istringstream in(readFile("/proc/loadavg"));
    LoadAverage avg;
    if (!(in >> avg.one >> avg.five >> avg.fifteen))
        return std::nullopt;
    return avg;
}

// ---- memory ---------------------------------------------------------------

MemoryDetail memoryDetail() {
    const std::string info = readFile("/proc/meminfo");
    const auto field = [&info](const char *key) -> double {
        std::istringstream in(info);
        std::string line;
        while (std::getline(in, line)) {
            std::istringstream row(line);
            std::string name;
            std::string value;
            if (!(row >> name))
                continue;
            if (name == key && (row >> value)) {
                try {
                    return std::stod(value);
                } catch (...) {
                    return 0.0;
                }
            }
        }
        return 0.0;
    };

    const double total = field("MemTotal:");
    if (total <= 0.0)
        return {};
    const double cache = field("Buffers:") + field("Cached:") + field("SReclaimable:");
    const double available = field("MemAvailable:");
    const double used = std::max(0.0, available > 0.0 ? total - available
                                                       : total - field("MemFree:") - cache);
    return {used / total * 100.0, cache / total * 100.0};
}

// ---- battery / brightness / volume ---------------------------------------

std::optional<BatteryStatus> battery() {
    DIR *dir = opendir("/sys/class/power_supply");
    if (!dir)
        return std::nullopt;
    std::vector<std::string> paths;
    while (dirent *entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name != "." && name != "..")
            paths.push_back(std::string("/sys/class/power_supply/") + name);
    }
    closedir(dir);
    std::sort(paths.begin(), paths.end());
    for (const std::string &path : paths) {
        if (trim(readFile(path + "/type")) != "Battery")
            continue;
        const auto capacity = readDouble(path + "/capacity");
        if (!capacity)
            return std::nullopt;
        return BatteryStatus{*capacity, trim(readFile(path + "/status"))};
    }
    return std::nullopt;
}

std::optional<double> brightnessPercent() {
    DIR *dir = opendir("/sys/class/backlight");
    if (!dir)
        return std::nullopt;
    std::string path;
    while (dirent *entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..")
            continue;
        path = std::string("/sys/class/backlight/") + name;
        break;
    }
    closedir(dir);
    if (path.empty())
        return std::nullopt;
    const auto current = readDouble(path + "/brightness");
    const auto maximum = readDouble(path + "/max_brightness");
    if (!current || !maximum || *maximum <= 0.0)
        return std::nullopt;
    return *current / *maximum * 100.0;
}

std::optional<VolumeStatus> volume() {
    MixerHandle handle;
    if (!handle.open())
        return std::nullopt;
    long min = 0;
    long max = 0;
    if (snd_mixer_selem_get_playback_volume_range(handle.elem, &min, &max) < 0)
        return std::nullopt;
    long raw = min;
    if (snd_mixer_selem_get_playback_volume(handle.elem, SND_MIXER_SCHN_FRONT_LEFT, &raw) < 0)
        return std::nullopt;
    const double percent =
        max > min ? static_cast<double>(raw - min) / static_cast<double>(max - min) * 100.0 : 0.0;
    int on = 1;
    const bool muted =
        snd_mixer_selem_get_playback_switch(handle.elem, SND_MIXER_SCHN_FRONT_LEFT, &on) >= 0 &&
        on == 0;
    return VolumeStatus{percent, muted};
}

void addVolume(double deltaPercent) {
    MixerHandle handle;
    if (!handle.open())
        return;
    long min = 0;
    long max = 0;
    if (snd_mixer_selem_get_playback_volume_range(handle.elem, &min, &max) < 0)
        return;
    long current = min;
    if (snd_mixer_selem_get_playback_volume(handle.elem, SND_MIXER_SCHN_FRONT_LEFT, &current) < 0)
        current = min;
    const double span = static_cast<double>(max - min);
    long value = static_cast<long>(std::llround(static_cast<double>(current) + deltaPercent / 100.0 * span));
    value = std::clamp(value, min, max);
    setVolumeAll(handle.elem, value);
}

void toggleMute() {
    MixerHandle handle;
    if (!handle.open())
        return;
    int on = 1;
    if (snd_mixer_selem_get_playback_switch(handle.elem, SND_MIXER_SCHN_FRONT_LEFT, &on) < 0)
        return;
    setSwitchAll(handle.elem, on == 0 ? 1 : 0);
}

void addBrightness(double deltaPercent) {
    const long step = std::lround(std::abs(deltaPercent));
    const std::string arg = (deltaPercent >= 0.0 ? std::to_string(step) + "%+"
                                                 : std::to_string(step) + "%-");
    const std::string command = "brightnessctl set " + arg + " >/dev/null 2>&1";
    std::system(command.c_str());
}

// ---- gpu / disk -----------------------------------------------------------

std::optional<GpuStatus> gpu() {
    DIR *dir = opendir("/sys/class/drm");
    if (!dir)
        return std::nullopt;
    std::vector<std::string> paths;
    while (dirent *entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name != "." && name != "..")
            paths.push_back(std::string("/sys/class/drm/") + name + "/device");
    }
    closedir(dir);
    std::sort(paths.begin(), paths.end());
    for (const std::string &path : paths) {
        const std::string busyText = readFile(path + "/gpu_busy_percent");
        if (busyText.empty())
            continue;
        double busy = 0.0;
        try {
            busy = std::stod(busyText);
        } catch (...) {
        }
        const double used = static_cast<double>(readU64(path + "/mem_info_vram_used")) / 1e9;
        const double total = static_cast<double>(readU64(path + "/mem_info_vram_total")) / 1e9;
        return GpuStatus{busy, used, total};
    }
    return std::nullopt;
}

std::optional<DiskUsage> diskUsage() {
    struct statvfs stats {};
    if (::statvfs("/", &stats) != 0)
        return std::nullopt;
    const double frsize = static_cast<double>(stats.f_frsize);
    const double total = static_cast<double>(stats.f_blocks) * frsize;
    const double available = static_cast<double>(stats.f_bavail) * frsize;
    const double used = total - available;
    if (total <= 0.0)
        return std::nullopt;
    return DiskUsage{used / total * 100.0, used / 1e9, total / 1e9};
}

// ---- net / disk throughput ------------------------------------------------

Net::Net() : m_prev(raw()), m_at(std::chrono::steady_clock::now()) {}

std::optional<std::string> Net::defaultInterface() {
    std::istringstream in(readFile("/proc/net/route"));
    std::string line;
    std::getline(in, line); // header
    while (std::getline(in, line)) {
        const std::vector<std::string> cols = splitWhitespace(line);
        if (cols.size() > 1 && cols[1] == "00000000")
            return cols[0];
    }
    return std::nullopt;
}

std::pair<std::uint64_t, std::uint64_t> Net::raw() {
    const std::string dev = readFile("/proc/net/dev");
    const std::optional<std::string> defaultIface = defaultInterface();
    std::uint64_t rx = 0;
    std::uint64_t tx = 0;
    std::istringstream in(dev);
    std::string line;
    std::getline(in, line); // header
    std::getline(in, line); // header
    while (std::getline(in, line)) {
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos)
            continue;
        const std::string iface = trim(line.substr(0, colon));
        if (iface == "lo")
            continue;
        if (defaultIface && iface != *defaultIface)
            continue;
        const std::vector<std::string> cols = splitWhitespace(line.substr(colon + 1));
        const auto value = [&cols](std::size_t index) -> std::uint64_t {
            if (index >= cols.size())
                return 0;
            try {
                return std::stoull(cols[index]);
            } catch (...) {
                return 0;
            }
        };
        rx += value(0);
        tx += value(8);
    }
    return {rx, tx};
}

std::pair<double, double> Net::sample() {
    const auto [rx, tx] = raw();
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - m_at).count();
    const double down = static_cast<double>(rx >= m_prev.first ? rx - m_prev.first : 0);
    const double up = static_cast<double>(tx >= m_prev.second ? tx - m_prev.second : 0);
    m_prev = {rx, tx};
    m_at = std::chrono::steady_clock::now();
    if (seconds <= 0.0)
        return {0.0, 0.0};
    return {down / 1024.0 / seconds, up / 1024.0 / seconds};
}

Disk::Disk() : m_prev(raw()), m_at(std::chrono::steady_clock::now()) {}

std::pair<std::uint64_t, std::uint64_t> Disk::raw() {
    const std::string text = readFile("/proc/diskstats");
    std::uint64_t allRead = 0;
    std::uint64_t allWrite = 0;
    std::uint64_t physicalRead = 0;
    std::uint64_t physicalWrite = 0;
    bool foundPhysical = false;

    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        const std::vector<std::string> f = splitWhitespace(line);
        if (f.size() < 10)
            continue;
        const std::string sys = "/sys/block/" + f[2];
        if (::access(sys.c_str(), F_OK) != 0)
            continue;
        std::uint64_t rd = 0;
        std::uint64_t wr = 0;
        try {
            rd = std::stoull(f[5]);
            wr = std::stoull(f[9]);
        } catch (...) {
            continue;
        }
        allRead += rd;
        allWrite += wr;
        const std::string device = sys + "/device";
        if (::access(device.c_str(), F_OK) == 0) {
            physicalRead += rd;
            physicalWrite += wr;
            foundPhysical = true;
        }
    }
    if (foundPhysical)
        return {physicalRead, physicalWrite};
    return {allRead, allWrite};
}

std::pair<double, double> Disk::sample() {
    const auto [rd, wr] = raw();
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - m_at).count();
    const double read = static_cast<double>(rd >= m_prev.first ? rd - m_prev.first : 0) * 512.0;
    const double write = static_cast<double>(wr >= m_prev.second ? wr - m_prev.second : 0) * 512.0;
    m_prev = {rd, wr};
    m_at = std::chrono::steady_clock::now();
    if (seconds <= 0.0)
        return {0.0, 0.0};
    return {read / 1024.0 / seconds, write / 1024.0 / seconds};
}

// ---- top ------------------------------------------------------------------

Top::Top() : m_prevTotal(totalJiffies()), m_ncpu(numCpus()) {}

std::vector<std::pair<std::string, double>> Top::sample(std::size_t count) {
    constexpr double alpha = 0.3;

    const std::uint64_t total = totalJiffies();
    const double dtotal = static_cast<double>(std::max<std::uint64_t>(1, total >= m_prevTotal ? total - m_prevTotal : 1));
    m_prevTotal = total;

    std::unordered_map<int, std::uint64_t> current;
    std::unordered_map<int, double> ema;
    std::vector<std::pair<std::string, double>> list;

    if (DIR *dir = opendir("/proc")) {
        while (dirent *entry = readdir(dir)) {
            int pid = 0;
            try {
                pid = std::stoi(entry->d_name);
            } catch (...) {
                continue;
            }
            const std::string stat = readFile(std::string("/proc/") + entry->d_name + "/stat");
            const std::size_t open = stat.find('(');
            const std::size_t close = stat.rfind(')');
            if (open == std::string::npos || close == std::string::npos || close <= open)
                continue;
            const std::string comm = stat.substr(open + 1, close - open - 1);
            const std::vector<std::string> rest = splitWhitespace(stat.substr(close + 1));
            std::uint64_t utime = 0;
            std::uint64_t stime = 0;
            try {
                if (rest.size() > 11)
                    utime = std::stoull(rest[11]);
                if (rest.size() > 12)
                    stime = std::stoull(rest[12]);
            } catch (...) {
            }
            const std::uint64_t ticks = utime + stime;
            if (const auto prev = m_prev.find(pid); prev != m_prev.end()) {
                const double inst = static_cast<double>(ticks >= prev->second ? ticks - prev->second : 0) /
                                    dtotal * 100.0 * m_ncpu;
                const auto prevEma = m_ema.find(pid);
                const double previous = prevEma != m_ema.end() ? prevEma->second : inst;
                const double smoothed = alpha * inst + (1.0 - alpha) * previous;
                ema[pid] = smoothed;
                list.emplace_back(comm, smoothed);
            }
            current[pid] = ticks;
        }
        closedir(dir);
    }

    m_prev = std::move(current);
    m_ema = std::move(ema);
    std::sort(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    if (list.size() > count)
        list.resize(count);
    return list;
}

// ---- formatting -----------------------------------------------------------

std::string formatKbps(double kbPerSecond, bool humanReadable) {
    if (!humanReadable || kbPerSecond < 9999.5)
        return formatFixed(kbPerSecond, 0);
    const double mb = kbPerSecond / 1024.0;
    if (mb < 9.95)
        return formatFixed(mb, 1) + "M";
    if (mb < 999.5)
        return formatFixed(mb, 0) + "M";
    const double gb = mb / 1024.0;
    if (gb < 9.95)
        return formatFixed(gb, 1) + "G";
    return formatFixed(gb, 0) + "G";
}

std::string formatRate(double kbPerSecond) {
    const double bytes = kbPerSecond * 1024.0;
    if (bytes < 1024.0)
        return formatFixed(bytes, 0);
    if (bytes < 20480.0)
        return formatFixed(bytes / 1024.0, 1) + "K";
    if (bytes < 1048576.0)
        return formatFixed(bytes / 1024.0, 0) + "K";
    if (bytes < 20971520.0)
        return formatFixed(bytes / 1048576.0, 1) + "M";
    return formatFixed(bytes / 1048576.0, 0) + "M";
}

} // namespace xerotop::metrics
