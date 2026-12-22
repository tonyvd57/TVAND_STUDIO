/*
    Checks what happens to stems once they exist: that they land in the rows
    under their master, line up with it, chain along their rows, and that a
    column sounds the same as before. The parts of the test song are made
    here, so this needs neither Demucs nor DeFormer. Also checks merging
    neighbouring cells into longer loops and splitting them again.

    When TVAND_STEMS_PYTHON points to a Python with Demucs in it, the real
    extraction runs too, and with DeFormer when its files are in the app's
    stems folder.

    Build with -DTVAND_BUILD_TESTS=ON and run TVANDStemTest.
*/

#include <JuceHeader.h>
#include "engine/CellMerge.h"
#include "engine/ClipLoader.h"
#include "engine/Launch.h"
#include "engine/SliceChain.h"
#include "engine/SongChopper.h"
#include "engine/StemExtractor.h"
#include <cstdio>

namespace te = tracktion;

namespace
{
    constexpr double sampleRate = 44100.0;
    constexpr double songBpm = 120.0;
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

    using Audio = juce::AudioBuffer<float>;

    void writeWav (const juce::File& file, const Audio& audio, int start, int length)
    {
        file.deleteFile();
        std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (sampleRate)
                                                          .withNumChannels (audio.getNumChannels()).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (audio, start, length);
    }

    /** A hit on every beat, higher on the downbeat. */
    Audio makeDrums (int length)
    {
        Audio a (2, length);
        a.clear();
        juce::Random random (1);
        const int beat = (int) (sampleRate * 60.0 / songBpm);

        for (int i = 0; i < length; ++i)
        {
            const double t = (i % beat) / sampleRate;
            const bool downbeat = (i / beat) % 4 == 0;
            const float s = (float) (std::exp (-t * 30.0) * 0.4 * (downbeat ? std::sin (t * 2 * juce::MathConstants<double>::pi * 60.0)
                                                                            : random.nextDouble() * 2.0 - 1.0));
            a.setSample (0, i, s);
            a.setSample (1, i, s);
        }

        return a;
    }

    Audio makeTone (int length, std::initializer_list<double> frequencies, float gain)
    {
        Audio a (2, length);
        a.clear();

        for (int i = 0; i < length; ++i)
            for (double f : frequencies)
                for (int c = 0; c < 2; ++c)
                    a.addSample (c, i, gain * (float) std::sin (i / sampleRate * f * 2.0 * juce::MathConstants<double>::pi));

        return a;
    }

    /** Feeds the engine from its own thread all the time, like a sound card,
        and keeps what comes out while recording. */
    class SoundCard
    {
    public:
        SoundCard (te::HostedAudioDeviceInterface& a) : audio (a), thread ([this] { run(); }) {}
        ~SoundCard()    { running = false; thread.join(); }

        std::vector<float> record (SliceSequencer& sequencer, double seconds)
        {
            { const std::scoped_lock l (lock); out.clear(); wanted = (size_t) (seconds * sampleRate); }

            for (;;)
            {
                juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
                sequencer.checkNow();
                const std::scoped_lock l (lock);

                if (out.size() >= wanted)
                {
                    wanted = 0;
                    return out;
                }
            }
        }

    private:
        te::HostedAudioDeviceInterface& audio;
        std::mutex lock;
        std::vector<float> out;
        size_t wanted = 0;
        std::atomic<bool> running { true };
        std::thread thread;

        void run()
        {
            Audio buffer (2, 512);
            juce::MidiBuffer midi;

            while (running)
            {
                buffer.clear();
                audio.processBlock (buffer, midi);

                {
                    const std::scoped_lock l (lock);

                    if (out.size() < wanted)
                        out.insert (out.end(), buffer.getReadPointer (0), buffer.getReadPointer (0) + 512);
                }

                std::this_thread::sleep_for (std::chrono::microseconds (2900));     // four times real time
            }
        }
    };

