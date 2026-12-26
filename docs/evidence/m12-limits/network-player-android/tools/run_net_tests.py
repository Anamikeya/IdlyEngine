"""Runs every case of networking_tests, networking_gns_tests and dead_signal_tests one at a time (Milestone 12 limits,
network-player-android) and records each case's wall time, exit code, peak working set and its [info] lines.

    python -I run_net_tests.py <bin folder> <out file>

Every socket these tests open is bound to 127.0.0.1 (CLAUDE.md, "Build (Windows)"); they run from the working build
folder, whose programs already have their firewall answers. No window is made.
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import measure  # noqa: E402

PROGRAMS = ["networking_tests", "networking_gns_tests", "dead_signal_tests"]


def main():
    bin_dir = pathlib.Path(sys.argv[1])
    out = pathlib.Path(sys.argv[2])
    lines = []
    for program in PROGRAMS:
        exe = str(bin_dir / f"{program}.exe")
        listed = measure.run([exe, "--list"], cwd=str(bin_dir))
        cases = [c.strip() for c in listed["stdout"].splitlines() if c.strip()]
        lines.append(f"== {program}: {len(cases)} cases")
        for case in cases:
            r = measure.run([exe, "--run", case], cwd=str(bin_dir), timeout=300)
            info = [l.strip() for l in (r["stdout"] + r["stderr"]).splitlines() if "[info]" in l or "FAIL" in l]
            lines.append(f"{program}.{case}: exit {r['exit']}, {r['wall_ms']:.0f} ms, peak {measure.mib(r['peak_ws'])}"
                         + (f", killed {r['killed']}" if r["killed"] else ""))
            lines.extend("    " + i for i in info)
            print(lines[-1 - len(info)], flush=True)
    out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
