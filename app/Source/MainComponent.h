#pragma once

#include <JuceHeader.h>
#include "engine/StudioEngine.h"
#include "ui/TransportBar.h"
#include "ui/live/GridView.h"
#include "ui/live/TracksView.h"
#include "ui/live/SongStrip.h"
#include "ui/live/StemStatusBar.h"

/**
    The main window's content: the transport bar on top and, below it, the
    Live grid or the tracks view of the open song. Tab switches between the
    two without stopping playback, Space starts and stops the transport.
    Along the bottom, the song strip chops a whole recording into cells
    at its bar lines.
*/
class MainComponent : public juce::Component
{
public:
    MainComponent();
    ~MainComponent() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    StudioEngine studio;
    TransportBar transportBar { studio };
    juce::Viewport viewport;
    std::unique_ptr<GridView> gridView;
    std::unique_ptr<TracksView> tracksView;
    std::unique_ptr<SongStrip> songStrip;
    std::unique_ptr<StemStatusBar> stemStatus, analysisStatus;
    juce::TooltipWindow tooltips { this };

    void rebuildViews();
    void showView (TransportBar::View);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};
