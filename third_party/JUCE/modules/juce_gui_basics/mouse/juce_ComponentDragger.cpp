/*
  ==============================================================================

   This file is part of the JUCE framework.
   Copyright (c) Raw Material Software Limited

   JUCE is an open source framework subject to commercial or open source
   licensing.

   By downloading, installing, or using the JUCE framework, or combining the
   JUCE framework with any other source code, object code, content or any other
   copyrightable work, you agree to the terms of the JUCE End User Licence
   Agreement, and all incorporated terms including the JUCE Privacy Policy and
   the JUCE Website Terms of Service, as applicable, which will bind you. If you
   do not agree to the terms of these agreements, we will not license the JUCE
   framework to you, and you must discontinue the installation or download
   process and cease use of the JUCE framework.

   JUCE End User Licence Agreement: https://juce.com/legal/juce-8-licence/
   JUCE Privacy Policy: https://juce.com/juce-privacy-policy
   JUCE Website Terms of Service: https://juce.com/juce-website-terms-of-service/

   Or:

   You may also use this code under the terms of the AGPLv3:
   https://www.gnu.org/licenses/agpl-3.0.en.html

   THE JUCE FRAMEWORK IS PROVIDED "AS IS" WITHOUT ANY WARRANTY, AND ALL
   WARRANTIES, WHETHER EXPRESSED OR IMPLIED, INCLUDING WARRANTY OF
   MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE, ARE DISCLAIMED.

  ==============================================================================
*/

namespace juce
{

ComponentDragger::ComponentDragger() {}
ComponentDragger::~ComponentDragger() {}

//==============================================================================
void ComponentDragger::startDraggingComponent (Component* const componentToDrag, const MouseEvent& e)
{
    jassert (componentToDrag != nullptr);
    jassert (e.mods.isAnyMouseButtonDown()); // The event has to be a drag event!

    if (componentToDrag != nullptr)
        mouseDownWithinTarget = e.getEventRelativeTo (componentToDrag).getMouseDownPosition();
}

void ComponentDragger::dragComponent (Component* const componentToDrag, const MouseEvent& e,
                                      ComponentBoundsConstrainer* const constrainer)
{
    jassert (componentToDrag != nullptr);
    jassert (e.mods.isAnyMouseButtonDown()); // The event has to be a drag event!

    if (componentToDrag != nullptr)
    {
       #if JUCE_WINDOWS
        // [Y2Kmeter patch] A dragged desktop window can straddle overlapping
        // logical displays. Keep the grab point in the HWND's client space.
        if (componentToDrag->isOnDesktop() && constrainer == nullptr && e.source.isMouse())
        {
            const auto hwnd = static_cast<HWND> (componentToDrag->getWindowHandle());
            if (hwnd != nullptr && isPerMonitorDPIAwareWindow (hwnd)
                && (GetWindowLongPtrW (hwnd, GWL_STYLE) & WS_CHILD) == 0)
            {
                const auto scale = (float) (componentToDrag->getPeer()->getPlatformScaleFactor()
                                            * Desktop::getInstance().getGlobalScaleFactor());
                POINT cursor {};
                if (! GetCursorPos (&cursor))
                {
                    const auto pos = (e.getEventRelativeTo (componentToDrag).position * scale).roundToInt();
                    cursor = { pos.x, pos.y };
                    if (! ClientToScreen (hwnd, &cursor))
                        return;
                }
                // SetWindowPos may synchronously generate another drag and
                // WM_DPICHANGED. Never nest moves for the same peer.
                static thread_local HWND movingWindow = nullptr;
                if (movingWindow == hwnd)
                    return;
                const ScopedValueSetter<HWND> moving (movingWindow, hwnd);
                const Component::SafePointer<Component> safe (componentToDrag);
                const auto grip = mouseDownWithinTarget.toFloat();
                const auto moveToCursor = [&] (float clientScale)
                {
                    RECT boundsPx {};
                    POINT client {};
                    if (! GetWindowRect (hwnd, &boundsPx) || ! ClientToScreen (hwnd, &client))
                        return;
                    const auto grab = (grip * clientScale).roundToInt();
                    const auto dx = cursor.x - client.x - grab.x, dy = cursor.y - client.y - grab.y;
                    if (dx != 0 || dy != 0)
                        SetWindowPos (hwnd, nullptr, boundsPx.left + dx, boundsPx.top + dy, 0, 0,
                                      SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
                };
                moveToCursor (scale);
                // Correct the grab point once if the window changed DPI.
                // Re-check lifetime first because the move can run callbacks.
                if (safe != nullptr && safe->isOnDesktop() && safe->getWindowHandle() == hwnd)
                    if (auto* peer = safe->getPeer())
                    {
                        const auto next = (float) (peer->getPlatformScaleFactor()
                                                   * Desktop::getInstance().getGlobalScaleFactor());
                        if (! approximatelyEqual (next, scale))
                            moveToCursor (next);
                    }
                return;
            }
        }
       #endif
        auto bounds = componentToDrag->getBounds();

        // If the component is a window, multiple mouse events can get queued while it's in the same position,
        // so their coordinates become wrong after the first one moves the window, so in that case, we'll use
        // the current mouse position instead of the one that the event contains...
        if (componentToDrag->isOnDesktop())
            bounds += componentToDrag->getLocalPoint (nullptr, e.source.getScreenPosition()).roundToInt() - mouseDownWithinTarget;
        else
            bounds += e.getEventRelativeTo (componentToDrag).getPosition() - mouseDownWithinTarget;

        if (constrainer != nullptr)
            constrainer->setBoundsForComponent (componentToDrag, bounds, false, false, false, false);
        else
            componentToDrag->setBounds (bounds);
    }
}

} // namespace juce
