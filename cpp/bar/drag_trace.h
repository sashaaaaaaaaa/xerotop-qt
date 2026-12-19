// Opt-in diagnostics for dragging the floating bar.
//
// XEROTOP_DRAG_TRACE=/path/to/trace.csv records one CSV row per stage of a
// drag (press, pointer sample, frame, margin request, paint, release). Unset,
// every call is a single cached-pointer check and nothing is written.
// Analyse a recording with tools/analyze_drag_trace.py.
//
// Rows are buffered in memory and written when the button is released (and at
// exit), so the trace does not add file I/O to the frames it measures.
//
// Columns: t_us,kind,ev_ms,lx,ly,cx,cy,ax,ay,px,py,n
//   t_us       microseconds since the first record in this process
//   kind       press | move | frame | margin | paint | release
//   ev_ms      the pointer event's own timestamp (move only)
//   lx,ly      surface-local pointer position (press, move)
//   cx,cy      the position the app believes it last committed (m_dragCommitted)
//   ax,ay      the position the app treats as applied (m_dragApplied)
//   px,py      the target / requested position (m_dragPosition)
//   n          move: running sample count; frame: samples since the last frame;
//              paint: paint duration in microseconds

#pragma once

#include <QPoint>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace xerotop {

class DragTrace {
public:
    static DragTrace &get() {
        static DragTrace trace;
        return trace;
    }

    bool enabled() const { return m_file != nullptr; }

    long long nowUs() const {
        return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - m_origin)
            .count();
    }

    /// Count a pointer sample; returns the samples seen since the last frame.
    long long noteMove() { return ++m_moves; }
    long long takeMoves() {
        const long long moves = m_moves;
        m_moves = 0;
        return moves;
    }

    void record(const char *kind, unsigned long evMs, const QPoint &local, const QPoint &committed,
                const QPoint &applied, const QPoint &position, long long n, long long atUs = -1) {
        if (!m_file)
            return;
        char line[192];
        const int len = std::snprintf(
            line, sizeof line, "%lld,%s,%lu,%d,%d,%d,%d,%d,%d,%d,%d,%lld\n",
            atUs >= 0 ? atUs : nowUs(), kind, evMs, local.x(), local.y(), committed.x(),
            committed.y(), applied.x(), applied.y(), position.x(), position.y(), n);
        if (len > 0)
            m_buffer.append(line, static_cast<std::size_t>(len));
    }

    void flush() {
        if (!m_file || m_buffer.empty())
            return;
        std::fwrite(m_buffer.data(), 1, m_buffer.size(), m_file);
        std::fflush(m_file);
        m_buffer.clear();
    }

    /// Times one paint while a drag is active.
    class PaintScope {
    public:
        explicit PaintScope(bool dragging)
            : m_active(dragging && DragTrace::get().enabled()),
              m_start(m_active ? DragTrace::get().nowUs() : 0) {}
        ~PaintScope() {
            if (!m_active)
                return;
            DragTrace &trace = DragTrace::get();
            const long long end = trace.nowUs();
            trace.record("paint", 0, {}, {}, {}, {}, end - m_start, end);
        }
        PaintScope(const PaintScope &) = delete;
        PaintScope &operator=(const PaintScope &) = delete;

    private:
        bool m_active;
        long long m_start;
    };

private:
    using Clock = std::chrono::steady_clock;

    DragTrace() : m_origin(Clock::now()) {
        const char *path = std::getenv("XEROTOP_DRAG_TRACE");
        if (!path || !*path)
            return;
        m_file = std::fopen(path, "a");
        if (!m_file) {
            std::fprintf(stderr, "xerotop-qt: cannot open XEROTOP_DRAG_TRACE=%s\n", path);
            return;
        }
        std::fputs("t_us,kind,ev_ms,lx,ly,cx,cy,ax,ay,px,py,n\n", m_file);
        std::atexit([] { DragTrace::get().flush(); });
    }
    ~DragTrace() {
        flush();
        if (m_file)
            std::fclose(m_file);
    }

    std::FILE *m_file = nullptr;
    Clock::time_point m_origin;
    std::string m_buffer;
    long long m_moves = 0;
};

} // namespace xerotop
