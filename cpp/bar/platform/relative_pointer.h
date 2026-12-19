#pragma once

#include <cstdint>

struct wl_pointer;
struct wl_registry;
struct zwp_relative_pointer_v1;

namespace xerotop {

/// Accumulated relative pointer motion for one wl_pointer.
/// Binds zwp_relative_pointer_manager_v1 from the Wayland registry when the
/// display is first seen. Unavailable compositors leave active() false and the
/// drag keeps using surface-local Qt mouse events.
class RelativePointer {
public:
    struct Delta {
        double dx = 0.0;
        double dy = 0.0;
        bool valid = false;
    };

    RelativePointer() = default;
    ~RelativePointer();

    RelativePointer(const RelativePointer &) = delete;
    RelativePointer &operator=(const RelativePointer &) = delete;

    /// Observe registry globals so the manager can bind when advertised.
    /// Safe to call more than once; only the first registry is used.
    static void ensureManager(void *display);

    static bool available();

    /// Start receiving relative motion for this pointer. Replaces any previous
    /// pointer. Returns false when the extension is unavailable.
    bool start(wl_pointer *pointer);
    void stop();
    bool active() const { return m_relative != nullptr; }

    /// Drain motion accumulated since the last call.
    Delta take();

private:
    static void handleRelativeMotion(void *data, zwp_relative_pointer_v1 *relative,
                                     std::uint32_t utimeHi, std::uint32_t utimeLo,
                                     std::int32_t dx, std::int32_t dy, std::int32_t dxUnaccel,
                                     std::int32_t dyUnaccel);

    struct wl_relative_pointer *m_relative = nullptr; // zwp_relative_pointer_v1*
    Delta m_pending;
};

} // namespace xerotop
