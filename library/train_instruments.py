"""Makes instruments.npz, the part of the analyser that names instruments. The app
doesn't run this; it is here so that the file can be made again.

It fits one logistic regression per instrument on the features that Discogs-EffNet
gives for two sets of audio:

- OpenMIC-2018 (Humphrey, Durand and McFee, ISMIR 2018, CC BY 4.0): 20,000 clips of
  finished music, each labelled for some of the instruments.
- MUSDB18-HQ (Rafii and others, 2019, for non-commercial use): songs with separate
  drums, bass, vocals and other parts. Without these the result hears drums in a lone
  bass line, because in finished music the two always come together.

Each regression uses the clips that say something about its own instrument. The part of
OpenMIC set aside for testing and a quarter of the songs aren't used for fitting, and
show how good the result is.

    pip install numpy onnxruntime pyarrow scikit-learn      (and ffmpeg on the PATH)
    python train_instruments.py MODEL.onnx DATA_DIR

DATA_DIR holds shard_train_0.parquet and shard_test_0.parquet from
https://huggingface.co/datasets/CPJKU/openmic, and any number of parts of
https://huggingface.co/datasets/danjacobellis/musdb18HQ named mus_*.parquet (numbers
00 to 39 in steps of 3 were used). Hearing all clips takes about half an hour, so the
features are kept in DATA_DIR.
"""

import io
import multiprocessing
import subprocess
import sys
import wave
import zlib
from pathlib import Path

import numpy as np

from analyse import RATE, Listener, level_db, resample

# In the order of OpenMIC's labels. Cymbals are left out in the end: they belong to the drums here.
NAMES = ["Accordion", "Banjo", "Bass", "Cello", "Clarinet", "Cymbals", "Drums", "Flute", "Guitar", "Mallets",
         "Mandolin", "Organ", "Piano", "Saxophone", "Synth", "Trombone", "Trumpet", "Ukulele", "Violin", "Vocals"]

PRECISION = 0.85        # an instrument is named when at least this share of such guesses is right
PENALTY = 500.0         # how strongly the regression is held back from fitting noise


def start(model):
    global listener
    listener = Listener(model)


def hear(mp3):
    raw = subprocess.run(["ffmpeg", "-v", "quiet", "-i", "pipe:0", "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"],
                         input=mp3, capture_output=True, check=False).stdout
    audio = np.frombuffer(raw, np.float32)
    return listener.listen(audio)[1] if len(audio) else np.zeros(1280, np.float32)


def load(model, data, part):
    """Features, labels (0..1) and which of the labels are known."""
    import pyarrow.parquet

    kept = data / f"{part}_features.npz"

    if not kept.exists():
        file = pyarrow.parquet.ParquetFile(data / f"shard_{part}_0.parquet")
        features, labels, known = [], [], []

        with multiprocessing.get_context("spawn").Pool(initializer=start, initargs=(model,)) as pool:
            for group in range(file.num_row_groups):
                rows = file.read_row_group(group).to_pydict()
                features += pool.map(hear, rows["mp3_bytes"], 8)
                labels += rows["true"]
                known += rows["mask"]
                print(part, len(features), flush=True)

        np.savez(kept, features=features, labels=labels, known=known)

    d = np.load(kept)
    return d["features"], d["labels"] >= 0.5, d["known"] > 0


def hear_songs(path):
    """Pieces of 8 seconds from the songs in a part of MUSDB, each with some of its
    stems at random. Returns features, labels, which are known, and song names."""
    import pyarrow.parquet

    rows = pyarrow.parquet.ParquetFile(path).read().to_pydict()
    songs = {}

    for file, stem, audio in zip(rows["path"], rows["instrument"], rows["audio"]):
        if stem != "mixture":
            songs.setdefault(file.split("/")[-2], {})[stem] = audio["bytes"]

    result = []

    for song, stems in songs.items():
        random = np.random.default_rng(zlib.crc32(song.encode()))
        audio = {}

        for stem, data in stems.items():
            with wave.open(io.BytesIO(data)) as w:
                rate = w.getframerate()
                audio[stem] = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, w.getnchannels()).mean(axis=1, dtype=np.float32) / 32768

        length = min(len(a) for a in audio.values())

        for _ in range(60):
            start = random.integers(0, max(1, length - 8 * rate))
            chosen = random.permutation(sorted(audio))[:random.integers(1, len(audio) + 1)]
            pieces = {stem: audio[stem][start:start + 8 * rate] for stem in chosen}
            mix = sum(pieces.values())

            if level_db(mix) < -40.0:
                continue

            # The other part holds unknown instruments; without it, all are known
            labels, known = np.zeros(len(NAMES), bool), np.full(len(NAMES), "other" not in chosen)

            for stem, name in (("drums", "Drums"), ("bass", "Bass"), ("vocals", "Vocals")):
                level = level_db(pieces[stem]) - level_db(mix) if stem in pieces else -100.0
                labels[NAMES.index(name)] = level > -25.0
                known[NAMES.index(name)] = level > -25.0 or level < -45.0

            result.append((listener.listen(resample(mix, rate).astype(np.float32))[1], labels, known, song))

    return result


