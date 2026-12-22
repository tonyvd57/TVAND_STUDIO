#include "LibrarySearch.h"
#include "ui/Theme.h"

void LibrarySearch::show (Library& library, std::function<void (const Library::Entry&)> onPick)
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new LibrarySearch (library, std::move (onPick)));
    o.dialogTitle = "Search library";
    o.dialogBackgroundColour = theme::panel;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}

LibrarySearch::LibrarySearch (Library& l, std::function<void (const Library::Entry&)> p)
    : library (l), onPick (std::move (p))
{
    addAndMakeVisible (searchBox);
    searchBox.setTextToShowWhenEmpty ("Instrument, genre, name...  for example: guitar rock", theme::textDim);
    searchBox.onTextChange = [this] { update(); };
    searchBox.onReturnKey = [this] { pick (juce::jmax (0, table.getSelectedRow())); };

    addAndMakeVisible (scoreBox);
    scoreBox.addItem ("Any loop score", 1);

    for (int score : { 2, 3, 4 })
        scoreBox.addItem ("Score " + juce::String (score) + " or more", score);

    scoreBox.addItem ("Score 5", 5);
    scoreBox.setSelectedId (1, juce::dontSendNotification);
    scoreBox.onChange = [this] { update(); };

    addAndMakeVisible (table);
    table.setColour (juce::ListBox::backgroundColourId, theme::background);
    table.setRowHeight (24);
    auto& header = table.getHeader();
    header.setColour (juce::TableHeaderComponent::backgroundColourId, theme::panelLight);
    header.setColour (juce::TableHeaderComponent::textColourId, theme::text);
    header.setColour (juce::TableHeaderComponent::outlineColourId, theme::outline);
    header.addColumn ("Cell", nameColumn, 220);
    header.addColumn ("Loop", scoreColumn, 70);
    header.addColumn ("Instruments", instrumentsColumn, 190);
    header.addColumn ("Genre", genreColumn, 210);
    header.addColumn ("BPM", bpmColumn, 55);
    header.addColumn ("Bars", barsColumn, 50);

    addAndMakeVisible (countLabel);
    countLabel.setColour (juce::Label::textColourId, theme::textDim);

    addAndMakeVisible (loadButton);
    loadButton.onClick = [this] { pick (table.getSelectedRow()); };

    addAndMakeVisible (folderButton);
    folderButton.setTooltip ("The folder that you can open as a vault in Obsidian");
    folderButton.onClick = [this]
    {
        library.getFolder().createDirectory();
        library.getFolder().startAsProcess();
    };

    library.refresh();
    library.addChangeListener (this);
    update();
    setSize (830, 440);
}

LibrarySearch::~LibrarySearch()
{
    library.removeChangeListener (this);
}

void LibrarySearch::visibilityChanged()
{
    if (isShowing())
        searchBox.grabKeyboardFocus();
}

void LibrarySearch::update()
{
    results = library.search (searchBox.getText(), scoreBox.getSelectedId() > 1 ? scoreBox.getSelectedId() : 0);

    if (const int column = table.getHeader().getSortColumnId(); column != 0)
    {
        const bool forwards = table.getHeader().isSortedForwards();

        std::stable_sort (results.begin(), results.end(), [column, forwards] (auto& a, auto& b)
        {
            const int order = getText (a, column).compareNatural (getText (b, column));
            return forwards ? order < 0 : order > 0;
        });
    }

    const auto total = (int) library.getEntries().size();
    countLabel.setText (total == 0 ? juce::String ("The library is empty. Right-click a cell and choose \"Analyse this cell\" to add it.")
                                   : juce::String ((int) results.size()) + " of " + juce::String (total) + (total == 1 ? " cell" : " cells"),
                        juce::dontSendNotification);
    table.deselectAllRows();
    table.updateContent();
    table.repaint();
    selectedRowsChanged (-1);
}

void LibrarySearch::pick (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) results.size()))
        return;

    const auto entry = results[(size_t) row];
    const auto callback = onPick;

    if (auto window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0);     // deletes this a moment later

    callback (entry);
}

juce::String LibrarySearch::getText (const Library::Entry& e, int column)
{
    switch (column)
    {
        case nameColumn:            return e.name;
        case scoreColumn:           return e.loopScore > 0 ? juce::String (e.loopScore) + " / 5" : juce::String ("-");
        case instrumentsColumn:     return e.instruments.joinIntoString (", ");
        case genreColumn:           return e.genre + (e.styles.isEmpty() ? juce::String() : ": " + e.styles.joinIntoString (", "));
        case bpmColumn:             return juce::String (e.getBpm(), 1);
        case barsColumn:            return juce::String (juce::roundToInt (e.beats / 4.0 * 100.0) / 100.0);
        default:                    return {};
    }
}

void LibrarySearch::paintRowBackground (juce::Graphics& g, int row, int, int, bool selected)
{
    g.fillAll (selected ? theme::accent.withAlpha (0.45f) : row % 2 == 0 ? theme::background : theme::panel);
}

void LibrarySearch::paintCell (juce::Graphics& g, int row, int column, int width, int height, bool)
{
    if (! juce::isPositiveAndBelow (row, (int) results.size()))
        return;

    g.setColour (column == nameColumn ? theme::text : theme::text.withAlpha (0.8f));
    g.setFont (13.0f);
    g.drawText (getText (results[(size_t) row], column), 6, 0, width - 10, height, juce::Justification::centredLeft);
}

juce::String LibrarySearch::getCellTooltip (int row, int column)
{
    if (! juce::isPositiveAndBelow (row, (int) results.size()))
        return {};

    const auto& e = results[(size_t) row];
    return column == scoreColumn ? e.loopNotes.joinIntoString (". ") : getText (e, column);
}

void LibrarySearch::cellDoubleClicked (int row, int, const juce::MouseEvent&)
{
    pick (row);
}

void LibrarySearch::selectedRowsChanged (int)
{
    loadButton.setEnabled (table.getSelectedRow() >= 0);
}

void LibrarySearch::sortOrderChanged (int, bool)
{
    update();
}

void LibrarySearch::resized()
{
    auto r = getLocalBounds().reduced (10);
    auto top = r.removeFromTop (28);
    scoreBox.setBounds (top.removeFromRight (150));
    top.removeFromRight (8);
    searchBox.setBounds (top);
    r.removeFromTop (8);

    auto bottom = r.removeFromBottom (28);
    loadButton.setBounds (bottom.removeFromRight (120));
    bottom.removeFromRight (8);
    folderButton.setBounds (bottom.removeFromRight (150));
    countLabel.setBounds (bottom);
    r.removeFromBottom (8);
    table.setBounds (r);
}

void LibrarySearch::paint (juce::Graphics& g)
{
    g.fillAll (theme::panel);
}
