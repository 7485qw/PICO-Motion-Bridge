"""Assemble the build-tools resource package, DEX, and ARM64 libraries."""

from pathlib import Path
import sys
import zipfile


def main(work: Path) -> None:
    with zipfile.ZipFile(work / "resources.apk") as resources:
        with zipfile.ZipFile(work / "unsigned.apk", "w") as apk:
            for name in resources.namelist():
                apk.writestr(resources.getinfo(name), resources.read(name))
            for dex in sorted((work / "dex").glob("classes*.dex")):
                apk.write(dex, dex.name, zipfile.ZIP_DEFLATED)
            for library in sorted((work / "lib").glob("*.so")):
                apk.write(library, f"lib/arm64-v8a/{library.name}", zipfile.ZIP_STORED)


if __name__ == "__main__":
    main(Path(sys.argv[1]))
