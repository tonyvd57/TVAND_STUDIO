"""The DeFormer engine of the stem helper: up to 12 instruments instead of 4.

DeFormer (https://github.com/facebookresearch/DeFormer, CC-BY-NC 4.0, so for
non-commercial use only) is not part of this repository. fetch() downloads its
code and the smaller of its models from Meta, at a fixed version, and checks
that every file is the one this was written for.

It was made for data-centre graphics cards. Meta's own code handles all 12
instruments at once, which would need far more memory than an RTX 3050 has, so
save_memory() makes it work in small pieces. The result is the same.
"""

import hashlib
import sys
import urllib.request
from pathlib import Path

CODE_URL = "https://raw.githubusercontent.com/facebookresearch/DeFormer/479901744958475bca09d0c1e52ae088752fb056/"
CODE_FILES = {
    "LICENSE": "1b0556efdc7e72b17b706c041002c6cdc1e0aa257f5e5676ea0f887b2f0854ec",
    "deformer/__init__.py": "554f0d9e1a6dd15b04e5e0d35779d46bae0ba8852b0b430e9a8b032079a14863",
    "deformer/inference.py": "1839de9bf862427d175b2c88853d9eaaec8729d169bf59d17fafb17dbee784d1",
    "deformer/model/__init__.py": "e24ae6a9c90508aa5645617413bc29964c8ddbd36c34aec653598fdfff3b3b26",
    "deformer/model/blocks.py": "c54d0f99d6a840efecd2193df3fcd00cae3a908691a28bf823534f978f160288",
    "deformer/model/deformer.py": "e4e575d8d096bbd3f0b94f3a649c2fb51c6a4da7a58e7f9dac36cec4bde25bf6",
    "deformer/model/layers.py": "d99000a01507137754b5301ccdd1581714fd31c1e869dd679d1b3e042498423b",
    "deformer/model/sparse.py": "bc08abcebc98ff9f89b0967b67b85df05e4bcb627c4a32a97317a367ebac715f",
}

MODEL_URL = "https://huggingface.co/facebook/DeFormer/resolve/5e8783ca563f997dc697bc10c0241a1e42d63ee7/"
MODEL_FILE = "deformer_s.pt"
MODEL_SHA256 = "b29e871046261030f0d8a589d7d5f6db57b5779897cd9c0c4ede0c9f18dd2718"

# Levels of the loudest moment, compared to the mix's. On two test songs, instruments that weren't
# there came out at -39 to -54 dB, with a few doubtful ones around -32, and real ones above -25.
QUIET_DB = -30.0        # an instrument below this isn't really there
REST_DB = -20.0         # what no instrument accounts for gets a row above this; -21 to -30 is normal
MOMENT_SECONDS = 0.4


def folder(home):
    return Path(home) / "deformer"


def _sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            digest.update(chunk)
    return digest.hexdigest()


def _download(url, path, sha256, on_progress=lambda fraction: None):
    if path.exists() and _sha256(path) == sha256:
        return

    path.parent.mkdir(parents=True, exist_ok=True)
    part = path.with_name(path.name + ".part")

    with urllib.request.urlopen(url, timeout=60) as response, open(part, "wb") as f:
        total = int(response.headers.get("Content-Length") or 0)
        done = 0
        while chunk := response.read(1 << 18):
            f.write(chunk)
            done += len(chunk)
            if total:
                on_progress(done / total)

    if _sha256(part) != sha256:
        part.unlink()
        raise RuntimeError(f"{path.name} didn't download correctly. Please try again.")

    part.replace(path)


def fetch(home, on_progress):
    for name, sha256 in CODE_FILES.items():
        _download(CODE_URL + name, folder(home) / name, sha256)

    _download(MODEL_URL + MODEL_FILE, folder(home) / MODEL_FILE, MODEL_SHA256, on_progress)


def check_graphics_card():
    """Finds out during the set-up, not at the first cell, whether the card can be used."""
    import torch

    if not torch.cuda.is_available():
        raise RuntimeError("The graphics card can't be used. Update the NVIDIA driver, restart the PC and try again.")

    x = torch.ones(64, 64, device="cuda", dtype=torch.bfloat16)
    if float((x @ x).sum()) != 64.0 ** 3:
        raise RuntimeError("The graphics card gives wrong results. Update the NVIDIA driver, restart the PC and try again.")


