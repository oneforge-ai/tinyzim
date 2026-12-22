from pathlib import Path

from setuptools import Extension, setup
from setuptools.command.build_ext import build_ext

REPOSITORY = Path(__file__).resolve().parent.parent
HEADERS = ["include/tinyzim.h", "src/internal.h"]
SOURCES = ["io.c", "archive.c", "entry.c", "content.c", "checksum.c", "codec.c"]


class BuildLibrary(build_ext):
    def get_ext_filename(self, name):
        return str(Path(*name.split("."))) + ".so"

    def build_extension(self, extension):
        sources = [REPOSITORY / "src" / name for name in SOURCES]
        absent = [str(source) for source in sources if not source.is_file()]
        if absent:
            raise FileNotFoundError(
                "tinyzim builds from the folder python/ of its repository; "
                "absent: " + ", ".join(absent)
            )
        extension.sources = [str(source) for source in sources]
        extension.depends = [str(REPOSITORY / header) for header in HEADERS]
        extension.include_dirs = [str(REPOSITORY / "include")]
        super().build_extension(extension)


setup(
    ext_modules=[
        Extension(
            "tinyzim._libtinyzim",
            sources=[],
            libraries=["zstd", "lzma"],
            extra_compile_args=["-std=c11", "-O2", "-fvisibility=hidden"],
        )
    ],
    cmdclass={"build_ext": BuildLibrary},
)
