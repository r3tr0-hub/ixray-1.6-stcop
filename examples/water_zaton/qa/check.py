"""Check independent IX-Ray water test logs and print the next launch options."""
from argparse import ArgumentParser
from math import dist
from pathlib import Path
import re
import sys


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def read_run(filename, mode):
    source = filename.read_bytes().decode("latin-1")
    require(source.count("[autotest] RESULT: PASS") == 1 and "[autotest] RESULT: FAIL" not in source,
            f"{filename}: missing unique successful engine verdict")
    marker = "[water_actor_qa] "
    run = [line.partition(marker)[2] for line in source.splitlines() if marker in line]
    require(run and run[0].startswith(f"BEGIN mode={mode}"), f"{filename}: expected a {mode} run")
    require(len([s for s in run if s.startswith("BEGIN ")]) == 1, f"{filename}: multiple runs")
    require(not any(s.startswith("FAIL ") for s in run), f"{filename}: script reported failure")
    require(run[-1].startswith(f"PASS mode={mode} "), f"{filename}: no completed {mode} test")
    return source, run


def fields(run, prefix):
    lines = [line for line in run if line.startswith(prefix + " ")]
    require(len(lines) == 1, f"expected one '{prefix}' record")
    return dict(word.split("=", 1) for word in lines[0].split()[1:])


