// Pure drag math for the floating bar. No Qt/Wayland types so it can be unit
// tested with a simulated compositor.
//
// Two input modes feed the same target computation:
// - surface-local: pointer coordinates are relative to the surface as the
//   compositor placed it. Because a sample may predate the last commit, the
//   caller must advance the "applied" position only when a frame presents the
//   committed position (see dragPositionApplied in BarWindow).
// - relative: pointer deltas are independent of surface position (preferred).
//   The target is start + accumulated deltas, clamped.
#pragma once

#include <algorithm>

namespace xerotop {

struct DragPoint {
    int x = 0;
    int y = 0;
    friend bool operator==(const DragPoint &, const DragPoint &) = default;
};

struct DragSize {
    int w = 0;
    int h = 0;
};

inline DragPoint clampDragPoint(DragPoint pos, DragSize size, DragSize available) {
    const int maxX = std::max(0, available.w - size.w);
    const int maxY = std::max(0, available.h - size.h);
    return {std::clamp(pos.x, 0, maxX), std::clamp(pos.y, 0, maxY)};
}

class FloatingDrag {
public:
    enum class Mode { SurfaceLocal, Relative };

    void begin(DragPoint grabLocal, DragPoint windowStart, DragSize size, DragSize available,
               Mode mode = Mode::SurfaceLocal) {
        m_active = true;
        m_mode = mode;
        m_grab = grabLocal;
        m_local = grabLocal;
        m_windowStart = clampDragPoint(windowStart, size, available);
        m_size = size;
        m_available = available;
        m_position = m_windowStart;
        m_applied = m_windowStart;
        m_committed = m_windowStart;
        m_dirty = false;
        m_accumDx = 0.0;
        m_accumDy = 0.0;
    }

    bool active() const { return m_active; }
    Mode mode() const { return m_mode; }
    DragPoint position() const { return m_position; }
    DragPoint applied() const { return m_applied; }
    DragPoint committed() const { return m_committed; }
    DragPoint windowStart() const { return m_windowStart; }
    DragSize size() const { return m_size; }
    bool dirty() const { return m_dirty; }

    void setAvailable(DragSize available) { m_available = available; }

    // Surface-local sample. Only the newest sample matters; the target is
    // derived on frame() / finish().
    void moveLocal(DragPoint local) {
        if (!m_active || m_mode != Mode::SurfaceLocal)
            return;
        m_local = local;
        m_dirty = true;
    }

    // Relative pointer delta (wl_fixed / already-converted double).
    void moveRelative(double dx, double dy) {
        if (!m_active || m_mode != Mode::Relative)
            return;
        m_accumDx += dx;
        m_accumDy += dy;
        // Clamp the accumulator so reversing away from a screen edge moves the
        // bar immediately instead of spending travel unwinding past the edge.
        const DragPoint unclamped{static_cast<int>(m_windowStart.x + m_accumDx),
                                  static_cast<int>(m_windowStart.y + m_accumDy)};
        const DragPoint clamped = clampDragPoint(unclamped, m_size, m_available);
        if (unclamped.x != clamped.x)
            m_accumDx = clamped.x - m_windowStart.x;
        if (unclamped.y != clamped.y)
            m_accumDy = clamped.y - m_windowStart.y;
        m_position = clamped;
        m_dirty = true;
    }

    // A compositor frame presented the committed position. For surface-local
    // mode this is when we can safely derive a target from the newest sample.
    // Returns true when the target changed.
    bool frame() {
        if (!m_active)
            return false;
        m_applied = m_committed;
        if (m_mode == Mode::Relative) {
            // Relative mode updates target eagerly; frame just marks applied.
            m_dirty = false;
            return false;
        }
        if (!m_dirty)
            return false;
        m_dirty = false;
        const DragPoint target = clampDragPoint(
            {m_applied.x + m_local.x - m_grab.x, m_applied.y + m_local.y - m_grab.y}, m_size,
            m_available);
        if (target == m_position)
            return false;
        m_position = target;
        return true;
    }

    // The compositor was asked to move to position(); record it as committed.
    void markCommitted() { m_committed = m_position; }

    // Finish the drag. Folds in any unconsumed surface-local sample (release
    // can arrive after the last frame). Returns final position.
    DragPoint finish() {
        if (!m_active)
            return m_position;
        if (m_mode == Mode::SurfaceLocal && m_dirty) {
            m_dirty = false;
            m_position = clampDragPoint(
                {m_committed.x + m_local.x - m_grab.x, m_committed.y + m_local.y - m_grab.y},
                m_size, m_available);
        }
        m_active = false;
        m_dirty = false;
        return m_position;
    }

    void cancel() {
        m_active = false;
        m_dirty = false;
    }

private:
    bool m_active = false;
    Mode m_mode = Mode::SurfaceLocal;
    DragPoint m_grab;
    DragPoint m_local;
    DragPoint m_windowStart;
    DragPoint m_position;
    DragPoint m_applied;
    DragPoint m_committed;
    DragSize m_size;
    DragSize m_available{100000, 100000};
    bool m_dirty = false;
    double m_accumDx = 0.0;
    double m_accumDy = 0.0;
};

} // namespace xerotop
