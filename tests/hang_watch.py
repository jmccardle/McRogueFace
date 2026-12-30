"""Run one command and end it only if it hangs (tests/run_tests.py; the policy is in its docstring).

Linux keeps, for every thread, how long it ran and how long it was ready to run but waiting for a
CPU (/proc/<pid>/task/<tid>/schedstat). The second figure is the machine's fault, never the
test's, so subtracting it from the elapsed time gives the test's OWN time: what the test would
have taken with a CPU to itself, however loaded the machine is.
"""
import os
import signal
import subprocess
import threading
import time
from pathlib import Path

POLL_SECONDS = 2.0
# Blocked: for this long (longer than the 300 s of the tests' own hang detectors, which can say
# more about what they waited for), no thread of the test ran, wanted to run, or was in the kernel's disk
# wait. (A sleeping thread that is only waiting for its turn on the CPU counts as wanting to run.)
BLOCKED_SECONDS = 360.0
# ...except for this share of one CPU: a wait with a timeout wakes up now and then to look.
BLOCKED_CPU_SHARE = 0.005

PROC = Path('/proc')


def check_supported():
    """'' if this machine can tell own time from waiting for a CPU, else why not."""
    try:
        if len((PROC / 'self' / 'schedstat').read_text().split()) == 3:
            return ''
    except OSError as e:
        return f"cannot read /proc/self/schedstat ({e}): the hang detector needs Linux's per-thread scheduler statistics"
    return "/proc/self/schedstat has an unexpected format"


def _stat(path):
    """(comm, state, ppid, session, start time) from a /proc stat file."""
    text = path.read_text()
    left, _, rest = text.rpartition(')')
    f = rest.split()
    return left.partition('(')[2], f[0], int(f[1]), int(f[3]), int(f[19])


class Tree:
    """The processes of one test: its descendants, and whatever is left in its session."""

    def __init__(self, root):
        self.root = root
        self.known = {}     # pid -> start time (a pid can be reused)

    def pids(self):
        procs = {}
        for entry in os.listdir(PROC):
            if entry.isdigit():
                try:
                    procs[int(entry)] = _stat(PROC / entry / 'stat')
                except (OSError, ValueError, IndexError):
                    continue    # it ended while we looked
        children = {}
        for pid, (_, _, ppid, _, _) in procs.items():
            children.setdefault(ppid, []).append(pid)
        todo = [p for p, s in procs.items()
                if p == self.root or s[3] == self.root or self.known.get(p) == s[4]]
        found = set()
        while todo:
            pid = todo.pop()
            if pid not in found:
                found.add(pid)
                todo.extend(children.get(pid, ()))
        self.known = {p: procs[p][4] for p in found}
        return found

    def threads(self):
        """{(pid, tid): (ran, waited, state)}, seconds."""
        out = {}
        for pid in self.pids():
            try:
                tids = os.listdir(PROC / str(pid) / 'task')
            except OSError:
                continue
            for tid in tids:
                d = PROC / str(pid) / 'task' / tid
                try:
                    ran, waited, _ = (d / 'schedstat').read_text().split()
                    out[(pid, int(tid))] = (int(ran) / 1e9, int(waited) / 1e9, _stat(d / 'stat')[1])
                except (OSError, ValueError):
                    continue
        return out

    def describe(self):
        lines = []
        for pid in sorted(self.pids()):
            try:
                cmd = (PROC / str(pid) / 'cmdline').read_bytes().replace(b'\0', b' ').decode(errors='replace')
                lines.append(f"  pid {pid} state {_stat(PROC / str(pid) / 'stat')[1]}: {cmd.strip()[:300]}")
            except (OSError, ValueError):
                continue
        return '\n'.join(lines)

    def kill(self):
        # Twice: a process may fork between the listing and its own SIGKILL.
        for _ in range(2):
            for pid in self.pids():
                try:
                    os.kill(pid, signal.SIGKILL)
                except (ProcessLookupError, PermissionError):
                    pass


class Watch:
    """Decides, from samples of a Tree's threads, whether it hangs. `clock` is monotonic seconds."""

    def __init__(self, own_limit, blocked_limit=BLOCKED_SECONDS, clock=time.monotonic):
        self.own_limit, self.blocked_limit, self.clock = own_limit, blocked_limit, clock
        self.last, self.t = {}, clock()
        self.own = 0.0
        self.wanted = 0.0                    # CPU time used or waited for, all threads, so far
        self.active = (self.t, self.wanted)  # when it was last seen active

    def sample(self, threads):
        """Why the test hangs, or None."""
        now = self.clock()
        most_waited = 0.0
        for key, (ran, waited, _) in threads.items():
            old_ran, old_waited = self.last.get(key, (0.0, 0.0))
            most_waited = max(most_waited, waited - old_waited)
            self.wanted += (ran - old_ran) + (waited - old_waited)
        self.last = {k: v[:2] for k, v in threads.items()}
        # The kernel books a wait when it ends, so one sample can hold more waiting than time
        # passed; the surplus belongs to earlier samples.
        self.own = max(0.0, self.own + (now - self.t) - most_waited)
        self.t = now

        since, wanted = self.active
        if (any(state in 'RD' for _, _, state in threads.values())
                or self.wanted - wanted > BLOCKED_CPU_SHARE * self.blocked_limit):
            self.active = (now, self.wanted)
        elif now - since >= self.blocked_limit:
            return f"blocked: nothing in it ran, or waited for a CPU, for {now - since:.0f} s"
        if self.own >= self.own_limit:
            return (f"still running after {self.own:.0f} s of its own time (elapsed time less what "
                    f"it spent waiting for a CPU; limit {self.own_limit:.0f} s)")
        return None


_live = set()    # Trees of the commands now running


def kill_all():
    """End every command still running (the runner is going away)."""
    for tree in list(_live):
        tree.kill()


def run(cmd, own_limit, blocked_limit=BLOCKED_SECONDS, poll=POLL_SECONDS, **popen):
    """Run cmd until it has ended and nothing holds its output open any more.

    Returns (exit status, stdout, stderr, why). `why` is None, or, when it hung and was killed,
    says what kind of hang it was and lists its processes; the output is then what it wrote so far."""
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                            errors='replace', start_new_session=True, **popen)
    tree = Tree(proc.pid)
    _live.add(tree)
    output = []
    reader = threading.Thread(target=lambda: output.extend(proc.communicate()), daemon=True)
    reader.start()
    hung = None
    try:
        watch = Watch(own_limit, blocked_limit)
        while True:
            reader.join(poll)
            if not reader.is_alive():
                break
            why = watch.sample(tree.threads())
            if why:
                hung = f"{why}\nIts processes:\n{tree.describe()}"
                break
    finally:
        if reader.is_alive():
            tree.kill()
            reader.join()
        _live.discard(tree)
    return proc.returncode, output[0], output[1], hung
