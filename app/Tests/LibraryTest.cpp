/*
    Checks the library: that a cell becomes a note, that what the user changes in
    a note stays, that searching finds it, and that it loads back into a cell.

    When TVAND_STEMS_PYTHON points to a Python with numpy and onnxruntime in it,
    the real analysis runs too, on a song given on the command line or on a
    generated one.

    Build with -DTVAND_BUILD_TESTS=ON and run TVANDLibraryTest [song.wav bpm].
*/

#include <JuceHeader.h>
#include "engine/ClipLoader.h"
#include "engine/LibraryAnalyser.h"
#include "engine/SongChopper.h"
#include "engine/StemExtractor.h"
#include <cstdio>

namespace te = tracktion;

namespace
{
    int failures = 0;

    struct TestEngineBehaviour : public te::EngineBehaviour
    {
        bool autoInitialiseDeviceManager() override      { return false; }
        bool addSystemAudioIODeviceTypes() override      { return false; }
    };

    void check (const juce::String& what, bool ok)
    {
        std::printf ("%s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
        std::fflush (stdout);
        failures += ok ? 0 : 1;
    }

    /** Eight bars at 120 bpm with a hit on every beat, the first bar silent. */
    void writeSong (const juce::File& file)
    {
        constexpr double rate = 44100.0;
        juce::AudioBuffer<float> a (1, (int) (rate * 16.0));
        a.clear();
        juce::Random random (1);

        for (int i = (int) (rate * 2.0); i < a.getNumSamples(); ++i)
            a.setSample (0, i, (float) (std::exp (-std::fmod (i / rate, 0.5) * 30.0) * 0.4 * (random.nextDouble() * 2.0 - 1.0)));

        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate)
                                                       .withNumChannels (1).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (a, 0, a.getNumSamples());
    }

    void testProperties()
    {
        // As Obsidian and people write them
        const juce::String text = "---\r\ngenre: Rock\r\ninstruments: [Bass, 'Guitar, muted']\r\nstyles:\r\n- \"Indie \\\"Rock\\\"\"\r\n  - It's\r\n"
                                  "# mine\r\nrating:\r\n  mood: dark\r\n---\r\nSome text: here\r\n---\r\nmore\r\n";
        NoteProperties p (text);
        check ("text is read", p.get ("genre") == "Rock");
        check ("a list on one line is read", p.getList ("instruments") == juce::StringArray ({ "Bass", "Guitar, muted" }));
        check ("a list on several lines is read", p.getList ("styles") == juce::StringArray ({ "Indie \"Rock\"", "It's" }));
        p.set ("genre", juce::String ("Folk, World: '70s"));
        p.set ("instruments", juce::StringArray());

        const NoteProperties again (p.toString());
        check ("a changed property comes back the same", again.get ("genre") == "Folk, World: '70s" && again.has ("instruments") && again.getList ("instruments").isEmpty());
        check ("what the app doesn't know is kept", again.toString().contains ("# mine") && again.toString().contains ("  mood: dark"));
        check ("the text below is kept", again.body.contains ("Some text: here") && again.body.contains ("more"));
        check ("a note without properties is all text", NoteProperties ("Hello\n---\n").body == "Hello\n---\n");
    }
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::MessageManager::getInstance()->setCurrentThreadAsMessageThread();
    testProperties();

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("librarytest", {});
    folder.createDirectory();
    const auto song = folder.getChildFile ("song.wav");
    double bpm = 120.0;

    if (argc > 2)
    {
        juce::File::getCurrentWorkingDirectory().getChildFile (argv[1]).copyFileTo (song);
        bpm = juce::String (argv[2]).getDoubleValue();
    }
    else
    {
        writeSong (song);
    }

    te::Engine engine ("TVAND Library Test", nullptr, std::make_unique<TestEngineBehaviour>());

