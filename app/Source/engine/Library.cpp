#include "Library.h"
#include "ClipLoader.h"
#include "SongChopper.h"

//==============================================================================
/** Text as a YAML value. Always in quotes, so that "Yes" or "Folk, World" stays text. */
static juce::String quote (const juce::String& text)
{
    return "'" + text.replaceCharacters ("\r\n", "  ").replace ("'", "''") + "'";
}

static juce::String unquote (const juce::String& value)
{
    const auto v = value.trim();

    if (v.length() >= 2 && v.startsWithChar ('\'') && v.endsWithChar ('\''))
        return v.substring (1, v.length() - 1).replace ("''", "'");

    if (v.length() >= 2 && v.startsWithChar ('"') && v.endsWithChar ('"'))
    {
        const auto inside = v.substring (1, v.length() - 1);
        juce::String result;

        for (auto p = inside.getCharPointer(); ! p.isEmpty();)
        {
            auto c = p.getAndAdvance();

            if (c == '\\' && ! p.isEmpty())
                c = p.getAndAdvance();

            result += c;
        }

        return result;
    }

    return v;
}

/** The items of a list on one line, "[a, 'b, c']". */
static juce::StringArray splitInlineList (const juce::String& text)
{
    juce::StringArray items;
    items.addTokens (text, ",", "'\"");

    for (auto& item : items)
        item = unquote (item);

    items.removeEmptyStrings();
    return items;
}

NoteProperties::NoteProperties (const juce::String& note)
{
    auto lines = juce::StringArray::fromLines (note);

    if (lines.isEmpty() || lines[0].trimEnd() != "---")
    {
        body = note;
        return;
    }

    int end = 1;

    while (end < lines.size() && lines[end].trimEnd() != "---")
        ++end;

    if (end == lines.size())
    {
        body = note;
        return;
    }

    for (int i = 1; i < end; ++i)
    {
        const auto& line = lines[i];
        const bool startsProperty = line.isNotEmpty() && ! juce::String (" \t-#").containsChar (line[0]) && line.containsChar (':');

        if (startsProperty)
            properties.push_back ({ unquote (line.upToFirstOccurrenceOf (":", false, false)), { line } });
        else if (properties.empty())
            properties.push_back ({ {}, { line } });
        else
            properties.back().lines.add (line);
    }

    lines.removeRange (0, end + 1);
    body = lines.joinIntoString ("\n");
}

const NoteProperties::Property* NoteProperties::find (const juce::String& key) const
{
    for (auto& p : properties)
        if (p.key == key)
            return &p;

    return nullptr;
}

bool NoteProperties::has (const juce::String& key) const
{
    return find (key) != nullptr;
}

juce::StringArray NoteProperties::getList (const juce::String& key) const
{
    auto p = find (key);

    if (p == nullptr)
        return {};

    const auto value = p->lines[0].fromFirstOccurrenceOf (":", false, false).trim();

    if (value.startsWithChar ('[') && value.endsWithChar (']'))
        return splitInlineList (value.substring (1, value.length() - 1));

    juce::StringArray items;

    if (value.isNotEmpty())
        items.add (unquote (value));

    for (int i = 1; i < p->lines.size(); ++i)
        if (const auto line = p->lines[i].trim(); line.startsWith ("- "))
            items.add (unquote (line.substring (2)));

    items.removeEmptyStrings();
    return items;
}

juce::String NoteProperties::get (const juce::String& key) const
{
    return getList (key).joinIntoString (", ");
}

void NoteProperties::setLines (const juce::String& key, const juce::StringArray& lines)
{
    if (auto p = const_cast<Property*> (find (key)))
        p->lines = lines;
    else
        properties.push_back ({ key, lines });
}

void NoteProperties::set (const juce::String& key, const juce::String& text)
{
    setLines (key, { key + ": " + quote (text) });
}

void NoteProperties::set (const juce::String& key, double number, int decimals)
{
    setLines (key, { key + ": " + (decimals == 0 ? juce::String (juce::roundToInt (number)) : juce::String (number, decimals)) });
}

void NoteProperties::set (const juce::String& key, const juce::StringArray& list)
{
    juce::StringArray lines { key + (list.isEmpty() ? ": []" : ":") };

    for (auto& item : list)
        lines.add ("  - " + quote (item));

    setLines (key, lines);
}

juce::String NoteProperties::toString() const
{
    juce::StringArray lines { "---" };

    for (auto& p : properties)
        lines.addArray (p.lines);

    lines.add ("---");
    return lines.joinIntoString ("\n") + "\n" + body;
}

//==============================================================================
static const char* const startHereText = R"(This folder is the library of TVAND Studio. Every cell that you analyse in the app gets a note in **Cells**, with its loop score, instruments and genre as properties, and a copy of its audio in **Audio**.

- Open **All cells** for a table of everything. Click a column's name to sort, or use Filter.
- Change any property when you don't agree with it. The app uses your version, and keeps it when the cell is analysed again. The properties that start with "ai_" are what the analysis said, so leave those alone.
- Write whatever you like below the properties.
- To take a cell out of the library, delete its note, and its audio too if you want the space back.

