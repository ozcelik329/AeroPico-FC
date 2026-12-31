"""Check the full-day control and USB replay. No physical devices are accessed."""
import csv
import json
import sys
from pathlib import Path


def verify(directory):
    lines = (directory / "24h.log").read_text().splitlines()
    log = {a[0]: dict(i.split("=", 1) for i in a[1:] if "=" in i)
           for a in map(str.split, lines) if a}
    data = json.loads((directory / "24h.json").read_text())
    checks = {
        "CONTROL": "watchdog_expired_at_ms event_drops",
        "HEALTH": "imu_bad_ms estimator_bad_ms numeric_bad_ms mag_absent_ms baro_absent_ms rx_invalid_ms failsafe_ms battery_critical_ms",
        "ARM": "off absent_when_expected_ms",
        "PWM": "not_ready_ms out_of_range gas_nonidle_disarmed gas_idle_during_drive test_bad unexpected",
        "CDC": "observed_down_ms heartbeat_over_3s_ms gcs_lost_ms writes_dropped packets_dropped rx_rejected unhealthy_reports",
        "TRANSPORT": "usb_paused_samples pio_seq_gaps",
        "I2C": "mpu_failed mag_failed baro_failed",
        "PIO": "bytes_dropped missing_records bad_frames blackbox_dropped",
        "SBUS": "bytes_dropped"
    }
    for section, keys in checks.items():
        for key in keys.split():
            if int(log[section][key]):
                raise ValueError(f"{section}/{key} = {log[section][key]}")
    assert int(log["RUN"]["duration_ms"]) == 86400000
    assert int(log["CONTROL"]["iterations"]) == int(log["CONTROL"]["alarms"]) == 43200000
    assert int(log["PWM"]["frames"]) == 4320000
    assert int(log["END"]["preflight"]) == int(log["CALIBRATION"]["reloaded"]) == 1
    dma=log["MPU_DMA"]
    if dma["enabled"]=="1":
        assert int(dma["bursts"]) >= int(log["MPU6050"]["count"]) > 0
        assert dma["aborts"]=="0" and dma["active"]=="1"
    else:
        assert dma["bursts"]==dma["active"]=="0"
    with (directory / "24h.csv").open() as fh:
        count = 0
        for row in csv.DictReader(fh):
            assert int(row["ms"]) == 1000 * count and row["armed"] == "1"
            assert row["imu_ok"] == row["rx_valid"] == row["estimator_valid"] == "1"
            count += 1
        assert count == 86401
    for key in ("sequenceGaps", "badFrames", "partialFrames", "disconnects"):
        assert data[key] == 0, key
    for stream in ("rc", "attitude", "heartbeat", "sysStatus", "gpsRawInt", "param", "commandAck"):
        assert data["wire"][stream]["count"] == data["parser"][stream]["count"] > 0, stream
    assert data["wire"]["heartbeat"]["maxGapMs"] < 1100
    assert data["paramLists"]["complete"] == int(log["CDC"]["params_requested"]) == 5760
    assert not data["paramLists"]["incomplete"] and not data["paramLists"]["invalid"]
    print("PASS simulated_hours=24 iterations=43200000 usb_lists=5760",
          "max_hb_gap_ms=" + log["HEARTBEAT"]["max_gap_ms"],
          "gps_disabled=1 hardware=0")


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Assertions must be enabled")
    verify(Path(sys.argv[1]))
