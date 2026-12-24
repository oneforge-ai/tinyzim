import os
from itertools import product, takewhile
from string import ascii_lowercase

LETTERS = ascii_lowercase.encode()


def files_of_archive(name):
    return list(takewhile(os.path.exists, _chunk_names(name))) or [name]


def read_before_end(files, distance, length):
    sizes = [os.path.getsize(file) for file in files]
    offset = sum(sizes) - distance
    data = b""
    for name, size in zip(files, sizes):
        if offset < size and len(data) < length:
            with open(name, "rb") as file:
                file.seek(offset)
                data += file.read(length - len(data))
            offset = size
        offset -= size
    return data


def _chunk_names(name):
    if name[-6:-2] != b".zim" or not all(byte in LETTERS for byte in name[-2:]):
        return ()
    return (name[:-2] + bytes(letters) for letters in product(LETTERS, repeat=2))
