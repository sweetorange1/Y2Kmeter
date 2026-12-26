#pragma once

#include "TitlePlayback.h"
#include <array>

class ModuleWorkspace;

// The editor owns the draggable background, brand and native window controls.
// This transparent child only takes input inside the tools and the transport key.
class WindowTools final : public juce::Component, private juce::Timer
{
public:
    enum Action { appearance, backdrop, stick, wallpaper, focus, settings, view, count };
    explicit WindowTools (ModuleWorkspace&);
    ~WindowTools() override;

    // Query at the start of a transition, on the message thread.
    static bool prefersReducedMotion();
    void arrange (int brandStartX, int windowControlX, int dockedEdge, bool narrow, bool pinned);
    juce::Component& anchor (Action) const;
    juce::Rectangle<int> brandArea() const { return { 0, 0, brandEnd, getHeight() }; }
    bool showName() const { return nameVisible; }
    bool showUrl() const { return urlVisible; }
    int afterSong() const { return transport.isVisible() ? transport.getRight() : brandEnd; }
    int toolsStart() const { return firstTool; }

    TitlePlayback transport;
    std::function<void()> minimise, togglePin;
    std::function<void(int)> dock;
private:
    class Tool;
    class Caption;
    friend struct WindowToolsMotionTest;
    ModuleWorkspace& workspace;
    std::array<std::unique_ptr<Tool>, count> buttons;
    std::unique_ptr<Caption> caption;
    // Only the ink inside a key animates. Target rectangles never depend on time.
    std::array<float, count> amount {}, origin {};
    Action pending = count, revealed = count, keyboard = count, touch = count;
    double due = 0., transitionStart = 0.;
    bool moving = false;
    juce::Component::SafePointer<juce::Component> keyboardHost;
    juce::Point<int> pointerAtFocus;
    void mouseMove (const juce::MouseEvent&) override;
    void endKeyboardReveal();
    void point (Action, double now, bool isTouch = false);
    void focusKey (Action);
    void advance (double now, bool reduced);
    void updateCaption();
    void wake (double now);
    void timerCallback() override;
    void visibilityChanged() override;
    void resetMotion();
    Action adjacent (Action, int direction) const;
    // Only glyph metrics are stable while the editor is being resized.
    struct LabelMetrics
    {
        juce::uint32 fonts = 0, language = 0;
        float scale = 0.f;
        int dock = -1, background = 0;
        int nameWidth = 0, urlWidth = 0, full = 0;
        std::array<int, count> widths {};
    } labels;
    int edge = -1, brandEnd = 0, firstTool = 0;
    bool nameVisible = true, urlVisible = true, tiny = false, pin = false;
    void activate (Action);
    void choose (Action);
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WindowTools)
};
