#pragma once

#include <JuceHeader.h>

/** Colours and sizes shared by the views. */
namespace theme
{
    inline const juce::Colour background   { 0xff1c1c20 };
    inline const juce::Colour panel        { 0xff26262c };
    inline const juce::Colour panelLight   { 0xff33333b };
    inline const juce::Colour outline      { 0xff0f0f12 };
    inline const juce::Colour text         { 0xffe8e8ec };
    inline const juce::Colour textDim      { 0xff9a9aa6 };
    inline const juce::Colour accent       { 0xff4f8cff };

    inline const juce::Colour cellEmpty    { 0xff2a2a31 };
    inline const juce::Colour cellStopped  { 0xff3a3a44 };
    inline const juce::Colour playing      { 0xff46c46a };
    inline const juce::Colour playQueued   { 0xffe9a23b };
    inline const juce::Colour stopQueued   { 0xff5aa0ff };

    inline constexpr int cellWidth         = 124;   ///< One column (scene) of the grid
    inline constexpr int cellHeight        = 52;    ///< One row (track) of the grid
    inline constexpr int trackHeaderWidth  = 150;   ///< Track names down the left
    inline constexpr int columnHeaderHeight = 36;   ///< Column play buttons along the top
    inline constexpr int laneHeight        = 56;

    /** A palette for new tracks, so each gets a recognisable colour. */
    inline juce::Colour trackColour (int index)
    {
        static const juce::Colour palette[] = {
            juce::Colour (0xffe06c75), juce::Colour (0xffd19a66), juce::Colour (0xffe5c07b),
            juce::Colour (0xff98c379), juce::Colour (0xff56b6c2), juce::Colour (0xff61afef),
            juce::Colour (0xffc678dd), juce::Colour (0xffbe5046)
        };

        return palette[juce::jmax (0, index) % (int) std::size (palette)];
    }
}