def save_memory(model):
    """Makes the model work through its data in pieces, which gives the same result.

    The pieces don't depend on each other: attention looks along one axis of the
    audio at a time, the feed-forward layers at one point at a time, and the
    decoder at one instrument at a time."""
    import torch
    from deformer.model.blocks import PerSlotReadout
    from deformer.model.layers import ResidualAttention, ResidualMLP

    def in_pieces(module, inner):
        def forward(x):
            axis = 1 if x.dim() == 5 else 0             # 5: [batch, instrument, frequency, time, channel]
            step = 1 if x.dim() == 5 else 16
            for i in range(0, x.shape[axis], step):
                piece = x.narrow(axis, i, min(step, x.shape[axis] - i))
                piece += inner(module, piece)           # x is always a temporary copy
            return x
        return forward

    for module in model.modules():
        if isinstance(module, ResidualAttention):
            module.forward = in_pieces(module, lambda m, x: m.attn(m.norm(x), m.ids))
        elif isinstance(module, ResidualMLP):
            module.forward = in_pieces(module, lambda m, x: m.mlp(m.norm(x)))

    def decode(x, levels, rows_per_item, summed_readout=False):
        spectra = []
        for row in range(x.shape[0]):
            item, instrument = divmod(row, rows_per_item)
            h = x[row:row + 1]
            for fusion, upsample, (skip, sizes, sizes_in) in zip(model.fusions, model.upsamplers, reversed(levels)):
                h = fusion(h, skip[item:item + 1])
                if isinstance(upsample, PerSlotReadout):
                    upsample = upsample.slots[instrument]
                h = upsample(h, sizes, sizes_in)
            spectra.append(h)
        return torch.cat(spectra)

    model._decode = decode


def convert(wav, rate, out_rate, channels):
    """Stands in for demucs.audio.convert_audio, because Demucs isn't installed next to DeFormer."""
    import julius

    wav = wav.expand(channels, -1) if wav.shape[0] == 1 else wav[:channels]
    return julius.resample_frac(wav, rate, out_rate)


def loudest_moment_db(wav, sample_rate):
    """The level of the loudest moment, so that one short phrase counts as much as steady playing."""
    import torch

    size = min(wav.shape[1], int(MOMENT_SECONDS * sample_rate))
    power = wav.pow(2).mean(0)[None, None]
    moments = torch.nn.functional.avg_pool1d(power, size, max(1, size // 2), ceil_mode=True)
    return float(10.0 * torch.log10(moments.max() + 1e-12))


def pick_instruments(stems, mix, sample_rate):
    """The instruments that really play. What is left of the mix without them
    becomes "rest" when it is loud enough to be missed."""
    loudest = loudest_moment_db(mix, sample_rate)
    found = {name: wav for name, wav in stems.items()
             if loudest_moment_db(wav, sample_rate) > max(loudest + QUIET_DB, -80.0)}
    rest = mix - sum(found.values()) if found else mix

    if loudest_moment_db(rest, sample_rate) > max(loudest + REST_DB, -80.0):
        found["rest"] = rest

    return found


def separate(home, wav, on_progress):
    """Splits stereo audio at 44.1 kHz and returns {instrument: audio}."""
    import torch

    sys.path.insert(0, str(folder(home)))
    from deformer import Separator, load_model

    device = "cuda" if torch.cuda.is_available() else "cpu"
    model = load_model(folder(home) / MODEL_FILE, device)
    save_memory(model)
    separator = Separator(model)

    windows = len(separator._window_starts(max(wav.shape[1], model.cfg.segment_samples)))
    finished = [0]

    def count(*_):
        finished[0] += 1
        on_progress(finished[0] / windows)

    model.register_forward_hook(count)

    try:
        stems = separator.separate_tensor(wav)
    except torch.cuda.OutOfMemoryError:
        raise RuntimeError("The graphics card ran out of memory. Close other programs that use it, such as games "
                           "or a browser with many tabs, and try again.") from None

    return dict(zip(model.cfg.sources, stems))
