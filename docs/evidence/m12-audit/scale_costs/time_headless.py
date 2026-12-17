import subprocess, sys, time, os
exe, root = sys.argv[1], sys.argv[2]
print("pieces,ticks,exit,seconds,state_bytes,stderr")
for n in [0, 1000, 5000, 10000, 20000]:
    for ticks in [1, 301]:
        best = None
        for rep in range(2):
            state = os.path.join(root, f"state_{n}_{ticks}.json")
            t = time.perf_counter()
            r = subprocess.run([exe, "--headless", os.path.join(root, f"district_{n}"), "--ticks", str(ticks), "--state", state], capture_output=True, text=True)
            dt = time.perf_counter() - t
            best = dt if best is None else min(best, dt)
        size = os.path.getsize(state) if os.path.exists(state) else -1
        print(f"{n},{ticks},{r.returncode},{best:.3f},{size},{r.stderr.strip()[:200]!r}", flush=True)