def load_songs(model, data):
    kept = data / "songs_features.npz"

    if not kept.exists():
        parts = sorted(str(p) for p in data.glob("mus_*.parquet"))

        with multiprocessing.get_context("spawn").Pool(2, initializer=start, initargs=(model,)) as pool:
            pieces = [piece for part in pool.map(hear_songs, parts, 1) for piece in part]

        features, labels, known, songs = zip(*pieces)
        np.savez(kept, features=features, labels=labels, known=known, songs=songs)

    d = np.load(kept)
    return d["features"], d["labels"], d["known"], d["songs"]


def main():
    from sklearn.linear_model import LogisticRegression
    from sklearn.metrics import average_precision_score, precision_recall_curve
    from sklearn.model_selection import GroupKFold, cross_val_predict

    model, data = sys.argv[1], Path(sys.argv[2])
    x, y, known = load(model, data, "train")
    x_test, y_test, known_test = load(model, data, "test")
    x_songs, y_songs, known_songs, songs = load_songs(model, data)
    aside = np.array([zlib.crc32(str(song).encode()) % 4 == 0 for song in songs])
    print(f"{len(set(songs[~aside]))} songs to learn from, {len(set(songs[aside]))} to test with")

    groups = np.concatenate([np.arange(len(x)).astype(str), songs[~aside]])
    x, y = np.concatenate([x, x_songs[~aside]]), np.concatenate([y, y_songs[~aside]])
    known = np.concatenate([known, known_songs[~aside]])
    x_songs, y_songs, known_songs = x_songs[aside], y_songs[aside], known_songs[aside]

    mean, scale = x.mean(axis=0), x.std(axis=0) + 1e-6
    x, x_test, x_songs = ((features - mean) / scale for features in (x, x_test, x_songs))
    weights, bias, thresholds, quality = [], [], [], []

    for i, name in enumerate(NAMES):
        if name == "Cymbals":
            continue

        rows, rows_test = known[:, i], known_test[:, i]
        regression = LogisticRegression(alpha=PENALTY, max_iter=1000)

        # The threshold comes from guesses about clips that weren't fitted on
        guesses = cross_val_predict(regression, x[rows], y[rows, i], groups=groups[rows], cv=GroupKFold(4), method="predict_proba")[:, 1]
        precision, _, levels = precision_recall_curve(y[rows, i], guesses)
        enough = np.flatnonzero(precision[:-1] >= PRECISION)
        threshold = max(0.5, levels[enough[0]] if len(enough) else 1.0)

        regression.fit(x[rows], y[rows, i])
        chances = regression.predict_proba(x_test[rows_test])[:, 1]
        truth, named = y_test[rows_test, i], chances >= threshold
        quality.append(average_precision_score(truth, chances))
        print(f"{name:10} average precision {quality[-1]:.2f}   named from {threshold:.2f}: "
              f"right {truth[named].mean() if named.any() else 0:.0%}, found {named[truth].mean():.0%}", end="")

        rows = known_songs[:, i]
        truth, named = y_songs[rows, i], regression.predict_proba(x_songs[rows])[:, 1] >= threshold
        print(f"   in stems: wrongly named in {named[~truth].mean():.0%}"
              + (f", found {named[truth].mean():.0%}" if truth.any() else ""))

        weights.append(regression.coef_[0])
        bias.append(regression.intercept_[0])
        thresholds.append(threshold)

    print(f"mean average precision {np.mean(quality):.3f}")
    np.savez_compressed(Path(__file__).with_name("instruments.npz"), names=np.array([name for name in NAMES if name != "Cymbals"]), mean=mean.astype(np.float32),
                        scale=scale.astype(np.float32), weights=np.array(weights, np.float32).T,
                        bias=np.array(bias, np.float32), thresholds=np.array(thresholds, np.float32))


if __name__ == "__main__":
    main()
