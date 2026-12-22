"""Listens to cells for TVAND Studio's library: how well each one loops, which
instruments play in it and which genre it sounds like.

The app runs this in the background with its own private Python and reads the
lines it prints:

    PROGRESS <0..1>
    RESULT <number of the cell> <JSON>
    FAILED <number of the cell> <why>
    DONE
    ERROR <message>

Usage:
    analyse.py --home DIR download
    analyse.py --home DIR analyse CELLS.json

CELLS.json is a list with an object for every cell:
    wav         PCM WAV file with exactly the audio that loops
    genre_wav   optional: judge the genre by this file. For a stem that is the
                whole mix, because a bass line alone says little about a genre.
    instruments optional: the instruments, when they are known already
    without     optional: instruments that can't be in it

The genre comes from Discogs-EffNet, a model by the Music Technology Group of
Universitat Pompeu Fabra (CC BY-NC-SA 4.0). The instruments come from a small
classifier on top of the same model, in instruments.npz, which train_instruments.py
made from the OpenMIC-2018 dataset. The loop score is measured, see score_loop.
"""

import argparse
import hashlib
import json
import sys
import urllib.request
import wave
from pathlib import Path

import numpy as np

RATE = 16000

# Each file with its SHA-256 and the places to get it, in order
MIRROR = "https://huggingface.co/Heyian/discogs-effnet-onnx/resolve/99d4b0ef1fd5d798f2afe049285c7d551e768e07/"
ORIGINAL = "https://essentia.upf.edu/models/"
MODEL = ("discogs-effnet-bsdynamic-1.onnx", "a280825b334797cf677939db8cd5762c0392aedd0ca6415dbc1cd083f045e43c",
         (MIRROR + "discogs-effnet-bsdynamic-1.onnx",
          ORIGINAL + "feature-extractors/discogs-effnet/discogs-effnet-bsdynamic-1.onnx"))
LABELS = ("genre_discogs400-discogs-effnet-1.json", "2d367319d9b782ffa10f69abf0e805b3ac4e10899025e5bdbaceda3919b243e0",
          (MIRROR + "genre_discogs400-discogs-effnet-1.json",
           ORIGINAL + "classification-heads/genre_discogs400/genre_discogs400-discogs-effnet-1.json"))


def say(*words):
    print(*words, flush=True)


# ------------------------------------------------------------------------------
# Audio