    std::vector<float> fromFirstSound (const std::vector<float>& v)
    {
        auto it = std::find_if (v.begin(), v.end(), [] (float s) { return std::abs (s) > 0.002f; });
        return { it, v.end() };
    }

    /** Times of the noise hits on beats 2, 3 and 4 of each bar. */
    std::vector<double> findHits (const std::vector<float>& v, size_t until)
    {
        std::vector<double> hits;

        for (size_t i = 3; i < juce::jmin (until, v.size()); ++i)
        {
            // Only the noise is left after differentiating three times
            const float high = v[i] - 3.0f * v[i - 1] + 3.0f * v[i - 2] - v[i - 3];

            if (std::abs (high) > 0.25f && (hits.empty() || i / sampleRate - hits.back() > 0.2))
                hits.push_back (i / sampleRate);
        }

        return hits;
    }

    double rms (const std::vector<float>& v, size_t from, size_t to)
    {
        double sum = 0.0;
        to = juce::jmin (to, v.size());

        for (size_t i = from; i < to; ++i)
            sum += (double) v[i] * v[i];

        return to > from ? std::sqrt (sum / (double) (to - from)) : 0.0;
    }

    /** Chops a song into single bars, merges neighbours and splits them again. */
    void checkMerging (te::Engine& engine, te::HostedAudioDeviceInterface& audio, const juce::File& folder)
    {
        std::printf ("Merging cells\n");
        const int bar = (int) (sampleRate * 4 * 60.0 / songBpm);
        const auto song = folder.getChildFile ("bars.wav");
        writeWav (song, makeDrums (bar * 6), 0, bar * 6);

        auto edit = te::createEmptyEdit (engine, folder.getChildFile ("merge.tvand"));
        edit->ensureNumberOfAudioTracks (2);
        edit->tempoSequence.getTempo (0)->setBpm (songBpm);
        edit->getLaunchQuantisation().type = te::LaunchQType::bar;
        edit->getTransport().ensureContextAllocated();

        auto slotAt = [&] (int track, int scene) { return te::getAudioTracks (*edit)[track]->getClipSlotList().getClipSlots()[scene]; };
        auto clipAt = [&] (int track, int scene) { return dynamic_cast<te::WaveAudioClip*> (slotAt (track, scene)->getClip()); };

        /** What a row looks like: for each column the clip's name, chain, length and place in the song. */
        auto describe = [&] (int track)
        {
            juce::StringArray cells;

            for (int i = 0; i < 6; ++i)
            {
                auto c = clipAt (track, i);
                const double seconds = c != nullptr ? 60.0 / cliploader::getSourceBpm (*c) : 0.0;
                cells.add (c == nullptr ? juce::String ("-")
                                        : c->getName() + " > " + juce::String (chain::getNext (*c).scene) + " x" + juce::String (merge::getSpan (*c))
                                              + " @" + juce::String (c->getLoopRangeBeats().getStart().inBeats() * seconds, 4)
                                              + " +" + juce::String (c->getLoopRangeBeats().getLength().inBeats() * seconds, 4));
            }

            return cells.joinIntoString ("\n");
        };

        // The second row's beats wander, as in a real recording
        for (int row = 0; row < 2; ++row)
        {
            chopper::Plan plan;
            plan.file = song;
            plan.barsPerSlice = 1;
            chopper::preparePlan (engine, plan);
            plan.useFixedGrid (songBpm, 0.0);

            if (row == 1)
            {
                juce::Random random (3);
                auto beats = plan.beatTimes;

                for (size_t i = 1; i < beats.size(); ++i)
                    beats[i] += random.nextDouble() * 0.03 - 0.015;

                plan.useDetectedBeats (beats, songBpm, 0);
            }

            check ("the song chops into six bars", chopper::chopAlongTrack (*edit, plan, row) == 6);
        }

        const auto before = describe (1);
        auto& cell = *clipAt (1, 1);
        juce::String sizes;

        for (auto& s : merge::getPossibleSizes (cell))
            sizes << s.span << ":" << s.bars << " ";

        check ("a bar can grow to 2, 3 and 4 bars and no further", sizes == "1:1 2:2 3:3 4:4 ");
        check ("merging three cells works", merge::setSpan (cell, 3));
        check ("the merged cell is three bars long", cliploader::getLoopBars (cell) == 3 && cell.getName() == "bars 2-4");
        check ("and covers three columns", merge::getSpan (cell) == 3 && clipAt (1, 2) == nullptr && clipAt (1, 3) == nullptr
                                               && merge::getClipCovering (*slotAt (1, 3)) == &cell && merge::getClipCovering (*slotAt (1, 4)) == clipAt (1, 4));
        check ("the chain skips the covered columns", chain::getNextClip (*clipAt (1, 0)) == &cell && chain::getNextClip (cell) == clipAt (1, 4));
        check ("the cell after it can be merged into it", merge::getMergeablePrevious (*clipAt (1, 4)) == &cell);
        check ("four bars is the limit", merge::setSpan (cell, 4) && merge::getPossibleSizes (cell).back().span == 4
                                             && merge::getReasonNotToGrow (cell).isNotEmpty());
        check ("a merged cell can be made shorter", merge::setSpan (cell, 2) && clipAt (1, 3) != nullptr && clipAt (1, 4) != nullptr);
        check ("two merged cells merge", merge::setSpan (*clipAt (1, 3), 2) && merge::setSpan (cell, 4) && cell.getName() == "bars 2-5");

        const auto saved = edit->state.createCopy();
        check ("splitting puts every cell back as it was", merge::setSpan (cell, 1) && describe (1) == before);
        check ("what was merged is saved with the song", saved.toXmlString().contains ("tvandMergedCells"));

        clipAt (1, 2)->removeFromParent();
        check ("a gap can't be merged", ! merge::setSpan (cell, 2) && merge::getReasonNotToGrow (cell).isNotEmpty());

        // Playback: launching a covered column plays the merged cell, all of it, without gaps
        SliceSequencer sequencer (*edit);
        SoundCard card (audio);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
        te::getAudioTracks (*edit)[1]->setMute (true);
        merge::setSpan (*clipAt (0, 0), 3);
        launch::launchScene (*edit->getSceneList().getScenes()[1]);
        const auto merged = fromFirstSound (card.record (sequencer, 13.5));
        check ("a covered column's play button plays the merged cell", launch::isPlaying (*clipAt (0, 0)->getLaunchHandle()));

        auto hits = findHits (merged, (size_t) (11.9 * sampleRate));
        double worst = 0.0;

        // Where any loop repeats, the engine may click, which isn't a hit
        std::erase_if (hits, [] (double h) { return std::abs (h - 6.0) < 0.05; });

        // The hits are on beats 2, 3 and 4 of every bar; the loop comes round after 3 bars
        for (size_t i = 0; i < hits.size(); ++i)
            worst = juce::jmax (worst, std::abs ((hits[i] - hits[0]) - ((double) (i / 3) * 2.0 + (double) (i % 3) * 0.5)));

        std::printf ("  %d hits, off by at most %.2f ms\n", (int) hits.size(), worst * 1000.0);
        check ("a merged cell loops in time", hits.size() == 18 && worst < 0.005);

        // Merging a cell that is playing into the one before it
        launch::launchClip (*clipAt (0, 3));
        card.record (sequencer, 2.5);
        check ("the next cell plays now", launch::isPlaying (*clipAt (0, 3)->getLaunchHandle()));
        merge::setSpan (*clipAt (0, 0), 4);
        card.record (sequencer, 2.5);
        check ("a merged cell takes over from a playing one", launch::isPlaying (*clipAt (0, 0)->getLaunchHandle()));
        merge::setSpan (*clipAt (0, 0), 2);
        card.record (sequencer, 0.5);
        check ("splitting a playing cell keeps it playing", launch::isPlaying (*clipAt (0, 0)->getLaunchHandle()));
        edit->getTransport().stop (false, false);

        // Stems of a merged cell cover the same columns, and hold it together
        stemtools::Separation separation;
        separation.lengthSeconds = 2 * bar / sampleRate;
        separation.stems.push_back ({ "drums", song });
        auto& master = *clipAt (0, 0);
        const auto placed = stems::placeStems (master, separation);
        check ("a stem of a merged cell is as wide", placed.size() == 1 && merge::getSpan (*placed.front()) == 2);
        check ("a cell with stems keeps its length", merge::getPossibleSizes (master).size() == 1
                                                         && merge::getMergeablePrevious (*clipAt (0, 2)) == nullptr);
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    juce::MessageManager::getInstance()->setCurrentThreadAsMessageThread();

    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("stemtest", {});
    folder.createDirectory();

    // Two sections of two bars, made of three parts
    const int section = (int) (sampleRate * 8 * 60.0 / songBpm);
    const auto drums = makeDrums (section * 2);
    const auto bass = makeTone (section * 2, { 55.0 }, 0.2f);
    const auto chord = makeTone (section * 2, { 440.0, 554.4, 659.3 }, 0.06f);
    Audio mix (drums);

    for (int c = 0; c < 2; ++c)
    {
        mix.addFrom (c, 0, bass, c, 0, section * 2);
        mix.addFrom (c, 0, chord, c, 0, section * 2);
    }

    const auto song = folder.getChildFile ("song.wav");
    writeWav (song, mix, 0, section * 2);

    te::Engine engine ("TVAND Stem Test", nullptr, std::make_unique<TestEngineBehaviour>());
    auto& audio = engine.getDeviceManager().getHostedAudioDeviceInterface();
    te::HostedAudioDeviceInterface::Parameters params;
    params.sampleRate = sampleRate;
    params.blockSize = 512;
    params.inputChannels = 0;
    audio.initialise (params);
    audio.prepareToPlay (sampleRate, 512);

    {
        auto edit = te::createEmptyEdit (engine, folder.getChildFile ("test.tvand"));
        edit->ensureNumberOfAudioTracks (2);
        edit->getSceneList().ensureNumberOfScenes (4);
        edit->tempoSequence.getTempo (0)->setBpm (songBpm);
        edit->getLaunchQuantisation().type = te::LaunchQType::bar;
        edit->getTransport().ensureContextAllocated();

        for (int i = 0; i < 2; ++i)
            te::getAudioTracks (*edit)[i]->setName ("Track " + juce::String (i + 1));

        auto clipAt = [&] (int track, int scene) -> te::WaveAudioClip*
        {
            if (auto t = te::getAudioTracks (*edit)[track])
                if (auto s = t->getClipSlotList().getClipSlots()[scene])
                    return dynamic_cast<te::WaveAudioClip*> (s->getClip());

            return nullptr;
        };

        chopper::Plan plan;
        plan.file = song;
        plan.barsPerSlice = 2;
        chopper::preparePlan (engine, plan);
        plan.useFixedGrid (songBpm, 0.0);
        check ("the song chops into two sections", chopper::chopAlongTrack (*edit, plan, 0) == 2);
        chopper::chopAlongTrack (*edit, plan, 1);   // a chain on the row below, which the stems will push down

        const int edge = (int) (0.25 * sampleRate);

        auto separationOf = [&] (int index)
        {
            stemtools::Separation s;
            s.melodicGuess = "Piano";
            s.startSeconds = edge / sampleRate;
            s.lengthSeconds = section / sampleRate;
            const std::pair<const char*, const Audio*> parts[] = { { "other", &chord }, { "drums", &drums }, { "bass", &bass } };

            for (auto& [role, part] : parts)
            {
                const auto file = folder.getChildFile (juce::String (role) + juce::String (index) + ".wav");
                Audio withEdges (2, section + 2 * edge);
                withEdges.clear();

                for (int c = 0; c < 2; ++c)
                    for (int i = 0; i < withEdges.getNumSamples(); ++i)
                        if (const int from = index * section - edge + i; from >= 0 && from < part->getNumSamples())
                            withEdges.setSample (c, i, part->getSample (c, from));

                writeWav (file, withEdges, 0, withEdges.getNumSamples());
                s.stems.push_back ({ role, file });
            }

            return s;
        };

        chain::setPlaysOn (*edit, true);    // sections hand over rather than loop
        SliceSequencer sequencer (*edit);
        SoundCard card (audio);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (200);

        launch::launchScene (*edit->getSceneList().getScenes()[0]);
        launch::stopTrack (*te::getAudioTracks (*edit)[1]);
        te::getAudioTracks (*edit)[1]->setMute (true);
        const auto before = fromFirstSound (card.record (sequencer, 9.5));
        edit->getTransport().stop (false, false);

        auto master = clipAt (0, 0), second = clipAt (0, 1);
        const auto placed = stems::placeStems (*master, separationOf (0));
        stems::placeStems (*second, separationOf (1));

        auto tracks = te::getAudioTracks (*edit);

        for (auto t : tracks)
            std::printf ("  row: %s\n", t->getName().toRawUTF8());

        check ("three rows were added", tracks.size() == 5);
        check ("rows are Master, Drums, Bass, Piano and the old second row",
               tracks.size() == 5 && tracks[0]->getName() == "Master" && tracks[1]->getName() == "Drums"
                   && tracks[2]->getName() == "Bass" && tracks[3]->getName() == "Piano" && tracks[4]->getName() == "Track 5");
        check ("the second section shares those rows", clipAt (1, 1) != nullptr && clipAt (2, 1) != nullptr && clipAt (3, 1) != nullptr);
        check ("the master is muted and its stems are not", master->isMuted() && ! clipAt (1, 0)->isMuted());
        check ("a stem hands over along its own row", chain::getNextClip (*clipAt (2, 0)) == clipAt (2, 1));
        check ("the master still hands over to its next section", chain::getNextClip (*master) == second);
        check ("the chain that moved down still works", chain::getNextClip (*clipAt (4, 0)) == clipAt (4, 1));
        check ("a stem is exactly as long as its master",
               std::abs (clipAt (1, 0)->getLoopRangeBeats().getLength().inBeats() - 8.0) < 1e-6);

        launch::launchScene (*edit->getSceneList().getScenes()[0]);
        const auto after = fromFirstSound (card.record (sequencer, 9.5));
        edit->getTransport().stop (false, false);

        // Every cell is time-stretched on its own, which moves the phase of steady
        // notes, so this compares loudness and the timing of the hits, not samples
        const auto compareUntil = (size_t) (7.5 * sampleRate);
        const auto hitsBefore = findHits (before, compareUntil), hitsAfter = findHits (after, compareUntil);
        double worstLoudness = 0.0, worstTiming = 0.0;

        for (size_t from = 0; from < compareUntil; from += 11025)
            worstLoudness = juce::jmax (worstLoudness, std::abs (rms (after, from, from + 11025) / juce::jmax (1e-6, rms (before, from, from + 11025)) - 1.0));

        for (size_t i = 0; i < juce::jmin (hitsBefore.size(), hitsAfter.size()); ++i)
            worstTiming = juce::jmax (worstTiming, std::abs ((hitsAfter[i] - hitsAfter[0]) - (hitsBefore[i] - hitsBefore[0])));

        // The second section starts half a second after the last hit of the first
        const auto handOver = [] (const std::vector<double>& hits) { return hits.size() > 5 ? (size_t) ((hits[5] + 0.5) * sampleRate) : 0; };
        const double startBefore = rms (before, handOver (hitsBefore), handOver (hitsBefore) + 660);
        const double startAfter = rms (after, handOver (hitsAfter), handOver (hitsAfter) + 660);
        std::printf ("  first 15 ms of the second section: %.3f, with stems %.3f\n", startBefore, startAfter);
        check ("sections still start without a gap", startAfter > 0.5 * startBefore);

        std::printf ("  loudness differs by at most %.1f%%, %d hits by at most %.2f ms\n",
                     worstLoudness * 100.0, (int) hitsAfter.size(), worstTiming * 1000.0);
        check ("both sections of the column are as loud as before", before.size() > compareUntil && after.size() > compareUntil && worstLoudness < 0.2);
        check ("the drums keep the same rhythm", hitsBefore.size() == 12 && hitsAfter.size() == 12 && worstTiming < 0.002);

        stems::hearMaster (*master, true);
        check ("swapping back mutes the stems instead", ! master->isMuted() && clipAt (1, 0)->isMuted() && clipAt (3, 0)->isMuted());

        // Extracting while the cell is sounding
        stems::hearMaster (*master, true);
        launch::launchClip (*master);
        card.record (sequencer, 1.0);
        const int rowsBefore = te::getAudioTracks (*edit).size();
        const auto live = stems::placeStems (*master, separationOf (0));
        card.record (sequencer, 0.3);
        check ("the first extraction's stems are muted then, and the new ones aren't",
               clipAt (1, 0)->isMuted() && ! live.empty() && ! live.front()->isMuted());
        stems::hearMaster (*master, true);
        stems::hearMaster (*master, false);
        check ("and stay muted after swapping to the master and back",
               clipAt (1, 0)->isMuted() && ! live.empty() && ! live.front()->isMuted());
        check ("a second extraction doesn't overwrite the first", te::getAudioTracks (*edit).size() == rowsBefore + 3);
        bool inStep = ! live.empty();

        for (auto& clip : live)
        {
            const auto a = master->getLaunchHandle()->getPlayedRange(), b = clip->getLaunchHandle()->getPlayedRange();
            std::printf ("  master from beat %.4f to %.4f, stem from %.4f to %.4f\n",
                         a ? a->getStart().inBeats() : -1.0, a ? a->getEnd().inBeats() : -1.0,
                         b ? b->getStart().inBeats() : -1.0, b ? b->getEnd().inBeats() : -1.0);
            inStep = inStep && a && b && std::abs (a->getStart().inBeats() - b->getStart().inBeats()) < 0.01;
        }

        check ("stems of a playing cell take over in step", inStep);
        edit->getTransport().stop (false, false);

        // DeFormer: every section can have different instruments
        {
            const int row = te::getAudioTracks (*edit).size();
            chopper::ensureTracks (*edit, row + 1);
            chopper::chopAlongTrack (*edit, plan, row);

            auto sectionWith = [&] (int index, std::initializer_list<const char*> roles)
            {
                auto s = separationOf (index);
                const auto file = s.stems.front().file;
                const auto own = folder.getChildFile ("section" + juce::String (index));
                own.createDirectory();
                s.engine = stemtools::Engine::deformer;
                s.stems.clear();

                for (auto role : roles)
                {
                    const auto copy = own.getChildFile (juce::String (role) + ".wav");
                    file.copyFileTo (copy);
                    s.stems.push_back ({ role, copy });
                }

                return s;
            };

            auto& first = *clipAt (row, 0);
            auto& next = *clipAt (row, 1);
            stems::placeStems (first, sectionWith (0, { "rest", "ac_guitar", "drums" }));
            stems::placeStems (next, sectionWith (1, { "strings", "drums" }));

            juce::StringArray names;

            for (int i = row; i < te::getAudioTracks (*edit).size(); ++i)
                names.add (te::getAudioTracks (*edit)[i]->getName());

            std::printf ("  rows: %s\n", names.joinIntoString (", ").toRawUTF8());
            check ("there is one row per instrument found in either section",
                   names == juce::StringArray ({ "Master", "Drums", "Acoustic guitar", "Other", "Strings" }));

            bool full = true, chained = true, asLong = true;

            for (int i = row + 1; i < te::getAudioTracks (*edit).size(); ++i)
            {
                auto a = clipAt (i, 0), b = clipAt (i, 1);
                full = full && a != nullptr && b != nullptr;
                chained = chained && full && chain::getNextClip (*a) == b && chain::playsOnce (*b);
                asLong = asLong && full && std::abs (a->getLoopRangeBeats().getLength().inBeats() - 8.0) < 1e-6
                                        && std::abs (b->getLoopRangeBeats().getLength().inBeats() - 8.0) < 1e-6;
            }

            check ("instruments that rest for a section have a cell there", full);
            check ("so that every row plays on into the next section", chained);
            check ("for exactly as long as the master", asLong);
            check ("the rest is silent", full && clipAt (row + 4, 0)->getSourceFileReference().getFile().getFileName() == "silence.wav"
                                              && clipAt (row + 1, 1)->getSourceFileReference().getFile().getFileName() == "drums.wav");
            check ("the app knows which engine made them", stems::hasStemsFrom (first, stemtools::Engine::deformer)
                                                               && ! stems::hasStemsFrom (first, stemtools::Engine::demucs)
                                                               && stems::hasStemsFrom (*master, stemtools::Engine::demucs));
        }

        if (stemtools::isReady (stemtools::Engine::deformer))
        {
            const int rows = te::getAudioTracks (*edit).size();
            chopper::ensureTracks (*edit, rows + 1);
            auto fresh = cliploader::loadFileIntoSlot (*te::getAudioTracks (*edit)[rows]->getClipSlotList().getClipSlots()[3], song);
            StemExtractor extractor (*edit, folder.getChildFile ("Stems"));
            juce::String error;
            extractor.onError = [&] (const juce::String& e) { error = e; };
            extractor.extract (*fresh, stemtools::Engine::deformer);

            while (extractor.isBusy())
                juce::MessageManager::getInstance()->runDispatchLoopUntil (50);

            std::printf ("%s\n", error.toRawUTF8());
            check ("the real extraction with DeFormer adds rows", error.isEmpty() && te::getAudioTracks (*edit).size() > rows + 1);

            for (int i = rows; i < te::getAudioTracks (*edit).size(); ++i)
                std::printf ("  %s\n", te::getAudioTracks (*edit)[i]->getName().toRawUTF8());
        }

        if (stemtools::isReady (stemtools::Engine::demucs))
        {
            const int rows = te::getAudioTracks (*edit).size();
            auto fresh = cliploader::loadFileIntoSlot (*te::getAudioTracks (*edit)[4]->getClipSlotList().getClipSlots()[3], song);
            StemExtractor extractor (*edit, folder.getChildFile ("Stems"));
            juce::String error;
            extractor.onError = [&] (const juce::String& e) { error = e; };
            extractor.extract (*fresh, stemtools::Engine::demucs);

            while (extractor.isBusy())
                juce::MessageManager::getInstance()->runDispatchLoopUntil (50);

            std::printf ("%s\n", error.toRawUTF8());
            check ("the real extraction adds rows", error.isEmpty() && te::getAudioTracks (*edit).size() > rows);

            for (auto t : te::getAudioTracks (*edit))
                std::printf ("  %s\n", t->getName().toRawUTF8());

            extractor.extract (*clipAt (0, 0), stemtools::Engine::demucs);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (1500);
            const auto started = juce::Time::getMillisecondCounter();
            extractor.cancel();
            extractor.extract (*clipAt (0, 1), stemtools::Engine::demucs);
            check ("a cancel takes effect at once", juce::Time::getMillisecondCounter() - started < 2000);
            extractor.cancel();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (500);
            check ("nothing is left running", ! extractor.isBusy());
        }
    }

    checkMerging (engine, audio, folder);

    folder.deleteRecursively();
    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
