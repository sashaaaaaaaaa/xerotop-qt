#include "platform/relative_pointer.h"

#include <cstring>

#include <wayland-client-core.h>
#include <wayland-util.h>

#include "relative-pointer-unstable-v1-client-protocol.h"

namespace xerotop {
namespace {

zwp_relative_pointer_manager_v1 *g_manager = nullptr;
wl_display *g_display = nullptr;
bool g_registryDone = false;

void registryGlobal(void * /*data*/, wl_registry *registry, std::uint32_t name,
                    const char *interface, std::uint32_t version) {
    if (g_manager || std::strcmp(interface, zwp_relative_pointer_manager_v1_interface.name) != 0)
        return;
    const std::uint32_t v = version < 1 ? version : 1;
    g_manager = static_cast<zwp_relative_pointer_manager_v1 *>(
        wl_registry_bind(registry, name, &zwp_relative_pointer_manager_v1_interface, v));
}

void registryGlobalRemove(void * /*data*/, wl_registry * /*registry*/, std::uint32_t /*name*/) {}

const wl_registry_listener kRegistryListener = {
    registryGlobal,
    registryGlobalRemove,
};

} // namespace

void RelativePointer::ensureManager(void *displayPtr) {
    auto *display = static_cast<wl_display *>(displayPtr);
    if (!display || g_registryDone)
        return;
    if (g_display && g_display != display)
        return;
    g_display = display;
    g_registryDone = true;
    wl_registry *registry = wl_display_get_registry(display);
    if (!registry)
        return;
    wl_registry_add_listener(registry, &kRegistryListener, nullptr);
    // Roundtrip so the global is bound before the first drag.
    wl_display_roundtrip(display);
    // Keep the registry object alive is not necessary after roundtrip for our use;
    // listener state is global and manager is bound.
    wl_registry_destroy(registry);
}

bool RelativePointer::available() {
    return g_manager != nullptr;
}

void RelativePointer::handleRelativeMotion(void *data, zwp_relative_pointer_v1 * /*relative*/,
                                           std::uint32_t /*utimeHi*/, std::uint32_t /*utimeLo*/,
                                           std::int32_t dx, std::int32_t dy, std::int32_t /*dxUnaccel*/,
                                           std::int32_t /*dyUnaccel*/) {
    auto *self = static_cast<RelativePointer *>(data);
    self->m_pending.dx += wl_fixed_to_double(dx);
    self->m_pending.dy += wl_fixed_to_double(dy);
    self->m_pending.valid = true;
}

RelativePointer::~RelativePointer() { stop(); }

bool RelativePointer::start(wl_pointer *pointer) {
    stop();
    if (!g_manager || !pointer)
        return false;
    m_relative = reinterpret_cast<wl_relative_pointer *>(
        zwp_relative_pointer_manager_v1_get_relative_pointer(g_manager, pointer));
    if (!m_relative)
        return false;
    static const zwp_relative_pointer_v1_listener listener = {
        &RelativePointer::handleRelativeMotion,
    };
    zwp_relative_pointer_v1_add_listener(reinterpret_cast<zwp_relative_pointer_v1 *>(m_relative),
                                         &listener, this);
    m_pending = {};
    return true;
}

void RelativePointer::stop() {
    if (!m_relative)
        return;
    zwp_relative_pointer_v1_destroy(reinterpret_cast<zwp_relative_pointer_v1 *>(m_relative));
    m_relative = nullptr;
    m_pending = {};
}

RelativePointer::Delta RelativePointer::take() {
    Delta out = m_pending;
    m_pending = {};
    return out;
}

} // namespace xerotop
