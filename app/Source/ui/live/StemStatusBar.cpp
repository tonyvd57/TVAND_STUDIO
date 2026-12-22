#include "StemStatusBar.h"
#include "ui/Theme.h"

StemStatusBar::StemStatusBar (StemExtractor& e)
    : extractor (e)
{
    addAndMakeVisible (cancelButton);
    cancelButton.onClick = [this] { extractor.cancel(); };

    extractor.addChangeListener (this);
    extractor.onError = [] (const juce::String& message)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Couldn't extract stems", message);
    };
}

StemStatusBar::~StemStatusBar()
{
    extractor.onError = nullptr;
    extractor.removeChangeListener (this);
}

void StemStatusBar::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (isVisible() != extractor.isBusy())
    {
        setVisible (extractor.isBusy());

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
    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) juce::jlimit (0.0, 1.0, extractor.getProgress())), 3.0f);

    g.setColour (theme::text);
    g.setFont (12.5f);
    g.drawText (extractor.getStatusText(), r.withTrimmedRight (12), juce::Justification::centredLeft);
}