To search in Obsidian, type for example `[genre:Rock] [instruments:Guitar]` in the search box.
)";

static const char* const tableText = R"(filters:
  and:
    - file.inFolder("Cells")
properties:
  file.name:
    displayName: Cell
  note.loop_score:
    displayName: Loop score
  note.loop_notes:
    displayName: Why not higher
views:
  - type: table
    name: All cells
    order:
      - file.name
      - loop_score
      - instruments
      - genre
      - styles
      - bpm
      - bars
      - loop_notes
      - song
    sort:
      - property: loop_score
        direction: DESC
  - type: table
    name: Good loops
    filters: 'loop_score >= 4'
    order:
      - file.name
      - loop_score
      - instruments
      - genre
      - styles
      - bpm
      - bars
      - loop_notes
      - song
)";

Library::Library (const juce::File& f)
    : folder (f)
{
    refresh();
    startTimer (500);
}

void Library::timerCallback()
{
    const bool inFront = juce::Process::isForegroundProcess();

    if (inFront && ! wasInFront)
        refresh();

    wasInFront = inFront;
}

juce::String Library::getKey (const Part& part)
{
    // To the hundredth of a second: the same cell doesn't always come out the same to the last
    // digit. The offset keeps common times such as 0.625 s away from the edge of the rounding.
    auto hundredths = [] (double seconds) { return juce::String (juce::roundToInt (seconds * 100.0 + 0.137)); };

    return part.file.getFullPathName() + "|" + hundredths (part.startSeconds) + "|" + hundredths (part.lengthSeconds);
}

Library::Part Library::getPart (te::WaveAudioClip& clip)
{
    const double secondsPerBeat = 60.0 / juce::jmax (1.0, cliploader::getSourceBpm (clip));
    const auto range = clip.getLoopRangeBeats();

    return { clip.getSourceFileReference().getFile(),
             range.getStart().inBeats() * secondsPerBeat,
             range.getLength().inBeats() * secondsPerBeat };
}

const Library::Entry* Library::find (const Part& part) const
{
    const auto found = byAudio.find (getKey (part));
    return found != byAudio.end() ? &entries[found->second] : nullptr;
}

std::vector<Library::Entry> Library::search (const juce::String& text, int minimumScore) const
{
    const auto words = juce::StringArray::fromTokens (text, " ,", {});
    std::vector<Entry> found;

    for (auto& e : entries)
    {
        const auto everything = juce::StringArray { e.name, e.instruments.joinIntoString (" "), e.genre,
                                                    e.styles.joinIntoString (" "), e.song }.joinIntoString (" ");

        if (e.loopScore >= minimumScore
             && std::all_of (words.begin(), words.end(), [&] (auto& word) { return everything.containsIgnoreCase (word); }))
            found.push_back (e);
    }

    std::stable_sort (found.begin(), found.end(), [] (auto& a, auto& b)
    {
        return a.loopScore != b.loopScore ? a.loopScore > b.loopScore
                                          : a.name.compareNatural (b.name) < 0;
    });

    return found;
}

std::optional<Library::Entry> Library::read (const juce::File& note) const
{
    const NoteProperties p (note.loadFileAsString());

    if (! p.has ("source") || ! p.has ("source_length"))
        return {};      // a note of the user's own

    Entry e;
    e.note = note;
    e.name = note.getFileNameWithoutExtension();

    if (const auto path = p.get ("source"); juce::File::isAbsolutePath (path))
        e.source.file = juce::File (path);

    e.source.startSeconds = p.get ("source_start").getDoubleValue();
    e.source.lengthSeconds = p.get ("source_length").getDoubleValue();
    e.beats = p.get ("beats").getDoubleValue();
    e.song = p.get ("song");
    e.loopScore = juce::jlimit (0, 5, p.get ("loop_score").getIntValue());
    e.loopNotes = p.getList ("loop_notes");
    e.instruments = p.getList ("instruments");
    e.genre = p.get ("genre");
    e.styles = p.getList ("styles");

    if (const auto name = p.get ("audio"); name.isNotEmpty())
        e.audio = folder.getChildFile ("Audio").getChildFile (juce::File::createLegalFileName (name));

    return e;
}

void Library::indexEntries()
{
    byAudio.clear();

    for (size_t i = 0; i < entries.size(); ++i)
    {
        byAudio.emplace (getKey (entries[i].source), i);

        // A cell that was loaded from the library may play the copy
        if (entries[i].audio != juce::File())
            byAudio.emplace (getKey ({ entries[i].audio, 0.0, entries[i].source.lengthSeconds }), i);
    }
}

void Library::refresh()
{
    std::map<juce::String, juce::Time> found;
    bool changed = false;

    for (const auto& item : juce::RangedDirectoryIterator (folder.getChildFile ("Cells"), true, "*.md"))
    {
        const auto path = item.getFile().getFullPathName();
        const auto time = item.getModificationTime();
        found[path] = time;

        if (const auto known = readAt.find (path); known != readAt.end() && known->second == time)
            continue;

        changed = true;
        std::erase_if (entries, [&] (auto& e) { return e.note == item.getFile(); });

        if (auto entry = read (item.getFile()))
            entries.push_back (*entry);
    }

    changed = std::erase_if (entries, [&] (auto& e) { return found.count (e.note.getFullPathName()) == 0; }) > 0 || changed;
    readAt = std::move (found);

    if (changed)
    {
        indexEntries();
        sendChangeMessage();
    }
}

