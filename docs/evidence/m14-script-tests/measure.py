"""How long the shipped script tests take and whether a second run gives the same results (Milestone 14, slice T1).

    python -I docs/evidence/m14-script-tests/measure.py <bin folder> [rounds, 10]

Run it with nothing else running, and write the PC's load beside the numbers."""
import hashlib, os, statistics, subprocess, sys, tempfile, time

player = os.path.join(sys.argv[1], 'engine_player.exe')
rounds = int(sys.argv[2]) if len(sys.argv) > 2 else 10
repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
with tempfile.TemporaryDirectory(prefix='script-tests-') as scratch:
    out = os.path.join(scratch, 'results.json')
    for project in ('Templates/ThirdPerson/Project', 'Samples/PhysicsShooter'):
        times, hashes, said = [], set(), ''
        for _ in range(rounds):
            began = time.perf_counter()
            done = subprocess.run([player, '--test', os.path.join(repo, project), '--results', out], capture_output=True, text=True, encoding='utf-8')
            times.append(time.perf_counter() - began)
            said = done.stdout.strip().splitlines()[-1]
            assert done.returncode == 0, done.stdout
            hashes.add(hashlib.sha256(open(out, 'rb').read()).hexdigest())
        ticks = sum(int(line.rsplit('(', 1)[1].split()[0]) for line in done.stdout.splitlines() if line.endswith('ticks)'))
        print(f'{project}: {said}; {ticks} ticks ({ticks / 60:.1f} s of play); {rounds} runs: median {statistics.median(times):.2f} s, '
              f'{min(times):.2f} to {max(times):.2f} s; {len(hashes)} different results file{"s" * (len(hashes) != 1)}: {", ".join(h[:16] for h in hashes)}')
