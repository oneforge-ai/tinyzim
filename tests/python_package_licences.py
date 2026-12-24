import sys
import zipfile
from email.parser import BytesParser
from pathlib import Path

LICENSE = Path(__file__).resolve().parent.parent / "LICENSE"
EXPRESSION = "MIT AND BSD-3-Clause AND 0BSD"
DECODER_LICENCES = {
    "licenses/zstd-LICENSE.txt": (b"BSD License", b"For Zstandard software"),
    "licenses/xz-COPYING.0BSD.txt": (b"with or without fee is hereby granted",),
}


def faults(wheel):
    with zipfile.ZipFile(wheel) as archive:
        contents = {name: archive.read(name) for name in archive.namelist()}
    metadata_name = next(name for name in contents if name.endswith(".dist-info/METADATA"))
    folder = metadata_name.removesuffix("METADATA") + "licenses/"
    metadata = BytesParser().parsebytes(contents[metadata_name])
    if metadata["License-Expression"] != EXPRESSION:
        yield f"the licence is {metadata['License-Expression']}, not {EXPRESSION}"
    if contents.get(folder + "LICENSE") != LICENSE.read_bytes():
        yield "the licence of tinyzim is absent or different"
    for name, phrases in DECODER_LICENCES.items():
        text = contents.get(folder + name, b"")
        if not all(phrase in text for phrase in phrases):
            yield f"{name} is absent or is not the licence"
        if name not in metadata.get_all("License-File", []):
            yield f"the metadata does not name {name}"


found = [f"{Path(wheel).name}: {fault}" for wheel in sys.argv[1:] for fault in faults(wheel)]
if found:
    sys.exit("\n".join(found))
