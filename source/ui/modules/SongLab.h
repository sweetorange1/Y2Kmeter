#pragma once
#include "source/ui/modules/LabPanel.h"
#include "source/analysis/SongLabDSP.h"
#include <map>

// The four views use the same sample-clock descriptors. Each instance is
// independently configurable and may hold a local file while input continues.
class SongLab final : public LabPanel, public juce::FileDragAndDropTarget
{
public:
    SongLab (ModuleType, AnalyserHub&);
    ~SongLab() override;
    void buildParamDefs (std::vector<ParamDef>&) const override;
    double getParamValue (const juce::String&) const override;
    void setParamValue (const juce::String&, double) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
protected:
    void processLab (const LabBlock&) override;
    void paintContent (juce::Graphics&, juce::Rectangle<int>) override;
    juce::Rectangle<int> getChromaKeyCanvas() override { return getContentBounds(); }

private:
    using Rect = juce::Rectangle<int>;
    using Analysis = y2k::songlab::Stream;
    using Marks = std::vector<double>;
    using Profile = y2k::songlab::Fingerprint;
    struct Job;
    enum class Action { file, live, reset, png, mark, listen, downbeat, clearOrigin };
    struct Button { Rect rect; Action action; };
    std::vector<Button> buttons;
    std::map<juce::String, double> values;
    std::unique_ptr<juce::FileChooser> chooser;
    std::shared_ptr<Job> job;
    std::unique_ptr<juce::ThreadPool> workers;
    Analysis live;
    std::unique_ptr<Analysis> imported;
    std::vector<y2k::songlab::Section> sections;
    Marks fileMarks, liveMarks;
    juce::File inputFile;
    int64_t fileSize = 0, modifiedMs = 0;
    juce::String status;
    double statusUntil = 0, sectionTime = -1, profileTime = -1;
    double hostBpm = 0, hostOrigin = 0, tapped = 0;
    int hostBeats = 4, hostDen = 4;
    bool fixedOrigin = false;
    int64_t firstSample = -1;
    Profile profile;
    Rect plot;
    juce::Point<int> pointer { -1, -1 };
    double shownFrom = 0, shownTo = 0, selected = -1;

    Analysis& current();
    bool reviewing() const;
    double position() const;
    Marks& marks();
    Analysis fresh (double) const;
    void invalidate();
    void notice (const juce::String&);
    void perform (Action);
    void importFile (const juce::File&);
    void listen();
    void changeMark (double);
    void storeMarks (bool read);
    void exportImage();
    void drawMap (juce::Graphics&, Rect);
    void drawDna (juce::Graphics&, Rect, const Profile&, bool);
    void drawGroove (juce::Graphics&, Rect);
    void drawField (juce::Graphics&, Rect);
    void refreshProfile();
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SongLab)
};
