#include "LibraryAnalyser.h"
#include "StemExtractor.h"

LibraryAnalyser::LibraryAnalyser (Library& l)
    : juce::Thread ("Library analysis"), library (l)
{
    weakThis = this;
}

LibraryAnalyser::~LibraryAnalyser()
{
    stopThread (15000);
}

void LibraryAnalyser::analyse (te::WaveAudioClip& clip)
{
    Job job;
    job.entry.source = Library::getPart (clip);

    if (isWaitingOrRunning (job.entry.source))
        return;

    job.entry.name = clip.getName();
    job.entry.beats = clip.getLoopRangeBeats().getLength().inBeats();
    job.entry.song = te::EditFileOperations (clip.edit).getEditFile().getFileNameWithoutExtension();

    if (stems::isStem (clip))
    {
        if (auto master = dynamic_cast<te::WaveAudioClip*> (stems::getMasterOf (clip)))
            job.genreFrom = Library::getPart (*master);

        if (const auto name = stems::getInstrumentOf (clip); name.isNotEmpty())
            job.instruments.add (name);
        else
            job.without = { "Drums", "Bass", "Vocals" };
    }

    queue.push_back (std::move (job));

    // A moment later, so that cells added together are done in one go
    if (running.empty())
        juce::MessageManager::callAsync ([weak = weakThis]
        {
            if (weak != nullptr && weak->running.empty())
                weak->startNext();
        });

    sendChangeMessage();
}

bool LibraryAnalyser::isWaitingOrRunning (const Library::Part& part) const
{
    auto isSame = [&part] (const Job& job)
    {
        const auto& s = job.entry.source;
        return s.file == part.file && std::abs (s.startSeconds - part.startSeconds) < 0.005
                                   && std::abs (s.lengthSeconds - part.lengthSeconds) < 0.005;
    };

    return std::any_of (queue.begin(), queue.end(), isSame)
        || std::any_of (running.begin() + (std::ptrdiff_t) juce::jmin ((size_t) numDone, running.size()), running.end(), isSame);
}

bool LibraryAnalyser::isSetUp() const
{
    return isBusy() || stemtools::isReady (stemtools::Engine::analyser);
}

void LibraryAnalyser::cancel()
{
    // The thread reads running, so it has to be gone before that is emptied. Its
    // helper is stopped within a fraction of a second.
    ++generation;
    stopThread (15000);
    queue.clear();
    running.clear();
    sendChangeMessage();
}

juce::String LibraryAnalyser::getStatusText() const
{
    if (! isBusy())
        return {};

    const int total = (int) (running.size() + queue.size());
    return step + (total == 1 ? ": " + (running.empty() ? queue : running).front().entry.name
                              : ": cell " + juce::String (juce::jmin (numDone + 1, total)) + " of " + juce::String (total));
}

void LibraryAnalyser::startNext()
{
    stopThread (15000);     // it may need a moment to end after its last message
    running = std::exchange (queue, {});
    numDone = numFailed = 0;
    firstError.clear();
    ++generation;
    step = "Starting the analysis";
    progress = 0.0;

    if (! running.empty())
        startThread (juce::Thread::Priority::low);
}

void LibraryAnalyser::run()
{
    const int startedAs = generation;
    const auto folder = juce::File::createTempFile ("cells");
    auto result = folder.createDirectory();

    if (result.wasOk())
        result = doJobs (folder, startedAs);

    juce::MessageManager::callAsync ([weak = weakThis, result, startedAs, folder]
    {
        if (weak != nullptr && weak->generation == startedAs)
            weak->allFinished (result);

        folder.deleteRecursively();     // only now, because the copies are moved out by earlier messages
    });
}

/** Writes part of a file. Where the source has no audio, before its start or past its end, it is silent. */
static juce::Result writePart (juce::AudioFormatManager& formats, juce::AudioFormat& format,
                               const Library::Part& part, const juce::File& dest)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (part.file));

    if (reader == nullptr || reader->sampleRate <= 0.0)
        return juce::Result::fail ("Couldn't read " + part.file.getFullPathName());

    const auto start = (juce::int64) std::llround (part.startSeconds * reader->sampleRate);
    const auto length = (juce::int64) std::llround (part.lengthSeconds * reader->sampleRate);
    std::unique_ptr<juce::OutputStream> stream (dest.createOutputStream());

    if (stream == nullptr)
        return juce::Result::fail ("Couldn't write " + dest.getFullPathName());

    auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                      .withSampleRate (reader->sampleRate)
                                                      .withNumChannels ((int) juce::jmin (2u, reader->numChannels))
                                                      .withBitsPerSample (24));

    if (writer == nullptr || ! writer->writeFromAudioReader (*reader, start, length))
        return juce::Result::fail ("Couldn't write " + dest.getFullPathName());

    return juce::Result::ok();
}

