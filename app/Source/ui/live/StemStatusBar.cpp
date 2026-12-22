#include "StemStatusBar.h"
#include "ui/Theme.h"

StemStatusBar::StemStatusBar (BackgroundWork& w, const juce::String& errorTitle)
    : work (w)
{
    addAndMakeVisible (cancelButton);
    cancelButton.onClick = [this] { work.cancel(); };

    work.addChangeListener (this);
    work.onError = [errorTitle] (const juce::String& message)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, errorTitle, message);
    };
}

StemStatusBar::~StemStatusBar()
{
    work.onError = nullptr;
    work.removeChangeListener (this);
}

void StemStatusBar::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (isVisible() != work.isBusy())
    {
        setVisible (work.isBusy());

        if (onShowOrHide)
            onShowOrHide();
    }

    repaint();
}

void StemStatusBar::resized()
{
    cancelButton.setBounds (getLocalBounds().reduced (8, 3).removeFromRight (70));
}

void StemStatusBar::paint (juce::Graphics& g)
{
    g.fillAll (theme::panelLight);

    auto r = getLocalBounds().reduced (8, 3).withTrimmedRight (80);
    auto bar = r.removeFromRight (200).toFloat().withSizeKeepingCentre (200.0f, 6.0f);

    g.setColour (theme::outline);
    g.fillRoundedRectangle (bar, 3.0f);
    g.setColour (theme::accent);
    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) juce::jlimit (0.0, 1.0, work.getProgress())), 3.0f);

    g.setColour (theme::text);
    g.setFont (12.5f);
    g.drawText (work.getStatusText(), r.withTrimmedRight (12), juce::Justification::centredLeft);
}