    {
        auto edit = te::createEmptyEdit (engine, folder.getChildFile ("My song.tvand"));
        edit->ensureNumberOfAudioTracks (2);
        edit->getSceneList().ensureNumberOfScenes (4);
        edit->tempoSequence.getTempo (0)->setBpm (100.0);

        chopper::Plan plan;
        plan.file = song;
        plan.barsPerSlice = 1;
        chopper::preparePlan (engine, plan);
        plan.useFixedGrid (bpm, 0.0);
        chopper::chopAlongTrack (*edit, plan, 0);

        auto clipAt = [&] (int track, int scene)
        {
            return dynamic_cast<te::WaveAudioClip*> (te::getAudioTracks (*edit)[track]->getClipSlotList().getClipSlots()[scene]->getClip());
        };

        // Filing, without the analysis itself
        {
            Library library (folder.getChildFile ("Library"));
            auto& clip = *clipAt (0, 1);
            const auto copy = folder.getChildFile ("copy.flac");
            copy.replaceWithText ("not really audio");

            Library::Entry e;
            e.name = "Riff [take #2]: a/b";
            e.source = Library::getPart (clip);
            e.beats = 4.0;
            e.song = "My song";
            e.loopScore = 3;
            e.loopNotes = { "Starts off the beat" };
            e.instruments = { "Guitar", "Drums" };
            e.genre = "Funk / Soul";
            e.styles = { "Disco" };
            check ("a cell is added", library.add (e, copy).wasOk() && library.getEntries().size() == 1);

            auto found = library.find (Library::getPart (clip));
            check ("the library recognises the cell", found != nullptr && found->loopScore == 3 && found->genre == "Funk / Soul"
                                                         && found->instruments == e.instruments && found->audio.existsAsFile());
            check ("and not its neighbour", library.find (Library::getPart (*clipAt (0, 2))) == nullptr);

            if (found == nullptr)
                return 1;

            // The user disagrees about the genre, in Obsidian's way of writing, and adds text
            const auto note = found->note;
            auto text = note.loadFileAsString();
            std::printf ("%s\n", text.toRawUTF8());
            check ("the audio is embedded", text.contains ("![[Audio/" + found->audio.getFileName() + "]]"));
            note.replaceWithText (text.replace ("\ngenre: 'Funk / Soul'", "\ngenre: Jazz") + "\nMy own words\n");
            note.setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::seconds (5));
            library.refresh();
            check ("a change in the note is picked up", library.find (e.source) != nullptr && library.find (e.source)->genre == "Jazz");

            e.genre = "Pop";
            e.loopScore = 4;
            check ("analysing again works", library.add (e, {}).wasOk() && library.getEntries().size() == 1);
            found = library.find (e.source);
            check ("it keeps the user's genre and takes the new score", found != nullptr && found->genre == "Jazz" && found->loopScore == 4);
            check ("and the user's words", note.loadFileAsString().contains ("My own words"));

            e.source = Library::getPart (*clipAt (0, 2));
            e.loopScore = 5;
            e.instruments = { "Piano" };
            library.add (e, {});
            check ("another cell of the same name gets its own note", library.getEntries().size() == 2 && library.find (e.source)->note != note);
            check ("search finds every word anywhere", library.search ("jazz GUIT", 0).size() == 1 && library.search ("piano jazz", 0).empty());
            check ("search puts the best loop first", library.search ({}, 0).size() == 2 && library.search ({}, 0).front().loopScore == 5);
            check ("search leaves out lower scores", library.search ({}, 5).size() == 1);

            auto loaded = Library::load (*library.find (Library::getPart (clip)), *te::getAudioTracks (*edit)[1]->getClipSlotList().getClipSlots()[0]);
            check ("a cell from the library plays the same audio", loaded != nullptr && library.find (Library::getPart (*loaded)) == library.find (Library::getPart (clip)));
            check ("for as many beats", loaded != nullptr && std::abs (loaded->getLoopRangeBeats().getLength().inBeats() - 4.0) < 1e-6);

            note.deleteFile();
            library.refresh();
            check ("a deleted note is gone", library.getEntries().size() == 1);
        }

        if (stemtools::isReady (stemtools::Engine::analyser))
        {
            Library library (folder.getChildFile ("Real library"));
            LibraryAnalyser analyser (library);
            juce::String error;
            analyser.onError = [&] (const juce::String& e) { error = e; };
            int cells = 0;

            for (int i = 0; i < 4; ++i)
                if (auto c = clipAt (0, i))
                {
                    analyser.analyse (*c);
                    ++cells;
                }

            const auto started = juce::Time::getMillisecondCounter();

            while (analyser.isBusy())
                juce::MessageManager::getInstance()->runDispatchLoopUntil (20);

            std::printf ("%s\n  %.1f s for %d cells\n", error.toRawUTF8(), (juce::Time::getMillisecondCounter() - started) / 1000.0, cells);
            check ("the analysis has no errors", error.isEmpty());

            for (auto& e : library.search ({}, 0))
                std::printf ("  %s: %d (%s) | %s | %s: %s | %.1f bpm\n", e.name.toRawUTF8(), e.loopScore, e.loopNotes.joinIntoString (", ").toRawUTF8(),
                             e.instruments.joinIntoString (", ").toRawUTF8(), e.genre.toRawUTF8(), e.styles.joinIntoString (", ").toRawUTF8(), e.getBpm());

            // The generated song starts with a silent bar
            check ("every cell with sound in it is filed", (int) library.getEntries().size() == (argc > 2 ? cells : cells - 1));

            if (! library.getEntries().empty())
            {
                const auto e = library.getEntries().front();
                song.deleteFile();
                auto loaded = Library::load (e, *te::getAudioTracks (*edit)[1]->getClipSlotList().getClipSlots()[1]);
                check ("the copy is used when the original is gone", loaded != nullptr && loaded->getSourceFileReference().getFile() == e.audio);
                check ("and recognised", loaded != nullptr && library.find (Library::getPart (*loaded)) != nullptr);
            }

            analyser.analyse (*clipAt (1, 1));
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            const auto cancelled = juce::Time::getMillisecondCounter();
            analyser.cancel();
            check ("a cancel takes effect at once", ! analyser.isBusy() && juce::Time::getMillisecondCounter() - cancelled < 2000);
        }
    }

    folder.deleteRecursively();
    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
