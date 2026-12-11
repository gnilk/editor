//
// Created by gnilk on 27.06.26.
//

#include "Core/MouseClickTracker.h"

using namespace gedit;

int MouseClickTracker::RegisterPress(TimePoint now, int x, int y, int button) {
    // Only the left button participates in double-click detection; everything else is always a single
    // click and never primes the tracker (so a right-then-left pair can't be promoted).
    if (button != kLeftButton) {
        hasLastPress = false;
        return 1;
    }

    bool isRepeat = hasLastPress &&
                    (button == lastButton) &&
                    (x == lastX) && (y == lastY) &&
                    ((now - lastPress) <= threshold);

    if (isRepeat) {
        // Each quick click on the cell counts on from the last one (the window runs from the last press)
        clickCount++;
        lastPress = now;
        if (clickCount >= kMaxClicks) {
            // Reset after a triple so a fourth quick click counts as 1 again (1,2,3,1,…, never 3,3,3)
            hasLastPress = false;
        }
        return clickCount;
    }

    // First click of a run - remember it as the anchor for the next press
    hasLastPress = true;
    clickCount = 1;
    lastPress = now;
    lastX = x;
    lastY = y;
    lastButton = button;
    return 1;
}
