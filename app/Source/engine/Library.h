#pragma once

#include <JuceHeader.h>
#include <map>
#include <optional>
#include <vector>

namespace te = tracktion;

/**
    The library: every cell that has been analysed, to search and use again.

    It is a folder of notes that is also an Obsidian vault. A cell is one
    Markdown note in Cells, with its score, instruments, genre and so on as
    properties at the top, and a copy of its audio in Audio. The notes are the
    only store. The app reads them all into memory, so what is changed or added
    in Obsidian counts here too.
*/
class Library : public juce::ChangeBroadcaster,
                private juce::Timer
{
public:
    explicit Library (const juce::File& folder);

    /** A part of an audio file, which is what a cell plays. */
    struct Part
    {
        juce::File file;
        double startSeconds = 0.0, lengthSeconds = 0.0;
    };

    struct Entry
    {
        juce::File note;
        juce::String name;                  ///< The note's name
        Part source;                        ///< Where the audio was cut from
        juce::File audio;                   ///< The library's own copy. Long recordings have none.
        double beats = 0.0;
        juce::String song;                  ///< The song it was in when it was analysed

        int loopScore = 0;                  ///< 1 to 5, or 0 when it isn't known
        juce::StringArray loopNotes;        ///< What took points off
        juce::StringArray instruments;
        juce::String genre;
        juce::StringArray styles;

        double getBpm() const               { return source.lengthSeconds > 0.0 ? beats * 60.0 / source.lengthSeconds : 0.0; }
    };

    const std::vector<Entry>& getEntries() const    { return entries; }

    /** The entry about exactly this audio, if there is one. */
    const Entry* find (const Part&) const;

    /** The entries that have every word of the text somewhere in their name,
        instruments, genre, styles or song, and at least this score. Best first. */
    std::vector<Entry> search (const juce::String& text, int minimumScore) const;

    /** Adds an entry, or updates the one about the same audio. What the user changed
        in a note since the last analysis stays as it is. audioCopy is moved into the
        library; leave it empty for none. */
    juce::Result add (Entry, const juce::File& audioCopy);

    /** Puts an entry into a cell, replacing what was there. */
    static te::WaveAudioClip::Ptr load (const Entry&, te::ClipSlot&);

    /** The part of its file that a clip loops. */
    static Part getPart (te::WaveAudioClip&);

    /** Reads the notes that have changed on disk. Happens by itself when the user
        comes back to the app from another one. */
    void refresh();

    juce::File getFolder() const                    { return folder; }

private:
    const juce::File folder;
    std::vector<Entry> entries;
    std::map<juce::String, juce::Time> readAt;      ///< When each note was last changed, by path
    std::map<juce::String, size_t> byAudio;         ///< Index in entries, by getKey
    bool wasInFront = true;

    static juce::String getKey (const Part&);
    std::optional<Entry> read (const juce::File& note) const;
    void indexEntries();
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Library)
};

/** The properties at the top of a note, between two lines of dashes. Lines that
    the app doesn't know or doesn't change are written back as they were. */
class NoteProperties
{
public:
    /** Splits a note into its properties and the text below them. */
    explicit NoteProperties (const juce::String& note);

    bool has (const juce::String& key) const;
    juce::String get (const juce::String& key) const;
    juce::StringArray getList (const juce::String& key) const;

    void set (const juce::String& key, const juce::String& text);
    void set (const juce::String& key, double number, int decimals);
    void set (const juce::String& key, const juce::StringArray& list);

    juce::String body;

    /** The whole note again. */
    juce::String toString() const;

private:
    struct Property
    {
        juce::String key;
        juce::StringArray lines;        ///< As in the note, the first one starting with the key
    };

    std::vector<Property> properties;

    const Property* find (const juce::String& key) const;
    void setLines (const juce::String& key, const juce::StringArray&);
};
