#pragma once

#include <JuceHeader.h>
#include "engine/Library.h"

/** Searches the library and puts the cell that the user picks into a slot of
    the grid. Opens in a window of its own; the song can go on playing. */
class LibrarySearch : public juce::Component,
                      private juce::TableListBoxModel,
                      private juce::ChangeListener
{
public:
    /** Opens the window. onPick is called with the chosen entry. */
    static void show (Library&, std::function<void (const Library::Entry&)> onPick);

    LibrarySearch (Library&, std::function<void (const Library::Entry&)>);
    ~LibrarySearch() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

private:
    enum Column { nameColumn = 1, scoreColumn, instrumentsColumn, genreColumn, bpmColumn, barsColumn };

    Library& library;
    std::function<void (const Library::Entry&)> onPick;
    std::vector<Library::Entry> results;

    juce::TextEditor searchBox;
    juce::ComboBox scoreBox;
    juce::TableListBox table { {}, this };
    juce::Label countLabel;
    juce::TextButton loadButton { "Load into cell" }, folderButton { "Open library folder" };

    void update();
    void pick (int row);
    static juce::String getText (const Library::Entry&, int column);

    int getNumRows() override                                   { return (int) results.size(); }
    void paintRowBackground (juce::Graphics&, int row, int width, int height, bool selected) override;
    void paintCell (juce::Graphics&, int row, int column, int width, int height, bool selected) override;
    void cellDoubleClicked (int row, int column, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override                    { pick (row); }
    void selectedRowsChanged (int) override;
    void sortOrderChanged (int column, bool forwards) override;
    juce::String getCellTooltip (int row, int column) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override     { update(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LibrarySearch)
};
