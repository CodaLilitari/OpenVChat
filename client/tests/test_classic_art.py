"""Compare Classic's real toolbar in several Windows Asset Setup layouts.

Run with a built test_classic_ui.exe and the directory containing the user's
original Microsoft V-Chat 2.0.0.220. No stock artwork is shipped with the test.
"""
# Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def check(driver, original, folder):
    data = (original / "vchat20.exe").read_bytes()
    if hashlib.sha256(data).hexdigest() != "59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412":
        raise ValueError("This check needs the original 2.0.0.220 client")
    direct = folder / "Installed"
    assets = folder / "World files"
    imported = folder / "Imported"
    bins = imported / "Binaries"
    invalid = folder / "Different"
    for path in (direct, assets, bins, invalid):
        path.mkdir(parents=True)
    for path in (direct, bins):
        (path / "vchat20.exe").write_bytes(data)
    (invalid / "vchat20.exe").write_bytes(bytes(len(data)))
    env = dict(os.environ)
    for key in ("OPENVCHAT_TEST_SCALE", "OPENVCHAT_TEST_HIGH_CONTRAST", "OPENVCHAT_TEST_BINARIES"):
        env.pop(key, None)

    def render(root, binaries="", contrast=False):
        image = folder / "toolbar.bmp"
        values = dict(env, OPENVCHAT_TEST_BINARIES=str(binaries))
        if contrast:
            values["OPENVCHAT_TEST_HIGH_CONTRAST"] = "1"
        subprocess.run([driver, image, root, "--toolbar"], env=values, cwd=folder,
                       timeout=15, check=True)
        return hashlib.sha256(image.read_bytes()).hexdigest()

    for percent in (100, 150):
        if percent == 150:
            env["OPENVCHAT_TEST_SCALE"] = "1.5"
        reference = render(direct)
        fallback = render(assets)
        configured = render(assets, bins)
        print(f"{percent}%  installed {reference}  fallback {fallback}  configured {configured}", flush=True)
        assert reference != fallback, "original strip not displayed"
        assert configured == reference, "configured binaries folder ignored"
        assert render(imported) == reference, "Binaries below the selected root ignored"
        assert render(assets, invalid) == fallback, "different executable used"
        assert render(direct, invalid) == reference, "invalid binaries masked valid installation"
        assert render(invalid, bins) == reference, "invalid installation masked valid binaries"
        contrast = render(assets, bins, True)
        assert contrast != reference and contrast == render(assets, "", True)
        print(f"{percent}%  PASS installed, split, imported, missing, mismatched, recovery, contrast")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="classic-art-") as tmp:
        check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(tmp))
