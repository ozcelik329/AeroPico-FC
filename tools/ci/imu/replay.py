"""Run synthetic IMU experiments against a local AeroPico-FC source tree, without a board."""
from pathlib import Path
import argparse
import subprocess
import tempfile

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--root", type=Path, default=here.parents[2],
                    help="Source tree with src and test/native_include")
root = parser.parse_args().root.resolve()
with tempfile.TemporaryDirectory() as directory:
    for name in ("temp_gyro", "moving_cal", "cadence", "convergence"):
        binary = Path(directory) / name
        print(f"\n{name} (synthetic input)", flush=True)
        subprocess.run(["g++", "-std=c++17", "-DUNIT_TEST", "-O2", "-fno-fast-math",
                        "-I", str(root / "src"), "-I", str(root / "test/native_include"),
                        str(here / (name + ".cpp")), "-o", str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
