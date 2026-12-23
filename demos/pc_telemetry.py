#!/usr/bin/env python3
"""Publish local PC telemetry into the SGRN PCStatus gateway data block.

This is a read-only development/demo collector. It never executes commands or
writes to the host; it only reads psutil metrics and POSTs a typed JSON merge
to the gateway's semantic /data endpoint.

Usage:
    python3 demos/pc_telemetry.py --once
    python3 demos/pc_telemetry.py --interval 1

The collector expects the pc_monitor gateway scenario on localhost:8000.
Install its only extra dependency with: python3 -m pip install psutil
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import sys
import subprocess
import time
import urllib.error
import urllib.request
import webbrowser
from pathlib import Path
from typing import Any, Dict, Optional, Tuple

try:
    import psutil
except ImportError as exc:  # pragma: no cover - exercised by deployment users
    raise SystemExit("psutil is required: python3 -m pip install psutil") from exc

ROOT = Path(__file__).resolve().parents[1]
SCENARIO = ROOT / "sgrn/lib/gateway/simulations/pc_monitor/gateway.json"


def _temperature() -> Tuple[float, bool]:
    """Return the first usable system temperature, if the OS exposes one."""
    try:
        sensors = psutil.sensors_temperatures(fahrenheit=False)
        for entries in sensors.values():
            for entry in entries:
                if entry.current is not None:
                    return float(entry.current), True
    except (AttributeError, OSError, PermissionError):
        pass
    return 0.0, False


def _counters() -> Tuple[int, int, int, int]:
    disk = psutil.disk_io_counters()
    net = psutil.net_io_counters()
    return (
        int(disk.read_bytes if disk else 0),
        int(disk.write_bytes if disk else 0),
        int(net.bytes_recv if net else 0),
        int(net.bytes_sent if net else 0),
    )


def collect(previous: Optional[Tuple[float, Tuple[int, int, int, int]]], sequence: int) -> Tuple[Dict[str, Any], Tuple[float, Tuple[int, int, int, int]]]:
    now = time.monotonic()
    counters = _counters()
    elapsed = max(now - previous[0], 1e-6) if previous else 1.0

    def rate(current: int, index: int) -> float:
        if not previous:
            return 0.0
        return max(0.0, (current - previous[1][index]) / elapsed / 1_000_000.0)

    temp, temp_valid = _temperature()
    payload: Dict[str, Any] = {
        "cpu_util_pct": round(float(psutil.cpu_percent(interval=0.1)), 3),
        "load_1m": round(float(os.getloadavg()[0]), 3) if hasattr(os, "getloadavg") else 0.0,
        "memory_util_pct": round(float(psutil.virtual_memory().percent), 3),
        "disk_util_pct": round(float(psutil.disk_usage(os.path.abspath(os.sep)).percent), 3),
        "disk_read_mb_s": round(rate(counters[0], 0), 3),
        "disk_write_mb_s": round(rate(counters[1], 1), 3),
        "network_rx_mb_s": round(rate(counters[2], 2), 3),
        "network_tx_mb_s": round(rate(counters[3], 3), 3),
        "process_count": len(psutil.pids()),
        "uptime_s": max(0, int(time.time() - psutil.boot_time())),
        "temperature_c": round(temp, 3),
        "temperature_valid": temp_valid,
        "collector_healthy": True,
        "sample_sequence": sequence,
    }
    return payload, (now, counters)


def publish(base_url: str, payload: Dict[str, Any], token: Optional[str], timeout: float) -> None:
    request = urllib.request.Request(
        base_url.rstrip("/") + "/data",
        data=json.dumps({"PCStatus": payload}).encode("utf-8"),
        method="POST",
        headers={
            "Content-Type": "application/json",
            "Accept": "application/json",
            **({"Authorization": f"Bearer {token}"} if token else {}),
        },
    )
    with urllib.request.urlopen(request, timeout=timeout) as response:
        if response.status < 200 or response.status >= 300:
            raise RuntimeError(f"gateway returned HTTP {response.status}")


def collector_main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gateway", default="http://127.0.0.1:8000")
    parser.add_argument("--interval", type=float, default=1.0)
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--token", default=os.getenv("SGRN_GATEWAY_TOKEN"))
    parser.add_argument("--once", action="store_true")
    args = parser.parse_args(argv)
    if args.interval <= 0:
        parser.error("--interval must be positive")

    previous = None
    sequence = 0
    while True:
        try:
            payload, previous = collect(previous, sequence)
            publish(args.gateway, payload, args.token, args.timeout)
            print(json.dumps({"PCStatus": payload}, separators=(",", ":")), flush=True)
            sequence = (sequence + 1) & 0xFFFFFFFF
        except (OSError, urllib.error.URLError, urllib.error.HTTPError, RuntimeError) as exc:
            print(f"pc_telemetry: publish failed: {exc}", file=sys.stderr, flush=True)
        if args.once:
            return 0
        time.sleep(args.interval)


def _gateway_binary(explicit: Optional[str]) -> Path:
    candidates = []
    if explicit:
        candidates.append(Path(explicit))
    for relative in (
        ".build/linux/x86_64/release/gateway",
        ".dist/linux-static/bin/gateway",
        ".prefix/bin/gateway",
    ):
        candidates.append(ROOT / relative)
    path_binary = shutil.which("gateway")
    if path_binary:
        candidates.append(Path(path_binary))
    for candidate in candidates:
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return candidate.resolve()
    raise FileNotFoundError(
        "gateway binary not found; build it yourself or pass --gateway-bin /path/to/gateway"
    )


def _wait_gateway(url: str, process: Optional[subprocess.Popen], timeout: float = 15.0) -> None:
    deadline = time.monotonic() + timeout
    last_error = "not ready"
    while time.monotonic() < deadline:
        if process is not None and process.poll() is not None:
            raise RuntimeError(f"gateway exited during startup with status {process.returncode}")
        try:
            request = urllib.request.Request(url.rstrip("/") + "/registry")
            with urllib.request.urlopen(request, timeout=1.0) as response:
                if 200 <= response.status < 300:
                    return
        except (OSError, urllib.error.URLError, urllib.error.HTTPError) as exc:
            last_error = str(exc)
        time.sleep(0.25)
    raise TimeoutError(f"gateway did not become ready at {url}: {last_error}")


def launch_main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(
        description="Start the PC-01 gateway, telemetry collector, and local interfaces."
    )
    parser.add_argument("--gateway", default="http://127.0.0.1:8000")
    parser.add_argument("--gateway-bin", help="explicit gateway executable")
    parser.add_argument("--gateway-config", default=str(SCENARIO))
    parser.add_argument("--interval", type=float, default=1.0)
    parser.add_argument("--timeout", type=float, default=5.0)
    parser.add_argument("--token", default=os.getenv("SGRN_GATEWAY_TOKEN"))
    parser.add_argument("--platform-url", default="https://localhost/sgrn/")
    parser.add_argument("--prompt-url", default="https://localhost/sgrn/prompt/")
    parser.add_argument("--no-browser", action="store_true")
    parser.add_argument("--no-prompt", action="store_true", help="do not open the prompt interface")
    parser.add_argument("--collector-only", action="store_true", help="assume the gateway is already running")
    args = parser.parse_args(argv)
    if args.interval <= 0:
        parser.error("--interval must be positive")

    gateway_process: Optional[subprocess.Popen] = None
    collector_process: Optional[subprocess.Popen] = None
    try:
        if args.collector_only:
            _wait_gateway(args.gateway, None)
        else:
            gateway = _gateway_binary(args.gateway_bin)
            gateway_process = subprocess.Popen([str(gateway), args.gateway_config], cwd=ROOT)
            _wait_gateway(args.gateway, gateway_process)

        collector_args = [
            sys.executable,
            str(Path(__file__).resolve()),
            "--collector-only-internal",
            "--gateway", args.gateway,
            "--interval", str(args.interval),
            "--timeout", str(args.timeout),
        ]
        if args.token:
            collector_args.extend(["--token", args.token])
        collector_process = subprocess.Popen(collector_args, cwd=ROOT)

        print(f"PC telemetry: {args.gateway}/data/PCStatus")
        print(f"Gateway dashboard: {args.gateway}/")
        print(f"Platform login: {args.platform_url}")
        print(f"Prompt interface (after login): {args.prompt_url}")
        print("Document upload: use the datastore Drive interface; LLM execution is disabled.")
        print("Press Ctrl+C to stop the demo.")
        if not args.no_browser:
            webbrowser.open(args.gateway + "/")
            if not args.no_prompt:
                webbrowser.open(args.platform_url)
                webbrowser.open(args.prompt_url + "/")
        while True:
            if gateway_process and gateway_process.poll() is not None:
                raise RuntimeError(f"gateway exited with status {gateway_process.returncode}")
            if collector_process.poll() is not None:
                raise RuntimeError(f"collector exited with status {collector_process.returncode}")
            time.sleep(0.5)
    except KeyboardInterrupt:
        return 0
    finally:
        for process in (collector_process, gateway_process):
            if process and process.poll() is None:
                process.terminate()
        for process in (collector_process, gateway_process):
            if process:
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def main() -> int:
    # The public command is the complete demo launcher. The private marker is
    # used only by the launcher when it starts its child collector process.
    if "--collector-only-internal" in sys.argv:
        args = [arg for arg in sys.argv[1:] if arg != "--collector-only-internal"]
        return collector_main(args)
    return launch_main(sys.argv[1:])


if __name__ == "__main__":
    raise SystemExit(main())
