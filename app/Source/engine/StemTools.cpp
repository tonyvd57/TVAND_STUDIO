#include "StemTools.h"
#include <StemFiles.h>
#include <atomic>
#include <mutex>
#include <thread>

namespace stemtools
{

/** What differs between the engines' installations. */
struct Installation
{
    // Change this when the requirements or the models change, so that an existing
    // installation is brought up to date the next time stems are used.
    const char* version;

    const char* option;             // what stems.py calls the engine, if it runs it
    const char* venv;               // its folder of Python packages
    const char* readyMarker;
    const char* displayName;
    const char* models;             // what the last step of the set-up downloads
    juce::int64 spaceNeeded;        // while installing
    const char* spaceText;
};

static const Installation& getInstallation (Engine engine)
{
    static constexpr juce::int64 megabyte = 1024 * 1024;
    static const Installation demucs   { "1", "demucs", "venv", "ready.txt", "Demucs", "the separation models", 2500 * megabyte,
                                         "The set-up needs 2.5 GB while it runs, and keeps about 1 GB." };
    static const Installation deformer { "1", "deformer", "venv-deformer", "ready-deformer.txt", "DeFormer", "the separation models", 4500 * megabyte,
                                         "The set-up needs 4.5 GB while it runs, and keeps about 3.5 GB." };

    static const Installation analyser { "1", nullptr, "venv-analyser", "ready-analyser.txt", "the analyser", "the music model", 600 * megabyte,
                                         "The set-up needs 600 MB while it runs, and keeps about 250 MB." };

    switch (engine)
    {
        case Engine::deformer:  return deformer;
        case Engine::analyser:  return analyser;
        case Engine::demucs:    break;
    }

    return demucs;
}

// uv installs Python and the packages. This is its official Windows build from PyPI.
static constexpr const char* uvUrl = "https://files.pythonhosted.org/packages/bf/58/06a44d31faa6c149eb8ff52b5f8788a1a7ab49a99600d648c49c96d0f53d/uv-0.14.0-py3-none-win_amd64.whl";
static constexpr const char* uvSha256 = "bf2aa77b0798ddc74520593c4a89f37deca603761eec08a792587a934f42ecb3";
static constexpr const char* pythonVersion = "3.12";

// The first NVIDIA driver that works with the CUDA 13 libraries in requirements_deformer.txt
static constexpr int oldestDriver = 580;

/** For development: use this Python, with the engines already in it, instead of the app's own. */
static juce::String getPythonOverride()
{
    return juce::SystemStats::getEnvironmentVariable ("TVAND_STEMS_PYTHON", {});
}

juce::File getHomeFolder()
{
   #if JUCE_WINDOWS
    const auto base = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
   #else
    const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #endif
    return base.getChildFile ("TVAND Studio").getChildFile ("stems");
}

static juce::File getReadyMarker (Engine engine)
{
    return getHomeFolder().getChildFile (getInstallation (engine).readyMarker);
}

static juce::File getVenv (Engine engine)
{
    return getHomeFolder().getChildFile (getInstallation (engine).venv);
}

static juce::File getPython (Engine engine)
{
    if (const auto override = getPythonOverride(); override.isNotEmpty())
        return juce::File (override);

   #if JUCE_WINDOWS
    return getVenv (engine).getChildFile ("Scripts/python.exe");
   #else
    return getVenv (engine).getChildFile ("bin/python");
   #endif
}

bool isReady (Engine engine)
{
    if (getPythonOverride().isNotEmpty())
        return engine != Engine::deformer || getHomeFolder().getChildFile ("deformer/deformer_s.pt").existsAsFile();

    return getReadyMarker (engine).loadFileAsString().trim() == getInstallation (engine).version
        && getPython (engine).existsAsFile();
}

//==============================================================================
static const juce::String cancelled { "Cancelled" };

/** Runs a program, passing on its output line by line as it appears. On
    failure the message holds the last few lines, which is where programs say why. */
static juce::Result run (const juce::StringArray& command, const ShouldStop& shouldStop,
                         const std::function<void (const juce::String&)>& onLine = {})
{
    juce::ChildProcess process;

    if (! process.start (command))
        return juce::Result::fail ("Couldn't start " + juce::File (command[0]).getFileName());

    // Reading blocks while the program is quiet, so a second thread watches for a cancel
    std::atomic<bool> finished { false };
    std::thread watcher ([&]
    {
        while (! finished)
        {
            if (shouldStop())
            {
                process.kill();
                return;
            }

            juce::Thread::sleep (50);
        }
    });

    juce::StringArray lastLines;
    std::string line;

    auto endLine = [&]
    {
        const auto text = juce::String::fromUTF8 (line.data(), (int) line.size()).trim();
        line.clear();

        if (text.isEmpty())
            return;

        lastLines.add (text);

        if (lastLines.size() > 6)
            lastLines.remove (0);

        if (onLine)
            onLine (text);
    };

    // One byte at a time, because a longer read waits until it has been filled.
    // The second attempt after an empty read catches what was written just before the exit.
    for (int emptyReads = 0; emptyReads < 2;)
    {
        char c = 0;

        if (process.readProcessOutput (&c, 1) <= 0)
        {
            ++emptyReads;
            continue;
        }

        emptyReads = 0;

        if (c == '\n' || c == '\r')
            endLine();
        else
            line += c;
    }

    endLine();
    process.waitForProcessToFinish (5000);
    finished = true;
    watcher.join();

    if (shouldStop())
        return juce::Result::fail (cancelled);

    if (process.getExitCode() != 0)
        return juce::Result::fail (lastLines.isEmpty() ? juce::File (command[0]).getFileName() + " stopped unexpectedly"
                                                       : lastLines.joinIntoString ("\n"));

    return juce::Result::ok();
}

/** Writes the engine's script and what it needs next to each other. This happens every
    time, so that they always match this version of the app. Returns the script. */
static juce::File writeScripts (Engine engine)
{
    const auto home = getHomeFolder();
    auto write = [&home] (const char* name, const char* data, int size)
    {
        return home.getChildFile (name).replaceWithData (data, (size_t) size);
    };

    if (! home.createDirectory())
        return {};

    if (engine == Engine::analyser)
        return write ("analyse.py", StemFiles::analyse_py, StemFiles::analyse_pySize)
                && write ("instruments.npz", StemFiles::instruments_npz, StemFiles::instruments_npzSize) ? home.getChildFile ("analyse.py") : juce::File();

    return write ("stems.py", StemFiles::stems_py, StemFiles::stems_pySize)
            && write ("deformer_stems.py", StemFiles::deformer_stems_py, StemFiles::deformer_stems_pySize) ? home.getChildFile ("stems.py") : juce::File();
}

/** Runs the engine's script, turning its ERROR line into the result. */
static juce::Result runHelper (Engine engine, const juce::StringArray& args, const ShouldStop& shouldStop,
                               const std::function<void (const juce::String& word, const juce::String& rest)>& onMessage)
{
    const auto script = writeScripts (engine);

    if (script == juce::File())
        return juce::Result::fail ("Couldn't write to " + getHomeFolder().getFullPathName());

    juce::StringArray command { getPython (engine).getFullPathName(), "-I", "-u", "-X", "utf8", script.getFullPathName(),
                                "--home", getHomeFolder().getFullPathName() };

    if (const auto option = getInstallation (engine).option)
        command.addArray ({ "--engine", option });

    command.addArray (args);

    juce::String error;
    bool done = false;

    const auto result = run (command, shouldStop, [&] (const juce::String& line)
    {
        const auto word = line.upToFirstOccurrenceOf (" ", false, false);
        const auto rest = line.fromFirstOccurrenceOf (" ", false, false).trim();

        if (word == "ERROR")        error = rest;
        else if (word == "DONE")    done = true;
        else                        onMessage (word, rest);
    });

    if (error.isNotEmpty() && ! shouldStop())
        return juce::Result::fail (error);

    if (result.failed())
        return result;

    return done ? juce::Result::ok() : juce::Result::fail ("The helper stopped before it was finished");
}

//==============================================================================
#if JUCE_WINDOWS
static juce::Result downloadUv (const juce::File& uv, const OnProgress& onProgress, const ShouldStop& shouldStop)
{
    int status = 0;
    auto in = juce::URL (uvUrl).createInputStream (juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                                       .withConnectionTimeoutMs (20000)
                                                       .withStatusCode (&status));

    if (in == nullptr || status != 200)
        return juce::Result::fail ("Couldn't download the installer. Check the internet connection and try again.");

    const auto total = in->getTotalLength();
    juce::MemoryBlock data;
    juce::HeapBlock<char> buffer (65536);

    while (! in->isExhausted())
    {
        if (shouldStop())
            return juce::Result::fail (cancelled);

        const int n = in->read (buffer, 65536);

        if (n <= 0)
            break;

        data.append (buffer, (size_t) n);

        if (total > 0)
            onProgress ("Downloading the installer", 0.05 * (double) data.getSize() / (double) total);
    }

    if (juce::SHA256 (data).toHexString() != uvSha256)
        return juce::Result::fail ("The installer didn't download correctly. Please try again.");

    // A Python package is a zip file; the program is inside it
    juce::MemoryInputStream stream (data, false);
    juce::ZipFile zip (stream);

    for (int i = 0; i < zip.getNumEntries(); ++i)
    {
        if (! zip.getEntry (i)->filename.endsWith ("/scripts/uv.exe"))
            continue;

        std::unique_ptr<juce::InputStream> entry (zip.createStreamForEntry (i));
        juce::MemoryBlock program;

        if (entry != nullptr && entry->readIntoMemoryBlock (program) > 0
            && uv.getParentDirectory().createDirectory()
            && uv.replaceWithData (program.getData(), program.getSize()))
            return juce::Result::ok();
    }

    return juce::Result::fail ("Couldn't unpack the installer into " + uv.getParentDirectory().getFullPathName());
}

/** Looks for an NVIDIA card before anything is downloaded. nvidia-smi comes with its driver. */
static juce::Result checkGraphicsCard (const ShouldStop& shouldStop)
{
    const auto smi = juce::File::getSpecialLocation (juce::File::windowsSystemDirectory).getChildFile ("nvidia-smi.exe");
    juce::String driver;

    const auto r = run ({ smi.getFullPathName(), "--query-gpu=driver_version", "--format=csv,noheader" }, shouldStop,
                        [&] (const juce::String& line) { if (driver.isEmpty()) driver = line; });

    if (shouldStop())
        return juce::Result::fail (cancelled);

    if (r.failed() || driver.getIntValue() == 0)
        return juce::Result::fail ("DeFormer needs an NVIDIA graphics card, and no working NVIDIA driver was found on this PC. "
                                   "The other way of extracting stems works without one.");

    if (driver.getIntValue() < oldestDriver)
        return juce::Result::fail ("The NVIDIA driver on this PC is version " + driver + ", and DeFormer needs "
                                   + juce::String (oldestDriver) + " or newer. Update it with the NVIDIA app or from "
                                   "nvidia.com/drivers, restart the PC and try again.");

    return juce::Result::ok();
}

juce::Result setUp (Engine engine, const OnProgress& onProgress, const ShouldStop& shouldStop)
{
    const auto& installation = getInstallation (engine);
    const juce::String name (installation.displayName);

    // The engines share the installer and its downloads, and stems and cells are worked
    // on at the same time, so a second set-up waits for the first
    static std::timed_mutex oneAtATime;
    std::unique_lock<std::timed_mutex> lock (oneAtATime, std::defer_lock);

    while (! lock.try_lock_for (std::chrono::milliseconds (200)))
    {
        onProgress ("Waiting for the other set-up", 0.0);

        if (shouldStop())
            return juce::Result::fail (cancelled);
    }

    if (engine == Engine::deformer)
        if (auto r = checkGraphicsCard (shouldStop); r.failed())
            return r;

    const auto home = getHomeFolder();

    if (! home.createDirectory())
        return juce::Result::fail ("Couldn't create " + home.getFullPathName());

    if (const auto space = home.getBytesFreeOnVolume(); space > 0 && space < installation.spaceNeeded)
        return juce::Result::fail ("There isn't enough free space on this drive. " + juce::String (installation.spaceText) + " Free now: "
                                   + juce::File::descriptionOfSizeInBytes (space));

    getReadyMarker (engine).deleteFile();

    const auto uv = home.getChildFile ("uv.exe");
    const auto pythons = home.getChildFile ("python");
    const auto cache = home.getChildFile ("cache");
    const juce::StringArray common { "--no-config", "--no-progress", "--cache-dir", cache.getFullPathName() };

    if (auto r = downloadUv (uv, onProgress, shouldStop); r.failed())
        return r;

    onProgress ("Installing Python", 0.05);
    juce::StringArray command { uv.getFullPathName(), "python", "install", pythonVersion,
                                "--install-dir", pythons.getFullPathName(), "--no-bin", "--no-registry" };
    command.addArray (common);

    if (auto r = run (command, shouldStop); r.failed())
        return r;

    juce::File basePython;

    for (const auto& folder : pythons.findChildFiles (juce::File::findDirectories, false, "cpython-*"))
        if (folder.getChildFile ("python.exe").existsAsFile())
            basePython = folder.getChildFile ("python.exe");

    if (basePython == juce::File())
        return juce::Result::fail ("Python was not installed in " + pythons.getFullPathName());

    onProgress ("Installing Python", 0.15);
    command = { uv.getFullPathName(), "venv", "--clear", "--python", basePython.getFullPathName(),
                getVenv (engine).getFullPathName() };
    command.addArray (common);

    if (auto r = run (command, shouldStop); r.failed())
        return r;

    onProgress ("Downloading " + name + " (the longest step)", 0.2);
    const auto requirements = home.getChildFile ("requirements.txt");
    const bool written = engine == Engine::deformer ? requirements.replaceWithData (StemFiles::requirements_deformer_txt, (size_t) StemFiles::requirements_deformer_txtSize)
                       : engine == Engine::analyser ? requirements.replaceWithData (StemFiles::requirements_library_txt, (size_t) StemFiles::requirements_library_txtSize)
                                                    : requirements.replaceWithData (StemFiles::requirements_txt, (size_t) StemFiles::requirements_txtSize);

    if (! written)
        return juce::Result::fail ("Couldn't write " + requirements.getFullPathName());

    command = { uv.getFullPathName(), "pip", "install", "--require-hashes", "--only-binary", ":all:",
                "--python", getPython (engine).getFullPathName(), "-r", requirements.getFullPathName() };
    command.addArray (common);

    // PyPI only has PyTorch without graphics card support for Windows; this adds PyTorch's own server
    if (engine == Engine::deformer)
        command.addArray ({ "--torch-backend", "cu132" });

    if (auto r = run (command, shouldStop); r.failed())
        return r;

    const auto downloading = "Downloading " + juce::String (installation.models);
    onProgress (downloading, 0.7);

    if (auto r = runHelper (engine, { "download" }, shouldStop, [&] (const juce::String& word, const juce::String& rest)
                            {
                                if (word == "PROGRESS")
                                    onProgress (downloading, 0.7 + 0.3 * rest.getDoubleValue());
                            });
        r.failed())
        return r;

    cache.deleteRecursively();

    if (! getReadyMarker (engine).replaceWithText (installation.version))
        return juce::Result::fail ("Couldn't write to " + home.getFullPathName());

    return juce::Result::ok();
}
#else
juce::Result setUp (Engine, const OnProgress&, const ShouldStop&)
{
    return juce::Result::fail ("The automatic set-up is for Windows. Install the engine in a Python environment and "
                               "set TVAND_STEMS_PYTHON to its python.");
}
#endif

//==============================================================================
juce::Result separate (Engine engine, const juce::File& wav, juce::int64 start, juce::int64 length, bool keepSilent,
                       const juce::File& outputFolder, Separation& result,
                       const OnProgress& onProgress, const ShouldStop& shouldStop)
{
    juce::StringArray args { "separate", wav.getFullPathName(), outputFolder.getFullPathName(),
                             "--start", juce::String (start), "--length", juce::String (length) };

    if (keepSilent)
        args.add ("--keep-silent");

    result.engine = engine;

    const auto r = runHelper (engine, args, shouldStop, [&] (const juce::String& word, const juce::String& rest)
    {
        if (word == "PROGRESS")
            onProgress ("Extracting stems", rest.getDoubleValue());
        else if (word == "GUESS")
            result.melodicGuess = rest;
        else if (word == "STEM")
            result.stems.push_back ({ rest.upToFirstOccurrenceOf (" ", false, false),
                                      outputFolder.getChildFile (rest.fromFirstOccurrenceOf (" ", false, false)) });
    });

    if (r.wasOk() && result.stems.empty())
        return juce::Result::fail ("No separate instruments were found in this cell.");

    return r;
}

juce::Result describe (const juce::File& cellsFile, const std::function<void (int, const Description&)>& onDescription,
                       const OnProgress& onProgress, const ShouldStop& shouldStop)
{
    auto toStrings = [] (const juce::var& list)
    {
        juce::StringArray strings;

        if (auto array = list.getArray())
            for (auto& item : *array)
                strings.add (item.toString());

        return strings;
    };

    return runHelper (Engine::analyser, { "analyse", cellsFile.getFullPathName() }, shouldStop,
                      [&] (const juce::String& word, const juce::String& rest)
    {
        if (word == "PROGRESS")
        {
            onProgress ("Listening", rest.getDoubleValue());
            return;
        }

        const auto content = rest.fromFirstOccurrenceOf (" ", false, false);
        Description d;

        if (word == "FAILED")
        {
            d.error = content;
        }
        else if (word == "RESULT")
        {
            const auto json = juce::JSON::parse (content);
            d.done = true;
            d.loopScore = json["loop_score"];
            d.loopNotes = toStrings (json["loop_notes"]);
            d.instruments = toStrings (json["instruments"]);
            d.genre = json["genre"].toString();
            d.styles = toStrings (json["styles"]);
        }
        else
        {
            return;
        }

        onDescription (rest.getIntValue(), d);
    });
}

} // namespace stemtools
