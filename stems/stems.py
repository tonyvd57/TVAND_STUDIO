"""Splits a piece of audio into stems with Demucs or DeFormer, for TVAND Studio.

The app runs this in the background with its own private Python and reads the
lines it prints:

    PROGRESS <0..1>
    STEM <name> <file name>         one per stem. Demucs: drums, bass, vocals, other.
                                    DeFormer: its 12 instruments, and "rest" for what is left
    GUESS <Guitar|Piano|Melodic>    what the "other" stem of Demucs sounds like
    DONE
    ERROR <message>

Usage:
    stems.py --home DIR [--engine demucs|deformer] download
    stems.py --home DIR [--engine demucs|deformer] separate IN.wav OUT_DIR --start S --length N [--keep-silent]

IN.wav may hold extra audio around the part that is wanted, which gives the
separation some context at the edges. --start is where the wanted part begins
and --length how long it is, both in samples of IN.wav.
"""

import argparse
import os
import random
import struct
import sys
from pathlib import Path

STEM_MODEL = "htdemucs"         # drums, bass, other, vocals
GUESS_MODEL = "htdemucs_6s"     # also knows guitar and piano

SILENCE_DB = -50.0              # a stem quieter than this next to the mix is left out
GUESS_SHARE = 0.5               # guitar or piano must hold this much of the melodic stem to name it


def say(*words):
    print(*words, flush=True)


def level_db(wav):
    """Average level over the whole piece, in dB."""
    import torch
    return float(10.0 * torch.log10(wav.pow(2).mean() + 1e-12))


def pick_audible(stems, mix):
    """The stems that are more than the faint leftovers of the other instruments."""
    floor = level_db(mix) + SILENCE_DB
    return {name: wav for name, wav in stems.items() if level_db(wav) > max(floor, -80.0)}


def guess_from_parts(parts):
    """Names the melodic stem from its split into guitar, piano and the rest."""
    energy = {name: float(wav.pow(2).sum()) for name, wav in parts.items()}
    total = sum(energy.values())

    if total > 0.0:
        for name in ("guitar", "piano"):
            if energy.get(name, 0.0) / total >= GUESS_SHARE:
                return name.capitalize()

    return "Melodic"


def write_wav(path, wav, sample_rate):
    """32-bit float, so a stem that peaks above full scale isn't clipped."""
    channels, frames = wav.shape
    data = wav.t().contiguous().cpu().numpy().astype("<f4").tobytes()
    fmt = struct.pack("<HHIIHHH", 3, channels, sample_rate, sample_rate * channels * 4, channels * 4, 32, 0)
    fact = struct.pack("<I", frames)
    body = b"WAVE" + b"".join(tag + struct.pack("<I", len(chunk)) + chunk
                              for tag, chunk in ((b"fmt ", fmt), (b"fact", fact), (b"data", data)))
    Path(path).write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)


def separate(wav, model_name, on_progress):
    """Runs a model over 44.1 kHz stereo audio and returns {stem name: audio}."""
    from demucs.api import Separator

    finished = [0]
    hop = [1.0]

    def callback(info):
        if info["state"] == "end":
            finished[0] += 1
            on_progress(min(1.0, finished[0] * hop[0] / max(1, info["audio_length"])))

    separator = Separator(model=model_name, shifts=1, overlap=0.25, callback=callback)
    segment = float(getattr(separator.model, "max_allowed_segment", 7.8))
    hop[0] = segment * 0.75 * separator.samplerate
    return separator.separate_tensor(wav)[1]


