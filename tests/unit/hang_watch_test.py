"""#833: the test runner's hang detector (tests/hang_watch.py) ends a hang and nothing else.

The decisions are made on samples written here, with a clock of the test's own, so they are exact:
  * a test that is runnable but gets no CPU is never a hang, however much time passes;
  * a busy loop is one once it has had its limit in own time, on an idle and on a loaded machine;
  * a frame loop that sleeps between frames is one too;
  * a deadlock is one after the blocked limit, a polling wait included.
Then real processes: a blocked tree and a spinning child are ended, with their output and the
name of the process that hung; a test that ends is left alone.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
import hang_watch  # noqa: E402

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def judge(seconds, ran, waited, state="S", own_limit=900, blocked_limit=360, step=2):
    """Feed a Watch one thread that each second runs `ran` s and waits `waited` s for a CPU.
    Returns (when it was called a hang or None, why)."""
    now = [0.0]
    watch = hang_watch.Watch(own_limit, blocked_limit, clock=lambda: now[0])
    while now[0] < seconds:
        now[0] += step
        why = watch.sample({(1, 1): (ran * now[0], waited * now[0], state)})
        if why:
            return now[0], why
    return None, None


DAY = 86400
print("samples")
when, _ = judge(DAY, 0.001, 0.999, "R")
check(when is None, "starved for a day (0.1%% of a CPU): not a hang (%r)" % when)
when, _ = judge(DAY, 0.001, 0.98)
check(when is None or when > 40000, "the same, sampled while asleep: hours before it is one (%r)" % when)
when, why = judge(DAY, 1.0, 0.0, "R")
check(when == 900 and "own time" in why, "a busy loop on an idle machine: at its limit (%r)" % when)
when, why = judge(DAY, 0.1, 0.9, "R")
check(when is not None and abs(when - 9000) <= 2, "a busy loop with a tenth of a CPU: ten times later (%r)" % when)
when, why = judge(DAY, 0.02, 0.0)
check(when == 900 and "own time" in why, "a frame loop that mostly sleeps: at its limit (%r)" % when)
when, why = judge(DAY, 0.0, 0.0)
check(when == 360 and "blocked" in why, "a deadlock: at the blocked limit (%r)" % when)
when, why = judge(DAY, 0.001, 0.0)
check(when == 360 and "blocked" in why, "a deadlock that polls: the same (%r)" % when)
when, why = judge(800, 0.0, 0.0, "D")
check(when is None, "disk wait is not a deadlock (%r)" % when)

# A long wait is booked when it ends: the surplus is not lost, and own time never goes negative.
now = [0.0]
w = hang_watch.Watch(900, 360, clock=lambda: now[0])
now[0] = 100; w.sample({(1, 1): (0.0, 0.0, "R")})
now[0] = 102; w.sample({(1, 1): (1.0, 101.0, "R")})
check(abs(w.own - 1.0) < 1e-6, "102 s, 101 of them waiting, are 1 s of own time (%r)" % w.own)

print("processes")
if hang_watch.check_supported():
    print("FAIL: " + hang_watch.check_supported())
    sys.exit(1)
CHILD = ("import os, subprocess, sys\n"
         "print('before the hang', flush=True)\n"
         "subprocess.run(['sh', '-c', %r])\n")


def run(shell, own_limit, blocked_limit):
    return hang_watch.run([sys.executable, "--headless", "-c", CHILD % shell], own_limit,
                          blocked_limit=blocked_limit, poll=0.1)


def alive(marker):
    """Processes with `marker` in their command line, this one's own family apart."""
    found = []
    for pid in os.listdir("/proc"):
        if pid.isdigit() and int(pid) != os.getpid():
            try:
                with open("/proc/%s/cmdline" % pid, "rb") as f:
                    if marker.encode() in f.read():
                        found.append(pid)
            except OSError:
                pass
    return found


rc, out, err, why = run("exec sleep 98765", 1e9, 3)
check(why and why.startswith("blocked") and "sleep 98765" in why, "a blocked grandchild: %r" % why)
check("before the hang" in out, "its output until then is kept: %r" % out)
check(not alive("98765"), "and its processes are gone")
rc, out, err, why = run("while :; do :; done # spin98765", 2, 1e9)
check(why and "own time" in why and "spin98765" in why, "a spinning grandchild: %r" % why)
check(not alive("spin98765"), "and its processes are gone")
rc, out, err, why = run("echo fine; exit 3", 1e9, 1e9)
check(why is None and rc == 0 and "fine" in out, "a test that ends: rc %r, %r, %r" % (rc, out, why))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
