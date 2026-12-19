"""Stage the x64 OpenSSL SDK and redistributables for the Windows build."""
import argparse
import hashlib
import io
from pathlib import Path
import urllib.request
import zipfile


TAG = "openssl-bin-3.5.10"
URL = f"https://codeload.github.com/python/cpython-bin-deps/zip/refs/tags/{TAG}"
SHA256 = "4ca5d23ea6b3f47f12b965bd4044276e46e6ef16396f46b98b1377265627e33c"


def stage(archive, sdk, runtime):
    if hashlib.sha256(archive).hexdigest() != SHA256:
        raise ValueError(f"Unexpected archive digest for {TAG}")
    prefix = f"cpython-bin-deps-{TAG}/amd64/"
    with zipfile.ZipFile(io.BytesIO(archive)) as z:
        files = {name: sdk / name for entry in z.namelist()
                 if entry.startswith(prefix + "include/") and not entry.endswith("/")
                 for name in [entry[len(prefix):]]}
        for lib in ("libcrypto", "libssl"):
            files[lib + ".lib"] = sdk / "lib" / (lib + ".lib")
            files[lib + "-3.dll"] = runtime / (lib + "-3.dll")
        files["LICENSE.txt"] = runtime / "OpenSSL-LICENSE.txt"
        for name, path in files.items():
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(z.read(prefix + name))
    print(f"{TAG} verified. SDK at {sdk}, runtime at {runtime}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--archive", type=Path, help="Use the same pinned ZIP offline")
    args = parser.parse_args()
    if args.archive:
        data = args.archive.read_bytes()
    else:
        with urllib.request.urlopen(URL, timeout=90) as response:
            data = response.read()
    stage(data, args.sdk, args.runtime)
