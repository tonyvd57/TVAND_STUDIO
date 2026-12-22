#include "StemTools.h"
#include <StemFiles.h>
#include <atomic>
#include <thread>

namespace stemtools
{

// Change this when requirements.txt or the models change, so that an existing
// installation is brought up to date the next time stems are used.
static constexpr const char* installVersion = "1";

// uv installs Python and the packages. This is its official Windows build from PyPI.
static constexpr const char* uvUrl = "https://files.pythonhosted.org/packages/bf/58/06a44d31faa6c149eb8ff52b5f8788a1a7ab49a99600d648c49c96d0f53d/uv-0.14.0-py3-none-win_amd64.whl";
static constexpr const char* uvSha256 = "bf2aa77b0798ddc74520593c4a89f37deca603761eec08a792587a934f42ecb3";
static constexpr const char* pythonVersion = "3.12";
static constexpr juce::int64 spaceNeeded = 2500ll * 1024 * 1024;

/** For development: use this Python, with Demucs already in it, instead of the app's own. */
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

static juce::File getReadyMarker()      { return getHomeFolder().getChildFile ("ready.txt"); }

static juce::File getPython()
{
    if (const auto override = getPythonOverride(); override.isNotEmpty())
        return juce::File (override);

   #if JUCE_WINDOWS
    return getHomeFolder().getChildFile ("venv/Scripts/python.exe");
   #else
    return getHomeFolder().getChildFile ("venv/bin/python");
   #endif
}

bool isReady()
{
    if (getPythonOverride().isNotEmpty())
        return true;

    return getReadyMarker().loadFileAsString().trim() == installVersion && getPython().existsAsFile();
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

/** Runs stems.py, turning its ERROR line into the result. */
static juce::Result runHelper (const juce::StringArray& args, const ShouldStop& shouldStop,
                               const std::function<void (const juce::String& word, const juce::String& rest)>& onMessage)
{
    // Written out every time, so the script always matches this version of the app
    const auto script = getHomeFolder().getChildFile ("stems.py");

    if (! getHomeFolder().createDirectory()
        || ! script.replaceWithData (StemFiles::stems_py, (size_t) StemFiles::stems_pySize))
        return juce::Result::fail ("Couldn't write to " + getHomeFolder().getFullPathName());

    juce::StringArray command { getPython().getFullPathName(), "-I", "-u", "-X", "utf8", script.getFullPathName(),
                                "--home", getHomeFolder().getFullPathName() };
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

    return done ? juce::Result::ok() : juce::Result::fail ("The stem helper stopped before it was finished");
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

juce::Result setUp (const OnProgress& onProgress, const ShouldStop& shouldStop)
{
    const auto home = getHomeFolder();

    if (! home.createDirectory())
        return juce::Result::fail ("Couldn't create " + home.getFullPathName());

    if (const auto space = home.getBytesFreeOnVolume(); space > 0 && space < spaceNeeded)
        return juce::Result::fail ("There isn't enough free space on this drive. The set-up needs 2.5 GB while it runs, and keeps about 1 GB. Free now: "
                                   + juce::File::descriptionOfSizeInBytes (space));

    getReadyMarker().deleteFile();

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
                home.getChildFile ("venv").getFullPathName() };
    command.addArray (common);

    if (auto r = run (command, shouldStop); r.failed())
        return r;

    onProgress ("Downloading Demucs (the longest step)", 0.2);
    const auto requirements = home.getChildFile ("requirements.txt");

    if (! requirements.replaceWithData (StemFiles::requirements_txt, (size_t) StemFiles::requirements_txtSize))
        return juce::Result::fail ("Couldn't write " + requirements.getFullPathName());

    command = { uv.getFullPathName(), "pip", "install", "--require-hashes", "--only-binary", ":all:",
                "--python", getPython().getFullPathName(), "-r", requirements.getFullPathName() };
    command.addArray (common);

    if (auto r = run (command, shouldStop); r.failed())
        return r;

    onProgress ("Downloading the separation models", 0.7);

    if (auto r = runHelper ({ "download" }, shouldStop, [&] (const juce::String& word, const juce::String& rest)
                            {
                                if (word == "PROGRESS")
                                    onProgress ("Downloading the separation models", 0.7 + 0.3 * rest.getDoubleValue());
                            });
        r.failed())
        return r;

    cache.deleteRecursively();

    if (! getReadyMarker().replaceWithText (installVersion))
        return juce::Result::fail ("Couldn't write to " + home.getFullPathName());

    return juce::Result::ok();
}
#else
juce::Result setUp (const OnProgress&, const ShouldStop&)
{
    return juce::Result::fail ("The automatic set-up is for Windows. Install Demucs in a Python environment and "
                               "set TVAND_STEMS_PYTHON to its python.");
}
#endif

//==============================================================================
juce::Result separate (const juce::File& wav, juce::int64 start, juce::int64 length, bool keepSilent,
                       const juce::File& outputFolder, Separation& result,
                       const OnProgress& onProgress, const ShouldStop& shouldStop)
{
    juce::StringArray args { "separate", wav.getFullPathName(), outputFolder.getFullPathName(),
                             "--start", juce::String (start), "--length", juce::String (length) };

    if (keepSilent)
        args.add ("--keep-silent");

    const auto r = runHelper (args, shouldStop, [&] (const juce::String& word, const juce::String& rest)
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

} // namespace stemtools
