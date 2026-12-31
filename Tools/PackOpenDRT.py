"""Repack Jed Smith's MIT OpenDRT v1.0.0 OCIO mini-config v2 zip for the GPU.

Run with Python 3.9+ and pass the original zip as the only argument.
This is an offline asset converter. No OCIO or Python runtime is used by UE.
"""

import bisect
import hashlib
import io
import struct
import sys
import zipfile
from pathlib import Path

ARCHIVE = "OpenDRT_v1.0.0_mini-config_v2"
SHA256 = "c1a60bb4bd77bc2ae9c897143f9036229d816a9009aed58cfd4c5933fe9f6cc1"
PRESETS = ("Default", "Colorful", "Umbra")
EDGE = 48
INTERVALS = 4096


def pack_shaper(source):
    # OCIO uses this T-LogE -> linear SPI1D in reverse, with linear interpolation.
    # Tabulate its inverse on a log grid covering negatives and the entire cube.
    values = list(map(float, source.split("{")[1].split("}")[0].split()))
    result = bytearray()
    for i in range(INTERVALS + 1):
        linear = (2 ** (20 * i / INTERVALS) - 17) / 1024
        upper = min(max(bisect.bisect_left(values, linear), 1), len(values) - 1)
        a, b = values[upper - 1:upper + 1]
        position = upper - 1 + (linear - a) / (b - a)
        encoded = -0.15 + 1.35 * position / (len(values) - 1)
        result.extend(struct.pack("<f", min(1, max(0, encoded))))
    return result


def pack(archive):
    data = archive.read_bytes()
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError(f"Expected the original {ARCHIVE}.zip")
    with zipfile.ZipFile(io.BytesIO(data)) as config:
        table = config.read(f"{ARCHIVE}/transfer_functions/oetf_filmlight_tloge_to_linear.spi1d")
        packed = pack_shaper(table.decode("ascii"))
        for preset in PRESETS:
            name = f"OpenDRT_v1.0.0_{preset}__filmlight-egamut2-tloge_to_rec1886.cube"
            lines = config.read(f"{ARCHIVE}/luts/{name}").splitlines()
            if lines[0] != f"LUT_3D_SIZE {EDGE}".encode() or len(lines) != EDGE**3 + 1:
                raise ValueError(f"Unexpected cube layout in {name}")
            for row in lines[1:]:
                # Red varies fastest. Two little-endian uints store RGB halfs and padding.
                packed.extend(struct.pack("<eeexx", *map(float, row.split())))
    output = Path(__file__).resolve().parents[1] / "Resources" / "OpenDRT.bin"
    output.parent.mkdir(exist_ok=True)
    output.write_bytes(packed)


if __name__ == "__main__":
    pack(Path(sys.argv[1]))
