"""dead_signal.exe --bots <n> joined to a loopback port where no host listens (Milestone 12 limits).

    python -I run_bots.py <bin folder> <out file> <port> <n> [<n> ...]

--bots plays with no window (Games/DeadSignal/src/windows/main.cpp, run_bots). Each bot is its own GnsTransport and
Session; GNS's client sockets to a loopback address bind loopback (CLAUDE.md, cmake/thirdparty/gns_loopback). With no
host every bot should end with "The host did not answer." The run records wall time, peak working set and how many
bots ended that way. dead_signal.exe cannot host without a window (its host is the windowed App), so no host is run.
"""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import measure  # noqa: E402


def main():
    bin_dir = pathlib.Path(sys.argv[1])
    out = pathlib.Path(sys.argv[2])
    port = sys.argv[3]
    lines = []
    for n in sys.argv[4:]:
        r = measure.run([str(bin_dir / "dead_signal.exe"), "--bots", n, "--join", f"127.0.0.1:{port}", "--seconds", "30"],
                        cwd=str(bin_dir), timeout=120)
        text = r["stderr"] + r["stdout"]
        ended = text.count("ended: The host did not answer.")
        other = [l for l in text.splitlines() if "ended:" in l and "did not answer" not in l]
        errors = [l for l in text.splitlines() if "error" in l.lower()]
        line = (f"--bots {n}: exit {r['exit']}, {r['wall_ms']:.0f} ms, peak {measure.mib(r['peak_ws'])}, "
                f"{ended} ended 'The host did not answer.', {len(other)} other endings, {len(errors)} error lines"
                + (f", killed {r['killed']}" if r["killed"] else ""))
        print(line, flush=True)
        lines.append(line)
        lines.extend("    " + l for l in (other + errors)[:10])
        lines.extend("    " + l for l in text.splitlines()[:3])
    out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
