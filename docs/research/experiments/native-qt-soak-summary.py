import argparse
import bisect
import datetime
import json
from pathlib import Path


def read_rows(path):
    with Path(path).open(encoding="utf-8-sig") as source:
        for line in source:
            try:
                yield json.loads(line)
            except json.JSONDecodeError:
                continue


def timestamp(value):
    return datetime.datetime.fromisoformat(value.replace("Z", "+00:00")).timestamp()


def stats(values):
    values = sorted(values)
    if not values:
        return {}
    return {"count": len(values), "min": values[0], "p50": values[int((len(values) - 1) * .5)],
            "p95": values[int((len(values) - 1) * .95)], "max": values[-1]}


def summarize(journal, resources, process_id):
    groups, timeline, totals = {}, [], {}
    previous_key, previous_counts = None, {}
    fields = ("workerDroppedFrames", "outputDroppedFrames", "transportDroppedFrames", "staleResults")
    for row in read_rows(journal):
        key = Path(row["model"]).name + "/" + row.get("provider", "")
        group = groups.setdefault(key, {"samples": 0, "inferenceMsSampled": [], "visualLagMsSampled": [],
                                        "peaks": {}, "resources": {}, "errors": []})
        group["samples"] += 1
        group.setdefault("firstUtc", row["utc"])
        group["lastUtc"] = row["utc"]
        if row.get("error"):
            group["errors"].append(row["error"])
        if row.get("outputReady"):
            for field in ("inferenceMs", "visualLagMs"):
                group[field + "Sampled"].append(row[field])
        for field in ("maxInferenceMs", "maxInputQueueMs", "maxPollGapMs", "maxPcmDrainFrames", "maxAnalyzerInitMs"):
            group["peaks"][field] = max(group["peaks"].get(field, 0), row.get(field, 0))
        for field in fields:
            value = row.get(field, 0)
            old = previous_counts.get(field, 0) if previous_key == key else 0
            totals[field] = totals.get(field, 0) + (value - old if value >= old else value)
        previous_key, previous_counts = key, {field: row.get(field, 0) for field in fields}
        timeline.append((timestamp(row["utc"]), key, row.get("ready") and row.get("inferenceCount", 0) > 8))
    times = [row[0] for row in timeline]
    if resources and timeline:
        for row in read_rows(resources):
            if row.get("pid") != process_id or "error" in row:
                continue
            moment = timestamp(row["utc"])
            index = bisect.bisect_right(times, moment) - 1
            if index < 0 or moment - times[index] > 3 or not timeline[index][2]:
                continue
            group = groups[timeline[index][1]]
            for field in ("workingSetMiB", "privateMiB", "cpuMachinePercent", "gpuMaximumEnginePercent", "gpuDedicatedMiB", "gpuSharedMiB"):
                if row.get(field) is not None:
                    group["resources"].setdefault(field, []).append(row[field])
    for group in groups.values():
        for field in ("inferenceMsSampled", "visualLagMsSampled"):
            group[field] = stats(group[field])
        group["resources"] = {field: stats(values) for field, values in group["resources"].items()}
        group["errors"] = sorted(set(group["errors"]))
    return {"journal": str(journal), "pid": process_id, "totals": totals, "groups": groups,
            "scope": "State and formatted per-process resource samples; sampled percentiles are not per-inference distributions"}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("journal")
    parser.add_argument("--resources")
    parser.add_argument("--pid", type=int)
    parser.add_argument("--output")
    args = parser.parse_args()
    result = json.dumps(summarize(args.journal, args.resources, args.pid), ensure_ascii=False, indent=2)
    if args.output:
        Path(args.output).write_text(result + "\n", encoding="utf-8")
    else:
        print(result)
