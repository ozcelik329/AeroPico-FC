"""Repeat five ARM/servo/calibration orderings with mock time, sensors and storage.

Run from the project after PlatformIO native tests have installed Unity and MAVLink.
The test imports the flight fixture and actual main.cpp command handlers so that
future changes to the flight logic are exercised without maintaining a copy.
"""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

root = Path(__file__).resolve().parents[2]
deps = root / '.pio/libdeps/native'
flight = (root / 'test/test_flight_safety/test_flight_safety.cpp').read_text()
main = (root / 'src/main.cpp').read_text()
with TemporaryDirectory() as tmp:
    out = Path(tmp)
    (out / "flight_fixture.inc").write_text(flight[:flight.index('void test_preflight_')])
    (out / "command_handlers.inc").write_text(
        main[main.index('static WatchdogDecision evaluateWatchdogGate()'):main.index('static MavlinkModuleStatus moduleStatus()')]
    )
    cmd = ['g++', '-std=c++17', '-O1', '-fsanitize=undefined', '-fno-sanitize-recover=undefined',
           '-Wno-address-of-packed-member', '-DUNIT_TEST', '-DMAVLINK_PARAMS_ENABLED']
    for p in (root / 'test/native_include', root / 'src', deps / 'c_library_v2', deps / 'Unity/src', out):
        cmd.extend(['-I', str(p)])
    exe = str(out / 'stress')
    subprocess.run(cmd + [str(Path(__file__).with_suffix('.cpp')), str(deps / 'Unity/src/unity.c'),
                          '-o', exe], check=True)
    for i in range(1, 6):
        subprocess.run([exe, str(i)], check=True)
