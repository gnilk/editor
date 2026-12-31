//
// Created by gnilk on 22.06.26.
//

#ifndef EDITOR_MOUSEEVENT_H
#define EDITOR_MOUSEEVENT_H

#include <cstdint>

namespace gedit {
    struct MouseEvent {
        // The buttons as the backends number them (SDL's numbering; Gansi maps onto it); none: a Move without a button
        static constexpr int kButtonNone = 0;
        static constexpr int kButtonLeft = 1;
        static constexpr int kButtonMiddle = 2;
        static constexpr int kButtonRight = 3;

        typedef enum : uint8_t {
            kMouseEventKind_Press,
            kMouseEventKind_Release,
            kMouseEventKind_Wheel,
            kMouseEventKind_Move,       // with a button held: a drag; without one (kButtonNone): a modifier is held (#92)
            kMouseEventKind_Hover,      // no button nor modifier held, at every position (SDL3) - only the pointer's shape follows it
            kMouseEventKind_Leave,      // RootView: the pointer left the view that got the last buttonless Move
            kMouseEventKind_Pinch,      // a trackpad pinch (SDL 3.4+): pinchScale since the last one, at the pointer
        } kMouseEventKind;

        kMouseEventKind kind = kMouseEventKind_Press;
        int x = 0;              // column, absolute screen coordinate (row/col, like view rects)
        int y = 0;              // row, absolute screen coordinate
        // Where in the cell [x, y] the pointer is, [0, 1) from its left/top edge - for what draws finer than a cell (the
        // minimap, docs/usability-round.md §7). A backend that only knows cells leaves the cell's corner.
        float subCellX = 0.0f;
        float subCellY = 0.0f;
        int button = 0;         // valid for Press/Release/Move; raw backend button index, kButtonNone for none
        int wheelDelta = 0;     // valid for Wheel; positive/negative notch count - 0 when only a fraction of one came
        // Valid for Wheel: what the backend reported, in notches and their fractions (a trackpad's), both axes - y
        // positive up, as wheelDelta; x positive right. A backend that only knows notches leaves them 0 (use wheelDelta).
        float wheelX = 0.0f;
        float wheelY = 0.0f;
        float pinchScale = 1.0f; // valid for Pinch; > 1 zooms in, < 1 out
        int clicks = 1;         // valid for Press; 1 = single, 2 = double, 3 = triple. Default for release/wheel/move.
        uint8_t modifiers = 0;  // Keyboard::kModifierKeys mask, same as KeyPress::modifiers
    };
}

#endif //EDITOR_MOUSEEVENT_H
