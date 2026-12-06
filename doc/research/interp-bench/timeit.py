# usage: timeit.py REPS -- cmd args...   prints best user+sys CPU seconds of the child
import os, subprocess, sys, resource
reps = int(sys.argv[1]); cmd = sys.argv[3:]
best = None
for _ in range(reps):
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    t = (after.ru_utime - before.ru_utime) + (after.ru_stime - before.ru_stime)
    best = t if best is None or t < best else best
print(f"{best:.3f}")
