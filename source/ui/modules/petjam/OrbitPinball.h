#pragma once
#if defined(Y2K_PETJAM_INTEGRATED)
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>
#include <memory>

namespace y2k::petjam
{
enum class PilotPose;
class OrbitPinball final : public juce::Component
{
public:
    static constexpr int sceneWidth = 1240, sceneHeight = 896, petX = 1057, petY = 262;
    static juce::Point<int> scenePoint (juce::Point<int> p, int width, int height) noexcept
    {
        if (p.x < 0 || p.y < 0 || p.x >= width || p.y >= height) return {-1,-1};
        return {int (juce::int64 (p.x) * sceneWidth / width),
                int (juce::int64 (p.y) * sceneHeight / height)};
    }
    OrbitPinball();
    ~OrbitPinball() override;

    std::function<void()> onClose;
    std::function<juce::Image(PilotPose)> pilotFrame;
    std::function<void (int)> onFinish;
    std::function<void (juce::String)> onTestFrame;
    int coins = 0, earned = 0;
    bool pilotCelebrating() const noexcept;
    void tick (double dt);
    juce::String selfTest();

    void paint (juce::Graphics&) override;
    void userTriedToCloseWindow() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool isKeyDown) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void focusLost (FocusChangeType) override;

private:
    struct Table;
    std::unique_ptr<Table> table;
    juce::Image backdrop, lastPilot;
    juce::Rectangle<int> pilotPixels;
    void togglePause();
    void readKeys();
};
}
#endif
