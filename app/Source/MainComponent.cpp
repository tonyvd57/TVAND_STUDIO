#include "MainComponent.h"
#include "ui/Theme.h"

MainComponent::MainComponent()
{
    addAndMakeVisible (transportBar);
    addAndMakeVisible (viewport);
    viewport.setScrollBarsShown (true, true);

    transportBar.onViewChanged = [this] (TransportBar::View v) { showView (v); };
    studio.onSongChanged = [this] { rebuildViews(); };

    rebuildViews();

    setWantsKeyboardFocus (true);
    setSize (1270, 620);
}

MainComponent::~MainComponent()
{
    studio.onSongChanged = nullptr;
    viewport.setViewedComponent (nullptr, false);
}

void MainComponent::rebuildViews()
{
    viewport.setViewedComponent (nullptr, false);
    gridView = std::make_unique<GridView> (studio.getEdit(), studio.getStems(), studio.getLibrary(), studio.getAnalyser());
    tracksView = std::make_unique<TracksView> (studio.getEdit());
    songStrip = std::make_unique<SongStrip> (studio.getEdit());
    addAndMakeVisible (*songStrip);
    gridView->onChopCell = [this] (te::WaveAudioClip& clip) { songStrip->loadCell (clip); };

    stemStatus = std::make_unique<StemStatusBar> (studio.getStems(), "Couldn't extract stems");
    stemStatus->onShowOrHide = [this] { resized(); };
    addChildComponent (*stemStatus);

    analysisStatus = nullptr;   // the analyser outlives the song, and the old bar would clear the new one's onError
    analysisStatus = std::make_unique<StemStatusBar> (studio.getAnalyser(), "Couldn't analyse");
    analysisStatus->onShowOrHide = [this] { resized(); };
    addChildComponent (*analysisStatus);
    analysisStatus->setVisible (studio.getAnalyser().isBusy());

    showView (transportBar.getView());
}

void MainComponent::showView (TransportBar::View v)
{
    transportBar.setView (v);

    if (v == TransportBar::View::grid)
        viewport.setViewedComponent (gridView.get(), false);
    else
        viewport.setViewedComponent (tracksView.get(), false);

    resized();
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::tabKey)
    {
        showView (transportBar.getView() == TransportBar::View::grid ? TransportBar::View::tracks
                                                                     : TransportBar::View::grid);
        return true;
    }

    if (key == juce::KeyPress::spaceKey)
    {
        transportBar.togglePlay();
        return true;
    }

    return false;
}

void MainComponent::resized()
{
    auto r = getLocalBounds();
    transportBar.setBounds (r.removeFromTop (50));

    if (songStrip != nullptr)
        songStrip->setBounds (r.removeFromBottom (SongStrip::preferredHeight));

    for (auto* bar : { stemStatus.get(), analysisStatus.get() })
        if (bar != nullptr && bar->isVisible())
            bar->setBounds (r.removeFromBottom (StemStatusBar::preferredHeight));

    viewport.setBounds (r);

    // The tracks view fills the width; the grid keeps its cell size and scrolls.
    if (tracksView != nullptr && viewport.getViewedComponent() == tracksView.get())
        tracksView->setSize (juce::jmax (600, viewport.getMaximumVisibleWidth()),
                             juce::jmax (tracksView->getPreferredBounds().getHeight(), viewport.getMaximumVisibleHeight()));
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
}
