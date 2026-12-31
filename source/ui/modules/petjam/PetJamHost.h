#pragma once
#include <functional>
#include <memory>
#include <vector>
class ModulePanel;
class ModuleWorkspace;
enum class ModuleType;
namespace juce { class File; class Component; }
namespace y2k::petjam
{
// Owns no workspace pixels. The player, pet and rooms stay regular modules.
class PetJamHost final
{
public:
    using FindPanels = std::function<std::vector<ModulePanel*>()>;
    using MakePanel = std::function<std::unique_ptr<ModulePanel>(ModuleType)>;
    static std::unique_ptr<ModulePanel> createPet();
    PetJamHost (ModuleWorkspace&, FindPanels, MakePanel);
    // Same session and callbacks, driven by the peerless regression runner.
    PetJamHost (ModuleWorkspace&, FindPanels, const juce::File& testRoot);
    void advanceForTest (double dt);
    void showStorage (juce::Component& anchor);
    juce::Component* storageForTest() const;
    ~PetJamHost();
private:
    struct Session;
    std::unique_ptr<Session> session;
};
}
