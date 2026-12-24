import shutil
import sys
import zipfile
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 5:
        print("usage: merge_apk.py <base.apk> <classes.dex> <xposed-meta-dir> <output.apk>")
        return 2

    base_apk = Path(sys.argv[1])
    dex_file = Path(sys.argv[2])
    xposed_meta_dir = Path(sys.argv[3])
    output_apk = Path(sys.argv[4])

    output_apk.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(base_apk, output_apk)

    with zipfile.ZipFile(output_apk, "a", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.write(dex_file, "classes.dex", compress_type=zipfile.ZIP_STORED)
        for file_path in sorted(xposed_meta_dir.rglob("*")):
            if not file_path.is_file():
                continue
            relative_path = file_path.relative_to(xposed_meta_dir)
            archive.write(
                file_path,
                ("META-INF/xposed/" + relative_path.as_posix()),
            )

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
