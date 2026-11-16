"""Run isolated native-controller profiles with paced input and device telemetry."""
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
from pathlib import Path
import shutil
import subprocess
import threading
import time


def distribution(values):
    values = sorted(values)
    if not values:
        return {}
    return {"count": len(values), "mean": sum(values) / len(values),
            **{name: values[min(len(values) - 1, int(q * (len(values) - 1)))]
               for name, q in (("p50", .5), ("p95", .95), ("p99", .99), ("max", 1))}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--models", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--input", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--contexts", nargs="+", default=["3.9", "1.95", "0.975"])
    parser.add_argument("--hops", nargs="+", type=int, default=[1, 2, 4, 8])
    parser.add_argument("--provider", default="directml")
    parser.add_argument("--prefix", default="htdemucs")
    parser.add_argument("--suffix", default="")
    parser.add_argument("--margin", type=int, default=0)
    parser.add_argument("--record-seconds", type=float, default=0)
    parser.add_argument("--seconds", type=float, default=40)
    parser.add_argument("--qt-bin", type=Path, required=True)
    parser.add_argument("--rate", type=int, default=44100)
    parser.add_argument("--mono", action="store_true")
    args = parser.parse_args()
    output = args.output.resolve()
    if (output / "matrix.json").exists():
        parser.error("Choose a fresh output directory")
    output.mkdir(parents=True, exist_ok=True)
    environment = dict(os.environ)
    environment["PATH"] = str(args.qt_bin.resolve()) + os.pathsep + environment.get("PATH", "")
    flags = subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0
    results = {"provider": args.provider, "secondsPerProfile": args.seconds, "profiles": {},
               "note": "Native C++ worker; Python is an experiment supervisor only. GPU telemetry covers the whole device, including unrelated workloads."}
    smi = shutil.which("nvidia-smi")
    for context in args.contexts:
        for hops in args.hops:
            key = f"context-{context}-k{hops}"
            folder = output / key
            folder.mkdir(exist_ok=True)
            samples, telemetry = [], None
            if smi:
                telemetry = subprocess.Popen([
                    smi, "--query-gpu=utilization.gpu,utilization.memory,memory.used,power.draw",
                    "--format=csv,noheader,nounits", "--loop-ms=500"],
                    stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, creationflags=flags)

                def read_telemetry():
                    for line in telemetry.stdout:
                        fields = line.strip().split(",")
                        if len(fields) != 4:
                            continue
                        try:
                            samples.append({"unixTime": time.time(), **dict(zip(
                                ("gpuPercent", "memoryPercent", "memoryMiB", "powerWatts"), map(float, fields)))})
                        except ValueError:
                            pass

                reader = threading.Thread(target=read_telemetry, daemon=True)
                reader.start()
            command = [str(args.executable.resolve()), "--model", str((args.models / f"{args.prefix}-{context}{args.suffix}.onnx").resolve()),
                       "--runtime", str(args.runtime.resolve()), "--input", str(args.input.resolve()),
                       "--output", str(folder), "--provider", args.provider, "--hops", str(hops),
                       "--rate", str(args.rate), "--seconds", str(args.seconds), "--require-continuous",
                       "--margin", str(args.margin), "--record-seconds", str(args.record_seconds)]
            if args.mono:
                command.append("--mono")
            print(f"BEGIN {key}", flush=True)
            try:
                with (folder / "process.log").open("w", encoding="utf-8") as log:
                    completed = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, env=environment,
                                               creationflags=flags, timeout=args.seconds + 180)
                item = {"exitCode": completed.returncode, "command": command}
            finally:
                if telemetry:
                    telemetry.terminate()
                    telemetry.wait(timeout=5)
                    reader.join(timeout=5)
            summary_path = folder / "summary.json"
            if summary_path.exists():
                summary = json.loads(summary_path.read_text(encoding="utf-8"))
                item["summary"] = summary
                statuses = [json.loads(line) for line in (folder / "status.jsonl").read_text(encoding="utf-8").splitlines()]
                if statuses:
                    first = statuses[0]
                    begin = dt.datetime.fromisoformat(first["utc"].replace("Z", "+00:00")).timestamp() - first["elapsedSeconds"]
                    samples = [row for row in samples if begin <= row["unixTime"] <= begin + summary["wallSeconds"]]
                item["gpu"] = {name: distribution([row[name] for row in samples])
                               for name in ("gpuPercent", "memoryPercent", "memoryMiB", "powerWatts")}
            (folder / "gpu.json").write_text(json.dumps(samples, indent=2), encoding="utf-8")
            results["profiles"][key] = item
            (output / "matrix.json").write_text(json.dumps(results, indent=2), encoding="utf-8")
            print(json.dumps({"profile": key, "exitCode": item["exitCode"],
                              "summary": {name: item.get("summary", {}).get(name) for name in
                                          ("cpuMachinePercent", "droppedInputFrames", "droppedOutputFrames", "lagMs", "inferenceMsPerOutputPacket")}}), flush=True)
    print(f"RESULT {output / 'matrix.json'}", flush=True)


if __name__ == "__main__":
    main()