juce::Result LibraryAnalyser::doJobs (const juce::File& folder, int startedAs)
{
    const auto shouldStop = [this] { return threadShouldExit(); };

    const stemtools::OnProgress onProgress = [this, startedAs] (const juce::String& what, double fraction)
    {
        juce::MessageManager::callAsync ([weak = weakThis, startedAs, what, fraction]
        {
            if (weak != nullptr && weak->generation == startedAs)
            {
                weak->step = what;
                weak->progress = fraction;
                weak->sendChangeMessage();
            }
        });
    };

    if (! stemtools::isReady (stemtools::Engine::analyser))
        if (auto r = stemtools::setUp (stemtools::Engine::analyser, onProgress, shouldStop); r.failed())
            return juce::Result::fail ("Setting up the analysis didn't work.\n\n" + r.getErrorMessage());

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    juce::WavAudioFormat wav;
    juce::FlacAudioFormat flac;
    juce::Array<juce::var> cells;
    std::vector<size_t> jobOfCell;
    std::map<juce::String, juce::String> genreFiles;

    auto getCopy = [&folder] (size_t job) { return folder.getChildFile (juce::String (job) + ".flac"); };

    for (size_t i = 0; i < running.size(); ++i)
    {
        if (shouldStop())
            return juce::Result::fail ("Cancelled");

        onProgress ("Reading the cells", (double) i / (double) running.size());
        const auto& job = running[i];
        const auto file = folder.getChildFile (juce::String (i) + ".wav");
        auto written = writePart (formats, wav, job.entry.source, file);

        if (written.wasOk() && job.entry.source.lengthSeconds <= longestCopySeconds)
            written = writePart (formats, flac, job.entry.source, getCopy (i));

        if (written.failed())
        {
            stemtools::Description d;
            d.error = written.getErrorMessage();

            juce::MessageManager::callAsync ([weak = weakThis, startedAs, i, d]
            {
                if (weak != nullptr && weak->generation == startedAs)
                    weak->cellFinished (i, d, {});
            });
            continue;
        }

        auto cell = std::make_unique<juce::DynamicObject>();
        cell->setProperty ("wav", file.getFullPathName());

        if (! job.instruments.isEmpty())
            cell->setProperty ("instruments", job.instruments);

        if (! job.without.isEmpty())
            cell->setProperty ("without", job.without);

        // The stems of a cell share their master, so that is written once
        if (const auto& master = job.genreFrom; master.file.existsAsFile())
        {
            const auto key = master.file.getFullPathName() + juce::String (master.startSeconds, 3) + " " + juce::String (master.lengthSeconds, 3);
            auto& path = genreFiles[key];

            if (path.isEmpty())
                if (const auto f = folder.getChildFile ("master" + juce::String (i) + ".wav"); writePart (formats, wav, master, f).wasOk())
                    path = f.getFullPathName();

            if (path.isNotEmpty())
                cell->setProperty ("genre_wav", path);
        }

        cells.add (cell.release());
        jobOfCell.push_back (i);
    }

    if (cells.isEmpty())
        return juce::Result::ok();

    const auto list = folder.getChildFile ("cells.json");

    if (! list.replaceWithText (juce::JSON::toString (juce::var (cells))))
        return juce::Result::fail ("Couldn't write " + list.getFullPathName());

    onProgress ("Listening", 0.0);

    return stemtools::describe (list, [&] (int cell, const stemtools::Description& d)
    {
        if (! juce::isPositiveAndBelow (cell, (int) jobOfCell.size()))
            return;

        const auto i = jobOfCell[(size_t) cell];

        juce::MessageManager::callAsync ([weak = weakThis, startedAs, i, d, copy = getCopy (i)]
        {
            if (weak != nullptr && weak->generation == startedAs)
                weak->cellFinished (i, d, copy.existsAsFile() ? copy : juce::File());
        });
    }, onProgress, shouldStop);
}

void LibraryAnalyser::cellFinished (size_t index, const stemtools::Description& d, const juce::File& audioCopy)
{
    ++numDone;
    auto error = d.error;

    // The silence that fills a resting stem's row isn't worth a note
    const bool silent = d.done && d.loopNotes.contains ("Silent");

    if (silent && running.size() == 1)
        error = "This cell is silent.";

    if (d.done && ! silent)
    {
        auto entry = running[index].entry;
        entry.loopScore = d.loopScore;
        entry.loopNotes = d.loopNotes;
        entry.instruments = d.instruments;
        entry.genre = d.genre;
        entry.styles = d.styles;

        if (const auto added = library.add (entry, audioCopy); added.failed())
            error = added.getErrorMessage();
    }

    if (error.isNotEmpty())
    {
        if (++numFailed == 1)
            firstError = "\"" + running[index].entry.name + "\"\n\n" + error;
    }

    sendChangeMessage();
}

void LibraryAnalyser::allFinished (const juce::Result& result)
{
    auto message = firstError;

    if (numFailed > 1)
        message << "\n\n" << numFailed - 1 << " more cells had a problem too.";

    if (result.failed())
    {
        // Whatever stopped the set-up would most likely stop it for the rest too
        if (! stemtools::isReady (stemtools::Engine::analyser))
            queue.clear();

        message = result.getErrorMessage();
    }

    running.clear();
    startNext();
    sendChangeMessage();

    if (message.isNotEmpty() && onError)
        onError (message);
}
