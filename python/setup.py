import shutil
from pathlib import Path

from setuptools import Extension, setup
from setuptools.command.bdist_wheel import bdist_wheel
from setuptools.command.build_ext import build_ext
from setuptools.command.sdist import sdist

PACKAGE = Path(__file__).resolve().parent
C_ROOT = PACKAGE if (PACKAGE / "src").is_dir() else PACKAGE.parent
HEADERS = ["include/tinyzim.h", "src/internal.h"]
SOURCES = [
    "src/io.c",
    "src/archive.c",
    "src/entry.c",
    "src/content.c",
    "src/checksum.c",
    "src/codec.c",
]


def c_files(names):
    files = [C_ROOT / name for name in names]
    absent = [str(file) for file in files if not file.is_file()]
    if absent:
        raise FileNotFoundError(
            "tinyzim builds from its source package or from the folder python/ "
            "of its repository; absent: " + ", ".join(absent)
        )
    return [str(file) for file in files]


class BuildLibrary(build_ext):
    def get_ext_filename(self, name):
        return str(Path(*name.split("."))) + ".so"

    def build_extension(self, extension):
        extension.sources = c_files(SOURCES)
        extension.depends = c_files(HEADERS)
        extension.include_dirs = [str(C_ROOT / "include")]
        super().build_extension(extension)


class SourcePackage(sdist):
    def make_release_tree(self, base_dir, files):
        super().make_release_tree(base_dir, files)
        names = HEADERS + SOURCES
        for name, file in zip(names, c_files(names)):
            copy = Path(base_dir, name)
            copy.parent.mkdir(exist_ok=True)
            shutil.copyfile(file, copy)


class WheelForEachPython(bdist_wheel):
    def get_tag(self):
        return ("py3", "none", super().get_tag()[2])


setup(
    ext_modules=[
        Extension(
            "tinyzim._libtinyzim",
            sources=[],
            libraries=["zstd", "lzma"],
            extra_compile_args=["-std=c11", "-O2", "-fvisibility=hidden"],
        )
    ],
    cmdclass={
        "bdist_wheel": WheelForEachPython,
        "build_ext": BuildLibrary,
        "sdist": SourcePackage,
    },
)