/** A name that works as a file and in an Obsidian link. */
static juce::String makeNoteName (const juce::String& name)
{
    const auto legal = juce::File::createLegalFileName (name.removeCharacters ("[]#^|")).trim().trimCharactersAtStart (".");
    return legal.isEmpty() ? "Cell" : legal.substring (0, 80).trim();
}

juce::Result Library::add (Entry e, const juce::File& audioCopy)
{
    const auto cells = folder.getChildFile ("Cells"), audio = folder.getChildFile ("Audio");

    if (! cells.createDirectory() || ! audio.createDirectory())
        return juce::Result::fail ("Couldn't create " + cells.getFullPathName());

    if (const auto f = folder.getChildFile ("Start here.md"); ! f.existsAsFile())
        f.replaceWithText (startHereText, false, false, "\n");

    if (const auto f = folder.getChildFile ("All cells.base"); ! f.existsAsFile())
        f.replaceWithText (tableText, false, false, "\n");

    refresh();
    const auto existing = find (e.source);
    const bool isNew = existing == nullptr;

    if (isNew)
    {
        e.note = cells.getNonexistentChildFile (makeNoteName (e.name), ".md", false);

        if (audioCopy != juce::File())
            e.audio = audio.getNonexistentChildFile (e.note.getFileNameWithoutExtension(), audioCopy.getFileExtension(), false);
    }
    else
    {
        e.note = existing->note;
        e.audio = existing->audio;
        e.source = existing->source;    // the original, when this cell played the copy
    }

    NoteProperties p (isNew ? juce::String() : e.note.loadFileAsString());

    // The user's own version of a property wins over a new analysis. It is the user's
    // when it isn't what the analysis said last time.
    auto update = [&p] (const juce::String& key, const auto& value, auto... decimals)
    {
        const auto aiKey = "ai_" + key;
        const bool changedByUser = p.has (aiKey) && p.getList (key) != p.getList (aiKey);

        if (! changedByUser)
            p.set (key, value, decimals...);
    };

    auto remember = [&p] (const juce::String& key, const auto& value, auto... decimals) { p.set ("ai_" + key, value, decimals...); };

    update ("loop_score", (double) e.loopScore, 0);
    update ("instruments", e.instruments);
    update ("genre", e.genre);
    update ("styles", e.styles);
    p.set ("loop_notes", e.loopNotes);
    p.set ("bpm", e.getBpm(), 1);
    p.set ("beats", e.beats, 3);
    p.set ("bars", e.beats / 4.0, 2);
    p.set ("seconds", e.source.lengthSeconds, 1);
    p.set ("song", e.song);
    p.set ("source", e.source.file.getFullPathName());
    p.set ("source_start", e.source.startSeconds, 5);
    p.set ("source_length", e.source.lengthSeconds, 5);

    if (isNew)
    {
        p.set ("audio", e.audio != juce::File() ? e.audio.getFileName() : juce::String());
        p.set ("added", juce::Time::getCurrentTime().formatted ("%Y-%m-%d"));
    }

    // Below the rest, because they are only for the app
    remember ("loop_score", (double) e.loopScore, 0);
    remember ("instruments", e.instruments);
    remember ("genre", e.genre);
    remember ("styles", e.styles);

    if (isNew)
    {
        p.body = e.audio != juce::File() ? "\n![[Audio/" + e.audio.getFileName() + "]]\n" : juce::String ("\n");

        if (e.audio != juce::File() && ! audioCopy.moveFileTo (e.audio))
            return juce::Result::fail ("Couldn't write " + e.audio.getFullPathName());
    }

    if (! e.note.replaceWithText (p.toString(), false, false, "\n"))
        return juce::Result::fail ("Couldn't write " + e.note.getFullPathName());

    // Two changes within the resolution of the file times would otherwise look like one
    readAt.erase (e.note.getFullPathName());
    refresh();
    return juce::Result::ok();
}

te::WaveAudioClip::Ptr Library::load (const Entry& e, te::ClipSlot& slot)
{
    // The original goes first: it has the audio around the cell, which the time-stretcher
    // needs for a clean start. The copy is there for when the original has moved.
    const bool useOriginal = e.source.file.existsAsFile();
    const double start = useOriginal ? e.source.startSeconds : 0.0;

    chopper::Plan plan;
    plan.file = useOriginal ? e.source.file : e.audio;

    if (e.beats <= 0.0 || ! plan.file.existsAsFile() || ! chopper::preparePlan (slot.edit.engine, plan))
        return nullptr;

    auto clip = chopper::insertSection (slot, plan, { start, start + e.source.lengthSeconds, e.beats }, 0);

    if (clip != nullptr)
        clip->setName (e.name);

    return clip;
}