def read_wav(path):
    """A PCM WAV file as mono audio at 16 kHz."""
    with wave.open(str(path)) as w:
        rate, channels, width = w.getframerate(), w.getnchannels(), w.getsampwidth()
        raw = np.frombuffer(w.readframes(w.getnframes()), np.uint8)

    # Every sample goes in the top bytes of a 32-bit number
    wide = np.zeros((len(raw) // width, 4), np.uint8)
    wide[:, 4 - width:] = raw.reshape(-1, width)
    x = wide.view("<i4").reshape(-1, channels).mean(axis=1) / 2.0 ** 31
    return resample(x, rate).astype(np.float32)


def resample(x, rate):
    if rate == RATE or len(x) == 0:
        return x

    n = max(1, round(len(x) * RATE / rate))
    spectrum = np.fft.rfft(x)
    wanted = np.zeros(n // 2 + 1, complex)
    keep = min(len(spectrum), len(wanted))
    wanted[:keep] = spectrum[:keep]
    return np.fft.irfft(wanted, n) * n / len(x)


def frames(x, size, hop):
    return np.lib.stride_tricks.sliding_window_view(x, size)[::hop]


def level_db(x):
    return 10.0 * np.log10(np.mean(np.square(x, dtype=np.float64)) + 1e-12)


# ------------------------------------------------------------------------------
# Loop score

WINDOW, HOP = 1024, 160         # 64 and 10 ms


def ramp(value, none, full):
    """0 at none, 1 at full, and in between in between."""
    return float(np.clip((value - none) / (full - none), 0.0, 1.0))


def band_levels(x):
    """The level in dB of 30 or so frequency bands over time, down to 50 dB below the loudest."""
    power = np.abs(np.fft.rfft(frames(x, WINDOW, HOP) * np.hanning(WINDOW), axis=1)) ** 2
    edges = np.unique(np.round(np.geomspace(3, WINDOW // 2, 33)).astype(int))
    total = np.concatenate([np.zeros((len(power), 1)), np.cumsum(power, axis=1)], axis=1)
    db = 10.0 * np.log10((total[:, edges[1:]] - total[:, edges[:-1]]) / np.diff(edges) + 1e-12)
    return np.maximum(db, db.max() - 50.0)


def score_loop(x):
    """How well the audio repeats: a score from 1 to 5, and what took points off.

    It starts at 5 and loses points for what makes a loop sound wrong. What
    happens at the seam, where the end meets the start, is compared with what
    happens inside the loop: a drum hit there is fine when there are more like it.
    """
    seconds = len(x) / RATE

    if seconds < 0.1 or level_db(x) < -65.0:
        return 1, ["Silent"]

    # The loop as it sounds when it repeats: some of its end, all of it, some of its start
    around = RATE + WINDOW
    copies = np.tile(x, int(np.ceil(around / len(x))))
    bands = band_levels(np.concatenate([copies[-around:], x, copies[:around]]))

    change = np.pad(bands[2:] - bands[:-2], ((1, 1), (0, 0)))
    rises, drops = np.maximum(change, 0).mean(axis=1), np.maximum(-change, 0).mean(axis=1)
    first, last = (int(round((s - WINDOW / 2) / HOP)) for s in (around, around + len(x)))
    near = 5        # frames that a sudden change is smeared over, either way

    penalties = []

    def penalise(points, reason):
        if points > 0.1:
            penalties.append((points, reason))

    # The seam
    def excess(curve):
        inside = curve[first + near + 2:last - near - 2]
        usual = max(5.0, inside.max() if len(inside) else 0.0)
        return ramp(curve[last - near:last + near + 1].max() / usual, 1.05, 2.0)

    jump, cut = excess(rises), excess(drops)
    penalise(2.0 * max(jump, cut), "Jumps where it repeats" if jump > cut else "A sound is cut off at the end")

    # The beat: the steady pulse that fits the note starts best, counted in pulses per loop
    if seconds < 60.0:
        starts = np.maximum(rises[first:last] - np.median(rises[first:last]), 0.0)
        t = np.arange(len(starts)) / len(starts)

        def pulse(count):
            return np.exp(-2j * np.pi * np.outer(np.atleast_1d(count), t)) @ starts / (starts.sum() + 1e-9)

        counts = np.arange(max(1.0, seconds * 65 / 60), seconds * 190 / 60, 0.1)
        strongest = 0.0

        if len(counts) and starts[near:-near].max(initial=0.0) > 2.0:
            fits = np.abs(pulse(counts))
            around_best = np.abs(counts - counts[np.argmax(fits + 0.3 * np.abs(pulse(2.0 * counts)))]) <= 0.7
            strongest = fits[around_best].max()

        if strongest > 0.3:
            best = counts[around_best][np.argmax(fits[around_best])]
            whole = max((n for n in (int(np.floor(best)), int(np.ceil(best))) if n > 0), key=lambda n: abs(pulse(n)[0]))
            at_whole = pulse(whole)[0]

            penalise(2.0 * ramp(-abs(at_whole) / strongest, -0.95, -0.8), "The beat stumbles where it repeats")
            penalise(0.0 if whole % 4 == 0 else 1.0 if whole % 2 == 0 else 1.5, "Not a whole number of bars")
            penalise(ramp(abs(np.angle(at_whole)) / (2.0 * np.pi), 0.12, 0.3), "Starts off the beat")
        else:
            penalise(0.5, "No clear beat")

    # The whole
    eighths = [level_db(part) for part in np.array_split(x, 8)]
    parts = np.array([level_db(part) for part in np.array_split(x, 32)])
    penalise(2.0 * ramp(abs(np.mean(eighths[:2]) - np.mean(eighths[-2:])), 5.0, 18.0), "Start and end differ in loudness")
    longest = run = 0
    for quiet in parts < parts.max() - 40.0:
        run = run + 1 if quiet else 0
        longest = max(longest, run)
    penalise(1.5 * ramp(longest / 32, 0.2, 0.6), "Long silence")
    penalise(3.0 * ramp(seconds, 25.0, 75.0), "Long for a loop")
    penalise(1.5 * ramp(-seconds, -1.0, -0.4), "Very short")

    score = int(np.clip(np.floor(5.0 - sum(points for points, _ in penalties) + 0.5), 1, 5))
    return score, [reason for _, reason in sorted(penalties, reverse=True)] if score < 5 else []


# ------------------------------------------------------------------------------
# Genre and instruments

def mel_filters(count, size):
    """Triangular filters on Slaney's mel scale, each with an area of one."""
    knee, step = 1000.0 / (200.0 / 3.0), np.log(6.4) / 27.0
    top = knee + np.log(RATE / 2 / 1000.0) / step
    mels = np.linspace(0.0, top, count + 2)
    edges = np.where(mels >= knee, 1000.0 * np.exp(step * (mels - knee)), mels * 200.0 / 3.0)
    f = np.linspace(0.0, RATE / 2, size // 2 + 1)
    low, mid, high = edges[:-2, None], edges[1:-1, None], edges[2:, None]
    return np.maximum(0.0, np.minimum((f - low) / (mid - low), (high - f) / (high - mid))) * 2.0 / (high - low)


class Listener:
    """Discogs-EffNet, which hears music in pieces of 2 seconds."""

    def __init__(self, model):
        import onnxruntime

        options = onnxruntime.SessionOptions()
        options.log_severity_level = 3
        self.session = onnxruntime.InferenceSession(str(model), options, providers=["CPUExecutionProvider"])
        self.filters = mel_filters(96, 512).T

    def listen(self, x):
        """The average over the audio of its 400 style scores and of its 1280 features."""
        # A short loop is heard repeating. Of a long recording, five parts of 12 seconds are enough.
        if len(x) < 10 * RATE:
            x = np.tile(x, int(np.ceil(10 * RATE / len(x))))[:10 * RATE]
        parts = [x] if len(x) <= 60 * RATE else [x[int(s):int(s) + 12 * RATE] for s in np.linspace(0, len(x) - 12 * RATE, 5)]

        patches = []
        for part in parts:
            power = np.abs(np.fft.rfft(frames(np.pad(part, 256), 512, 256) * np.hanning(513)[:-1], axis=1)) ** 2
            mel = np.log10(1.0 + 10000.0 * (power @ self.filters)).astype(np.float32)
            patches += [mel[i:i + 128] for i in range(0, len(mel) - 127, 62)]

        styles, features = self.session.run(["activations", "embeddings"], {"melspectrogram": np.stack(patches)})
        return styles.mean(axis=0), features.mean(axis=0)


def pick_genre(scores, labels):
    """The best genre, and its best styles. Labels look like "Electronic---Deep House"."""
    pairs = [label.split("---") for label in labels]
    allowed = np.array([genre != "Non-Music" for genre, _ in pairs])
    scores = np.where(allowed, scores, 0.0)

    # A genre is as likely as its three best styles together
    genres = {genre for genre, _ in pairs}
    totals = {g: np.sort(scores[[p[0] == g for p in pairs]])[-3:].sum() for g in genres}
    genre = max(sorted(totals), key=totals.get)

    order = [i for i in np.argsort(-scores) if pairs[i][0] == genre]
    styles = [pairs[i][1] for i in order[:3] if scores[i] >= max(0.1, 0.5 * scores[order[0]])]
    return genre, styles or [pairs[order[0]][1]]


def pick_instruments(features, head, without=()):
    """Everything the classifier is sure enough of, the surest first."""
    chances = 1.0 / (1.0 + np.exp(-(features - head["mean"]) / head["scale"] @ head["weights"] - head["bias"]))
    margins = {}

    for name, chance, needed in zip(head["names"], chances, head["thresholds"]):
        if name not in without:
            margins[str(name)] = float(chance - needed)

    found = [name for name in sorted(margins, key=margins.get, reverse=True) if margins[name] >= 0.0]
    return found[:5]


# ------------------------------------------------------------------------------

def fetch(home, item):
    """Downloads a file unless it is there already. Returns where it is."""
    name, checksum, urls = item
    path = home / "models" / name

    if path.exists() and hashlib.sha256(path.read_bytes()).hexdigest() == checksum:
        return path

    path.parent.mkdir(parents=True, exist_ok=True)
    problem = "no address worked"

    for url in urls:
        try:
            with urllib.request.urlopen(url, timeout=30) as response:
                data = response.read()
        except OSError as error:
            problem = error
            continue

        if hashlib.sha256(data).hexdigest() == checksum:
            partial = path.with_suffix(".part")
            partial.write_bytes(data)
            partial.replace(path)
            return path

        problem = "the download was damaged"

    raise RuntimeError(f"Couldn't download {name}: {problem}")


def run_download(home):
    for i, item in enumerate((LABELS, MODEL)):
        fetch(home, item)
        say("PROGRESS", (i + 1) / 2)


def run_analyse(home, cells_file):
    cells = json.loads(Path(cells_file).read_text(encoding="utf-8"))
    listener = Listener(fetch(home, MODEL))
    labels = json.loads(fetch(home, LABELS).read_text(encoding="utf-8"))["classes"]
    head = dict(np.load(Path(__file__).resolve().parent / "instruments.npz"))
    genres = {}     # of files judged before, since the stems of a cell share one

    for i, cell in enumerate(cells):
        try:
            audio = read_wav(cell["wav"])
            score, reasons = score_loop(audio)
            result = {"loop_score": score, "loop_notes": reasons, "genre": "", "styles": [], "instruments": []}

            if reasons != ["Silent"]:
                styles, features = listener.listen(audio)
                source = cell.get("genre_wav")

                if source and source not in genres:
                    genres[source] = pick_genre(listener.listen(read_wav(source))[0], labels)

                result["genre"], result["styles"] = genres[source] if source else pick_genre(styles, labels)
                result["instruments"] = cell.get("instruments") or pick_instruments(features, head, cell.get("without", ()))

            say("RESULT", i, json.dumps(result))
        except Exception as error:      # noqa: BLE001      one bad file mustn't stop the rest
            say("FAILED", i, " ".join(str(error).split()) or type(error).__name__)

        say("PROGRESS", round((i + 1) / len(cells), 3))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--home", required=True, type=Path, help="where the models are kept")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("download")
    commands.add_parser("analyse").add_argument("cells")
    args = parser.parse_args()

    try:
        run_download(args.home) if args.command == "download" else run_analyse(args.home, args.cells)
    except Exception as error:      # noqa: BLE001
        say("ERROR", " ".join(str(error).split()) or type(error).__name__)
        return 1

    say("DONE")
    return 0


if __name__ == "__main__":
    sys.exit(main())
