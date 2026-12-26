#pragma once

#include "TitlePlayback.h"
#include <array>

class ModuleWorkspace;

// The editor owns the draggable background, brand and native window controls.
// This transparent child only takes input inside the tools and the transport key.
class WindowTools final : public juce::Component
{
public:
    enum Action { appearance, backdrop, stick, wallpaper, focus, settings, view, count };
    explicit WindowTools (ModuleWorkspace&);
    ~WindowTools() override;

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
    ModuleWorkspace& workspace;
    std::array<std::unique_ptr<Tool>, count> buttons;
    int edge = -1, brandEnd = 0, firstTool = 0;
    bool nameVisible = true, urlVisible = true, tiny = false, pin = false;
    void activate (Action, bool secondary = false);
    void choose (Action);
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WindowTools)
};
