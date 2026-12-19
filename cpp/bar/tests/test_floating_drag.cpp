// FloatingDrag unit tests. Models a compositor with configurable apply delay
// to show that surface-local coordinates overshoot when samples are stale,
// while relative deltas do not.

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "floating_drag.h"

namespace {

int failures = 0;

void check(bool condition, const std::string &what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

struct Frame {
    int dx = 0; // pointer motion this frame
    int dy = 0;
};

void testRelativeNoOvershoot() {
    xerotop::FloatingDrag drag;
    drag.begin({5, 5}, {100, 100}, {50, 20}, {2000, 1000},
               xerotop::FloatingDrag::Mode::Relative);
    int totalDx = 0;
    int backward = 0;
    int lastX = drag.position().x;
    for (int i = 0; i < 120; ++i) {
        const int dx = 12;
        totalDx += dx;
        drag.moveRelative(dx, 0);
        drag.frame();
        drag.markCommitted();
        const int step = drag.position().x - lastX;
        if (step < -1)
            backward++;
        lastX = drag.position().x;
    }
    check(backward == 0, "relative mode never steps backward during steady rightward drag");
    check(drag.position().x == 100 + totalDx,
          "relative mode lands exactly at start + sum of deltas");
    check(drag.position().y == 100, "relative mode does not drift on y");
}

void testRelativeClampAndReverse() {
    xerotop::FloatingDrag drag;
    drag.begin({0, 0}, {10, 10}, {50, 20}, {100, 100}, xerotop::FloatingDrag::Mode::Relative);
    for (int i = 0; i < 20; ++i)
        drag.moveRelative(20, 0);
    check(drag.position().x == 50, "relative mode clamps to right edge");
    drag.moveRelative(-5, 0);
    check(drag.position().x == 45, "relative mode reverses immediately from edge");
    drag.moveRelative(-1000, 0);
    check(drag.position().x == 0, "relative mode clamps to left edge");
    drag.moveRelative(3, 0);
    check(drag.position().x == 3, "relative mode reverses immediately from left edge");
}

void testSurfaceLocalFreshSamplesExact() {
    // When the compositor applies immediately (applied == committed == surface
    // before every sample), surface-local mode is exact.
    xerotop::FloatingDrag drag;
    drag.begin({5, 5}, {100, 100}, {50, 20}, {2000, 1000},
               xerotop::FloatingDrag::Mode::SurfaceLocal);
    int cursorX = 105;
    int surfaceX = 100;
    for (int i = 0; i < 50; ++i) {
        cursorX += 10;
        drag.moveLocal({cursorX - surfaceX, 5});
        const bool changed = drag.frame(); // applied becomes committed (==surface)
        if (changed) {
            drag.markCommitted();
            surfaceX = drag.position().x; // compositor applies immediately
        }
    }
    check(drag.position().x == 100 + 10 * 50, "surface-local is exact with no apply delay");
}

void testSurfaceLocalStaleSampleOvershoots() {
    // Real bug model: compositor applies one frame late. A sample is computed
    // against the old surface but the app already committed a move.
    xerotop::FloatingDrag drag;
    drag.begin({5, 5}, {100, 100}, {50, 20}, {2000, 1000},
               xerotop::FloatingDrag::Mode::SurfaceLocal);
    // Frame 1: cursor moved +12, surface still at start. Applied==committed==start.
    drag.moveLocal({5 + 12, 5});
    check(drag.frame(), "first frame produces a target");
    drag.markCommitted(); // requests 112, but real surface is still 100
    // Frame 2: compositor has NOT applied yet. Pointer is at cursor 117, real
    // surface still 100 => local 22. But drag.applied was advanced to committed
    // (112) by frame(), so target becomes 112 + 22 - 5 = 129 (12px overshoot).
    drag.moveLocal({5 + 12 + 5, 5});
    drag.frame();
    check(drag.position().x > 117,
          "stale surface-local sample overshoots (demonstrates the bug)");
}

void testSurfaceLocalFinishUsesFreshSample() {
    xerotop::FloatingDrag drag;
    drag.begin({5, 5}, {100, 100}, {50, 20}, {2000, 1000},
               xerotop::FloatingDrag::Mode::SurfaceLocal);
    drag.moveLocal({25, 9});
    // No frame() consumed it; finish should fold it in against committed.
    const auto pos = drag.finish();
    check(pos.x == 120, "finish folds unconsumed local sample into target");
    check(pos.y == 104, "finish folds unconsumed local sample into target (y)");
}

} // namespace

int main() {
    testRelativeNoOvershoot();
    testRelativeClampAndReverse();
    testSurfaceLocalFreshSamplesExact();
    testSurfaceLocalStaleSampleOvershoots();
    testSurfaceLocalFinishUsesFreshSample();
    if (failures == 0)
        std::cout << "floating drag tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