def run_separate(args):
    import sphn
    import torch

    if args.engine == "deformer":
        from deformer_stems import convert as convert_audio
    else:
        from demucs.audio import convert_audio

    random.seed(0)      # Demucs shifts the audio by a random amount; keep results repeatable
    data, rate = sphn.read(args.input)
    rate = int(rate)
    out_rate = 44100
    wav = convert_audio(torch.from_numpy(data), rate, out_rate, 2)

    first = round(args.start * out_rate / rate)
    count = round(args.length * out_rate / rate)

    def cut(w):
        w = w[:, first:first + count]
        return torch.nn.functional.pad(w, (0, count - w.shape[1]))

    if float(wav.abs().max()) < 1e-5:
        raise RuntimeError("This cell is silent, so there is nothing to split.")

    out = Path(args.output)
    out.mkdir(parents=True, exist_ok=True)

    def save(stems):
        for name, w in stems.items():
            write_wav(out / f"{name}.wav", w, out_rate)
            say("STEM", name, f"{name}.wav")

    say("PROGRESS", 0.02)

    if args.engine == "deformer":
        import deformer_stems

        full = deformer_stems.separate(args.home, wav, lambda p: say("PROGRESS", round(0.05 + 0.93 * p, 3)))
        save(deformer_stems.pick_instruments({name: cut(w) for name, w in full.items()}, cut(wav), out_rate))
        return

    full = separate(wav, STEM_MODEL, lambda p: say("PROGRESS", round(0.05 + 0.55 * p, 3)))
    stems = {name: cut(w) for name, w in full.items()}
    audible = pick_audible(stems, cut(wav))

    if not args.keep_silent:
        stems = audible

    save(stems)

    if "other" in audible:
        # Only a name depends on this, so a failure here must not lose the stems
        guess = "Melodic"
        try:
            parts = separate(full["other"], GUESS_MODEL, lambda p: say("PROGRESS", round(0.62 + 0.36 * p, 3)))
            guess = guess_from_parts({name: cut(w) for name, w in parts.items()})
        except Exception as error:      # noqa: BLE001
            print("Couldn't guess the instrument:", error, file=sys.stderr, flush=True)
        say("GUESS", guess)


def run_download(args):
    """Fetches the models. With Hugging Face off, Demucs gets them from its
    original server, as single files with a checksum. Hugging Face is the spare."""
    if args.engine == "deformer":
        import deformer_stems

        deformer_stems.check_graphics_card()
        deformer_stems.fetch(args.home, lambda p: say("PROGRESS", round(p, 3)))
        return

    from demucs.pretrained import get_model
    from huggingface_hub import constants

    for i, name in enumerate((STEM_MODEL, GUESS_MODEL)):
        try:
            get_model(name)
        except Exception:       # noqa: BLE001
            constants.HF_HUB_OFFLINE = False
            get_model(name)
        say("PROGRESS", (i + 1) / 2)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--home", required=True, help="where the models are kept")
    parser.add_argument("--engine", choices=("demucs", "deformer"), default="demucs")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("download")
    sep = commands.add_parser("separate")
    sep.add_argument("input")
    sep.add_argument("output")
    sep.add_argument("--start", type=int, required=True)
    sep.add_argument("--length", type=int, required=True)
    sep.add_argument("--keep-silent", action="store_true", help="also return stems without sound (Demucs only)")
    args = parser.parse_args()

    sys.path.insert(0, str(Path(__file__).resolve().parent))    # Python's isolated mode leaves it out

    # Must be set before Demucs is imported
    models = Path(args.home) / "models"
    os.environ["HF_HOME"] = str(models / "hf")
    os.environ["TORCH_HOME"] = str(models / "torch")
    os.environ["HF_HUB_DISABLE_PROGRESS_BARS"] = "1"
    os.environ["HF_HUB_DISABLE_SYMLINKS_WARNING"] = "1"
    os.environ["HF_HUB_DISABLE_TELEMETRY"] = "1"

    os.environ["HF_HUB_OFFLINE"] = "1"      # separating never needs the internet; see run_download

    try:
        run_download(args) if args.command == "download" else run_separate(args)
    except Exception as error:      # noqa: BLE001
        say("ERROR", " ".join(str(error).split()) or type(error).__name__)
        return 1

    say("DONE")
    return 0


if __name__ == "__main__":
    sys.exit(main())
