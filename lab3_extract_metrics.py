
import json
import argparse
from pathlib import Path


def extract_cache_metrics(cache, instructions):
    load = cache["LOAD"]

    hit = sum(load["hit"])
    miss = sum(load["miss"])
    miss_merge = sum(load["miss_merge"])
    access = hit + miss

    return {
        "load_access": access,
        "load_hit": hit,
        "load_miss": miss,
        "load_miss_merge": miss_merge,
        "load_miss_rate": miss / access if access else None,
        "load_mpki": 1000 * miss / instructions,
        "average_miss_latency": cache["miss latency"],
    }


def extract_metrics(input_path):
    with open(input_path, "r", encoding="utf-8") as f:
        data = json.load(f)

    # Read only the simulation phase.
    simulation = next(
        item for item in data
        if item["name"] == "Simulation"
    )

    roi = simulation["roi"]
    cpu = roi["cores"][0]

    instructions = cpu["instructions"]
    cycles = cpu["cycles"]

    if instructions < 100_000_000:
        raise ValueError(
            f"Incomplete simulation: {instructions} instructions"
        )

    if cycles <= 0:
        raise ValueError("Invalid cycle count")

    return {
        "trace": simulation["traces"][0],
        "instructions": instructions,
        "cycles": cycles,
        "ipc": instructions / cycles,
        "L1D": extract_cache_metrics(
            roi["cpu0_L1D"], instructions
        ),
        "L2C": extract_cache_metrics(
            roi["cpu0_L2C"], instructions
        ),
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("input_dir", type=Path)
    parser.add_argument("output_dir", type=Path)
    args = parser.parse_args()

    args.output_dir.mkdir(parents=True, exist_ok=False)

    for input_file in args.input_dir.rglob('*.json'):

        metrics = extract_metrics(input_file)

        with open(args.output_dir / input_file.name, "w", encoding="utf-8") as f:
            json.dump(metrics, f, indent=4, allow_nan=False)

    print(f"Metrics saved to {args.output_dir}")


if __name__ == "__main__":
    main()