def check_restore(source, run, slot, air, position, breath):
    require(f"server({slot}/single/alife/load)" in source, "different slot loaded")
    post = re.search(r"\[autotest\] post:\s*run_string\s+water_actor_qa\.restore\(([^)]+)\)", source)
    require(post, "missing restore command")
    supplied = tuple(map(float, post[1].split(",")))
    saved = float(air)
    feet = tuple(map(float, position.split(",")))
    require(len(supplied) == 4 and abs(supplied[0] - saved) < 0.00001
            and dist(supplied[1:], feet) <= 0.001, "different save metrics")
    restored = fields(run, "restored")
    actual = float(restored["actual_air"])
    delay = float(restored.get("delay", "-1"))
    require(abs(saved - float(restored["expected_air"])) < 0.00001, "mismatched expected air")
    require(0 <= float(restored["drift"]) <= 0.9, "position mismatch")
    require(-0.01 <= saved - actual <= 0.20 and actual > 0.05, "oxygen mismatch")
    if delay >= 0:
        require(saved - actual <= delay / breath + 0.055, "oxygen use exceeds the warmup interval")
    startup, recovery = fields(run, "warmup"), fields(run, "recovered")
    frames, changes = int(startup["wet_frames"]), int(startup["oxygen_updates"])
    require(0 <= changes <= frames, "invalid warmup counters")
    seconds = float(startup["wet_seconds"])
    if frames > 0:
        require(seconds >= 0 and abs(saved - actual - seconds / breath) <= 0.035,
                "oxygen use inconsistent with measured submerged time")
        require(seconds < 0.2 or changes > 0, "missing oxygen updates during warmup")
    require(int(recovery["increases"]) >= 2 and float(recovery["air"]) >= actual + 0.039
            and float(recovery["min_air"]) <= actual + 0.001, "missing gradual recovery")

    before = source.split("[water_actor_qa] restored ", 1)[0]
    sample_pattern = re.compile(r"Water: xyz=\(([^)]+)\) id=\d+ depth=[\d.-]+ mode=(\d+) "
                                r"air=([\d.]+) head=(\d+)")
    samples = sample_pattern.findall(before)
    if samples:
        origin = tuple(map(float, samples[0][0].split()))
        require(len(origin) == 3 and dist(origin, feet) <= 0.35, "wrong initial saved position")
        initial = float(samples[0][2])
        require(abs(saved - initial) <= 0.012, "first native oxygen reading differs from save")
        for _, mode, oxygen, head in samples:
            require(mode == "4" and head == "1", "lost immersion before script")
        require(-0.002 <= float(samples[-1][2]) - actual <= 0.052, "unexpected oxygen at script start")
        all_samples = sample_pattern.findall(source.partition("[water_actor_qa] PASS mode=restore")[0])
        for earlier, later in zip(all_samples, all_samples[1:]):
            previous, value = float(earlier[2]), float(later[2])
            if earlier[3] == later[3] == "1":
                # The native report interval is 0.5 s, with frame quantisation.
                require(0.28 / breath <= previous - value <= 0.88 / breath, "unexpected native underwater oxygen rate")
            elif earlier[3] == later[3] == "0":
                require(0 <= value - previous <= 0.16, "unexpected native recovery rate")
            else:
                require(-0.055 <= value - previous <= 0.16, "oxygen jumped on resurfacing")
        print(f"PASS native saved_air={saved:.6f} first_air={initial:.3f} "
              f"samples={len(all_samples)} wet_frames={frames} oxygen_updates={changes} delay={delay:.3f}")
    else:
        require("[autotest] water_debug 1" not in source, "no initial native water_debug reading")
        require(abs(saved - actual) <= 0.055, "long warmup requires water_debug 1")
    print(f"PASS restore {slot} air={restored['actual_air']} drift={restored['drift']}")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--save", type=Path)
    parser.add_argument("--restore", type=Path)
    parser.add_argument("--drown", type=Path)
    parser.add_argument("--recover-damage", type=Path)
    parser.add_argument("--raft", type=Path)
    parser.add_argument("--lungs", type=float, help="check the first breath after drowning in --recover-damage")
    parser.add_argument("--breath", type=float, default=22., help="Effective breath seconds (16 for first version)")
    args = parser.parse_args()
    require(1 <= args.breath <= 1800, "invalid breath capacity")
    if args.lungs is not None:
        require(args.recover_damage and 0 <= args.lungs <= args.breath, "--lungs requires --recover-damage")
    require(args.save or args.drown or args.recover_damage or args.raft, "select a water actor scenario")
    require(not args.restore or args.save, "--restore requires its matching --save log")
    if args.raft:
        source, run = read_run(args.raft, "raft")
        ride = fields(run, "ride")
        require("[water_deck]" in source and "mode=raft state=3" in source, "missing swim or deck impulse")
        require(float(ride["seconds"]) >= 2.0 and float(ride["deck"]) > 0.08
                and float(ride["player"]) > 0.06 and 0 <= float(ride["slip"]) < 0.42, "insufficient ride")
        print(f"PASS ride seconds={ride['seconds']} deck={ride['deck']} player={ride['player']} slip={ride['slip']}")
    if args.save:
        _, run = read_run(args.save, "save")
        saved = fields(run, "saved")
        slot, air, position = saved["slot"], saved["air"], saved["feet"]
        require(re.fullmatch(r"qa_water_[1-9][0-9]{0,8}", slot), "unexpected test slot")
        require(re.fullmatch(r"0\.[0-9]{6}", air) and 0.35 < float(air) <= 0.71, "bad saved oxygen")
        require(re.fullmatch(r"-?\d+\.\d{4}(,-?\d+\.\d{4}){2}", position), "bad saved location")
        print(f"PASS save {slot} air={air} feet={position} sample={saved['source']}")
        if args.restore:
            source, run = read_run(args.restore, "restore")
            check_restore(source, run, slot, air, position, args.breath)
        else:
            print('-autotest -autotest_warmup 4 -autotest_frames 2600 -autotest_timeout 300 '
                  f'-autotest_post_cmd "run_string water_actor_qa.restore({air},{position})" '
                  f'-autotest_cmd "water_debug 1;start server({slot}/single/alife/load) client(localhost)"')
    for path, mode in ((args.drown, "drown"), (args.recover_damage, "recover_damage")):
        if not path:
            continue
        _, run = read_run(path, mode)
        exhausted, damage = fields(run, "exhausted"), fields(run, "damage")
        require(float(exhausted["t"]) > 0 and float(exhausted["hp"]) > 0, "missing exhaustion")
        require(float(damage["lost_hp"]) >= 0.035 and float(damage["seconds"]) >= 0.45,
                "insufficient measured drowning damage")
        if mode == "recover_damage":
            if args.lungs is not None:
                sample = fields(run, "short_breath")
                seconds = float(sample["seconds"])
                reserve = float(sample["air"]) * args.breath
                require(0.20 <= seconds < 0.48 and abs(reserve - args.lungs) <= 0.10, "bad lung refill")
                print(f"PASS brief breath dry={seconds:.3f}s capacity={reserve:.3f}s")
            recovery = fields(run, "repaid")
            require(float(recovery["amount"]) >= 0.04 and 0.3 < float(recovery["seconds"]) < 4.1
                    and float(recovery["air"]) >= 0.05, "missing or instantaneous health recovery")
            print(f"PASS recovery amount={recovery['amount']} seconds={recovery['seconds']}")
        print(f"PASS {mode} lost_hp={damage['lost_hp']} seconds={damage['seconds']}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError) as error:
        print(f"FAIL {error}", file=sys.stderr)
        sys.exit(1)
