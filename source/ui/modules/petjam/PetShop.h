#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace y2k::petjam
{
class PetShop final : public juce::Component, private juce::Timer
{
public:
    static constexpr int sceneWidth = 560, sceneHeight = 336;
    static constexpr int petX = 104, petY = 194; // centre of the feet

    PetShop();
    std::function<void()> onClose;
    std::function<void (int)> onBuyOrEquip;
    std::function<void (juce::Graphics&, juce::Rectangle<int>, int)> paintPet;
    void refresh (int coins, int ownedMask, int equipped, int activeSeconds = 0);
    void say (const juce::String&);

    void userTriedToCloseWindow() override;
    bool keyPressed (const juce::KeyPress&) override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    enum Control { none = -1, firstItem = 0, itemCount = 6, confirm = itemCount, closeShop };
    int balance = 0, owned = 1, wearing = 0, selected = 0, roomSeconds = 0;
    int hot = none, pressed = none, tick = 0;
    bool ready = false;
    juce::String message;
    double messageUntil = 0.0;

    bool has (int id) const { return (owned & (1 << id)) != 0; }
    bool canConfirm() const;
    void timerCallback() override;
    int hit (juce::Point<int>) const;
    void fire (int);
    void drawMirror (juce::Graphics&);
    void drawItem (juce::Graphics&, int);
    void drawButton (juce::Graphics&, int, const juce::String&, juce::Colour);
};
}
#endif
