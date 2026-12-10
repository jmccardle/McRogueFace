#!/usr/bin/env python3
"""Report the CI result of a pushed commit: jobs, failing tests, preview URL.

    tools/ci_status.py [REF] [--wait] [--json] [--timeout SECONDS]
    tools/ci_status.py --run N [--wait]                 # one run, by its number
    tools/ci_status.py [BRANCH] --dispatch SANITIZER [--wait]

REF is a branch name or a commit sha (7-40 hex digits); default: the current branch.
A branch is resolved on the forge, so it reports what was PUSHED, not your local HEAD.
By default the report is the commit's status, which comes from its push (or pull request)
run; a manual run on the same commit is listed by number, and --run N reports it.

--dispatch starts the workflow's manual run on BRANCH with input sanitizer=SANITIZER
(asan, tsan, valgrind or all) and then reports that run, as --run does. A manual run
holds a runner for 30 minutes (ASan) to hours (TSan): start one only when asked to.

A failed job's log tail is printed when the published results do not name a failing
test (the job failed before its tests, the run publishes nothing, or the results are
unreadable); --json always includes it. --log-lines sets its length.

--wait polls (once a minute, the floor: the forge bans faster pollers) until every
job has finished and, when they all passed, until the
branch's preview host answers (a new branch's host appears minutes after CI passes). Exit status: 0 all jobs passed, 1 a job
failed, 2 still running (without --wait, or --timeout reached), 3 a usage, config or
API error.

Configuration comes from the environment; nothing about any one deployment is written
here. Required:
    MCRF_CI_FORGE         forge base URL, e.g. https://forge.example.com
    MCRF_CI_REPO          owner/name of the repository CI runs in
    MCRF_CI_TOKEN_FILE    file holding an API token (or MCRF_CI_TOKEN, the token itself)
Optional:
    MCRF_CI_RESULTS       URL of a commit's published test results, with {sha}; it holds
                          summary.json and one JUnit <job>.xml per job (the generic package
                          the workflow's publish job writes). Needs the read:package scope.
    MCRF_CI_PREVIEW       preview URL of a branch build, with {slug}
    MCRF_CI_PREVIEW_MASTER  preview URL of master's build

The branch slug is the workflow's rule: lowercase, runs of anything but [a-z0-9] become
"-", ends stripped, at most 63 characters, "x" if empty.

Stdlib only; the token is sent only to MCRF_CI_FORGE and never printed.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

EXIT_OK, EXIT_FAIL, EXIT_PENDING, EXIT_ERROR = 0, 1, 2, 3
FINISHED = {"success", "failure", "error"}
# Job statuses of the forge's jobs API, mapped onto the commit-status vocabulary.
JOB_STATE = {"success": "success", "skipped": "skipped", "failure": "failure",
             "cancelled": "error", "running": "pending", "waiting": "pending",
             "blocked": "pending", "unknown": "pending"}
SANITIZERS = ("asan", "tsan", "valgrind", "all")
ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
STAMP = re.compile(r"^\d{4}-\d\d-\d\dT[\d:.]+Z ")


class CIError(Exception):
    pass


def env(name, required=True):
    value = os.environ.get(name, "").strip()
    if required and not value:
        raise CIError(f"{name} is not set (see the docstring: tools/ci_status.py --help)")
    return value


def load_token():
    token = os.environ.get("MCRF_CI_TOKEN", "").strip()
    if token:
        return token
    path = os.path.expanduser(env("MCRF_CI_TOKEN_FILE"))
    try:
        with open(path) as f:
            token = f.read().strip()
    except OSError as e:
        raise CIError(f"MCRF_CI_TOKEN_FILE: cannot read {path}: {e.strerror}")
    if not token:
        raise CIError(f"MCRF_CI_TOKEN_FILE: {path} is empty")
    return token


class Forge:
    def __init__(self):
        self.base = env("MCRF_CI_FORGE").rstrip("/")
        self.repo = env("MCRF_CI_REPO")
        self.token = load_token()
        self.host = urllib.parse.urlsplit(self.base).netloc

    def get(self, url, raw=False):
        """GET a forge URL (absolute, or relative to the repo's API). Returns (status, body)."""
        if not url.startswith("http"):
            url = f"{self.base}/api/v1/repos/{self.repo}/{url}"
        req = urllib.request.Request(url)
        if urllib.parse.urlsplit(url).netloc == self.host:   # never send the token elsewhere
            req.add_header("Authorization", f"token {self.token}")
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                body = r.read()
                return r.status, body if raw else json.loads(body)
        except urllib.error.HTTPError as e:
            return e.code, e.read()
        except urllib.error.URLError as e:
            raise CIError(f"GET {url}: {e.reason}")

    def need(self, url):
        code, body = self.get(url)
        if code != 200:
            raise CIError(f"GET {url}: HTTP {code}: {body[:300]!r}")
        return body

    def post(self, url, payload):
        """POST JSON to a URL relative to the repo's API. Returns (status, body bytes)."""
        req = urllib.request.Request(f"{self.base}/api/v1/repos/{self.repo}/{url}",
                                     data=json.dumps(payload).encode(), method="POST")
        req.add_header("Authorization", f"token {self.token}")
        req.add_header("Content-Type", "application/json")
        try:
            with urllib.request.urlopen(req, timeout=30) as r:
                return r.status, r.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()
        except urllib.error.URLError as e:
            raise CIError(f"POST {url}: {e.reason}")


def slug(branch):
    s = re.sub(r"[^a-z0-9]+", "-", branch.lower()).strip("-")[:63].rstrip("-")
    return s or "x"


def resolve(forge, ref):
    """Return (sha, branch or None) for a branch name or a sha."""
    if ref is None:
        ref = subprocess.run(["git", "rev-parse", "--abbrev-ref", "HEAD"],
                             capture_output=True, text=True).stdout.strip()
        if not ref or ref == "HEAD":
            raise CIError("no REF given and HEAD is detached: pass a branch or a sha")
    if re.fullmatch(r"[0-9a-f]{7,40}", ref):
        sha = ref
        if len(sha) < 40:
            sha = forge.need(f"git/commits/{sha}")["sha"]
        return sha, None
    code, body = forge.get(f"branches/{urllib.parse.quote(ref, safe='')}")
    if code == 404:
        raise CIError(f"branch {ref!r} is not on {forge.base}/{forge.repo}: push it first")
    if code != 200:
        raise CIError(f"branch {ref!r}: HTTP {code}: {body[:300]!r}")
    return body["commit"]["id"], ref


def runs_for(forge, sha=None, number=None, pages=3):
    """Workflow runs, newest first: those of one commit, or the one numbered `number`."""
    found = []
    for page in range(1, pages + 1):
        runs = forge.need(f"actions/runs?limit=50&page={page}").get("workflow_runs") or []
        for r in runs:
            if number is not None and r["index_in_repo"] == number:
                return [r]
            if sha is not None and r["commit_sha"] == sha:
                found.append(r)
        if len(runs) < 50:
            break
    return found


def find_run(forge, sha):
    """(the newest push/pull-request run for this commit or None, its manual runs)."""
    runs = runs_for(forge, sha=sha)
    auto = [r for r in runs if event(r) != "workflow_dispatch"]
    return (auto[0] if auto else None), [r for r in runs if event(r) == "workflow_dispatch"]


def event(run):
    """push, pull_request or workflow_dispatch: a manual run has an empty `event` and says
    what it is in `trigger_event`."""
    return run.get("trigger_event") or run.get("event") or ""


def run_url(forge, run):
    return run.get("html_url") or f"{forge.base}/{forge.repo}/actions/runs/{run['index_in_repo']}"


def run_jobs(forge, run):
    """{job name: job record} of one run (the jobs API: it knows each job's id)."""
    return {j["name"]: j for j in forge.need(f"actions/runs/{run['id']}/jobs")}


def log_tail(forge, job_id, lines):
    """The end of a job's log: its failing step's last `lines` lines, with timestamps, colour
    codes and the runner's post-step cleanup removed. Plus the failing tests, when the step
    was a run_tests.py suite (its "Failures:" list)."""
    code, body = forge.get(f"actions/jobs/{job_id}/logs", raw=True)
    if code != 200:
        return {"error": f"log: HTTP {code}", "tail": [], "tests": [], "summaries": []}
    text = [ANSI.sub("", STAMP.sub("", l)) for l in body.decode("utf-8", "replace").splitlines()]
    # The failing step ends at the runner's "exit status" line; cleanup ("Post ...") follows.
    end = max((i for i, l in enumerate(text) if "[runner]: RUN exit status" in l), default=None)
    step = text[:end + 1] if end is not None else text
    # A sanitizer's report can be far above the tail; its one-line SUMMARY says what it was.
    # Indented when a test printed a child engine's stderr; BuildIds are noise.
    summaries = list(dict.fromkeys(re.sub(r" \(BuildId: \w+\)", "", l.strip()) for l in step
                                   if l.lstrip().startswith("SUMMARY: ")))
    tests = []
    starts = [i for i, l in enumerate(step) if l.strip() == "Failures:"]
    if starts:
        tests = [l.strip() for l in step[starts[-1] + 1:] if re.match(r"^  \S", l)]
        tests = [t for t in tests if not t.startswith("make")]
    return {"error": None, "tail": step[-lines:], "tests": tests, "summaries": summaries}


def failures_from_junit(xml_bytes, limit=40):
    out = []
    root = ET.fromstring(xml_bytes)
    for case in root.iter("testcase"):
        bad = case.find("failure")
        if bad is None:
            bad = case.find("error")
        if bad is None:
            continue
        text = (bad.get("message") or "") + "\n" + (bad.text or "")
        sysout = case.find("system-out")
        if sysout is not None and sysout.text:
            text += "\n" + sysout.text
        lines = []
        for l in text.strip().splitlines():   # the message often repeats the body's first line
            if l.strip() and (not lines or l != lines[-1]):
                lines.append(l)
        out.append({"test": case.get("name"), "classname": case.get("classname"),
                    "tail": lines[-limit:]})
    return out


def results(forge, sha, failed_jobs, publish_failed=False):
    """Published test results: {'state': ..., 'failures': {job: [...]}}."""
    template = env("MCRF_CI_RESULTS", required=False)
    if not template:
        return {"state": "not configured (MCRF_CI_RESULTS)"}
    base = template.format(sha=sha).rstrip("/")
    code, body = forge.get(f"{base}/summary.json", raw=True)
    if code in (401, 403):
        return {"state": f"HTTP {code}: the token cannot read packages (it needs read:package)"}
    if code == 404:
        if publish_failed:
            return {"state": "not published: the publish job failed (see the run URL)"}
        return {"state": "not published (yet): the publish job writes them last"}
    if code != 200:
        return {"state": f"HTTP {code}: {body[:200]!r}"}
    summary = json.loads(body)
    failures = {}
    for job in sorted(set(failed_jobs) | {j for j, rc in summary.get("jobs", {}).items() if rc}):
        code, xml_bytes = forge.get(f"{base}/{job}.xml", raw=True)
        if code == 200:
            failures[job] = failures_from_junit(xml_bytes)
        else:
            failures[job] = [{"test": None, "tail": [f"no {job}.xml (HTTP {code}): the job "
                                                      "failed before it wrote a report"]}]
    return {"state": "published", "summary": summary, "failures": failures}


def preview(branch, passed):
    if branch is None:
        return {"url": None, "note": "give a branch name to get its preview URL"}
    template = env("MCRF_CI_PREVIEW_MASTER" if branch == "master" else "MCRF_CI_PREVIEW",
                   required=False)
    if not template:
        return {"url": None, "note": "not configured (MCRF_CI_PREVIEW)"}
    url = template.format(slug=slug(branch))
    note = ("serves the newest build of this branch whose jobs all passed; right after CI "
            "it may still serve the previous one, or 404 for a new branch, for ~10 minutes"
            if passed else "NOT this commit: a failed commit is never deployed, so this URL "
                           "still serves the branch's last passing build, if it has one")
    try:
        with urllib.request.urlopen(urllib.request.Request(url, method="HEAD"), timeout=15) as r:
            up = r.status
    except urllib.error.HTTPError as e:
        up = e.code
    except urllib.error.URLError as e:
        up = f"unreachable ({e.reason})"
    except OSError as e:                      # a timeout, a reset connection
        up = f"unreachable ({e})"
    return {"url": url, "http": up, "note": note}


def run_snapshot(forge, run, number):
    """One run's state from its jobs: ONE request (the run record is looked up once)."""
    jobs = {}
    for name, j in run_jobs(forge, run).items():
        jobs[name] = {"status": JOB_STATE.get(j["status"], "pending"), "id": j["id"],
                      "description": None, "url": j.get("html_url")}
    states = [j["status"] for j in jobs.values()]
    if not jobs:
        state = "none"
    elif "pending" in states:
        state = "failing" if any(s in ("failure", "error") for s in states) else "running"
    elif any(s in ("failure", "error") for s in states):
        state = "failure"
    else:
        state = "success"
    return {"sha": run["commit_sha"], "branch": run.get("prettyref"), "state": state,
            # The run record is fetched once, before any --wait: its status would be stale.
            "run": {"number": number, "url": run_url(forge, run), "status": state,
                    "event": event(run)},
            "manual_runs": [], "jobs": jobs}


def snapshot(forge, sha, branch, with_run=True):
    """The commit's combined status: ONE request, plus the run lookup when with_run."""
    status = forge.need(f"commits/{sha}/status")
    jobs = {}
    for s in status.get("statuses") or []:
        name = re.sub(r"^CI / | \((push|pull_request)\)$", "", s["context"])
        jobs[name] = {"status": s["status"], "description": s.get("description"),
                      "url": forge.base + s["target_url"] if s.get("target_url", "").startswith("/")
                      else s.get("target_url")}
    run, manual = find_run(forge, sha) if with_run else (None, [])
    if run:
        for name, j in run_jobs(forge, run).items():
            if name in jobs:
                jobs[name]["id"] = j["id"]
    if branch is None and run:
        branch = run.get("prettyref")
    # The forge calls a commit "failure" as soon as one job fails, while others still run.
    # Finished means no job is pending; until then the state is "running" ("failing" once
    # a job has failed).
    if not jobs:
        state = "none"
    elif any(j["status"] == "pending" for j in jobs.values()):
        state = "failing" if any(j["status"] in ("failure", "error") for j in jobs.values()) \
            else "running"
    else:
        state = status.get("state") or "error"
    return {"sha": sha, "branch": branch, "state": state,
            "run": run and {"number": run["index_in_repo"], "url": run_url(forge, run),
                            "status": run.get("status"), "event": event(run)},
            "manual_runs": [{"number": r["index_in_repo"], "status": r.get("status"),
                             "url": run_url(forge, r)} for r in manual],
            "jobs": jobs}


def dispatch(forge, branch, sanitizer, interval):
    """Start the manual run on `branch`; return its number once the forge lists it."""
    before = {r["index_in_repo"] for r in forge.need("actions/runs?limit=20").get("workflow_runs") or []}
    code, body = forge.post("actions/workflows/ci.yaml/dispatches",
                            {"ref": branch, "inputs": {"sanitizer": sanitizer}})
    if code not in (200, 201, 204):
        raise CIError(f"dispatch on {branch!r}: HTTP {code}: {body[:300]!r}")
    for delay in (10, interval, interval):       # it is listed within seconds, normally
        time.sleep(delay)
        for r in forge.need("actions/runs?limit=20").get("workflow_runs") or []:
            if (r["index_in_repo"] not in before and event(r) == "workflow_dispatch"
                    and r.get("prettyref") == branch):
                return r["index_in_repo"]
    raise CIError(f"dispatched on {branch!r}, but no new manual run is listed: see "
                  f"{forge.base}/{forge.repo}/actions")


def report(snap, res, prev, logs):
    print(f"commit  {snap['sha'][:12]}  branch {snap['branch'] or '?'}  state {snap['state']}")
    if snap["run"]:
        manual = "  manual run" if snap["run"].get("event") == "workflow_dispatch" else ""
        print(f"run     {snap['run']['url']}  ({snap['run']['status']}){manual}")
    for name, j in sorted(snap["jobs"].items()):
        print(f"  {j['status']:8} {name:16} {j['description'] or ''}")
    for r in snap.get("manual_runs") or []:
        print(f"manual  run {r['number']} ({r['status']}) on this commit: --run {r['number']}")
    if snap["state"] == "none":
        print("no CI run for this commit (pushed to the CI forge? workflow started yet?)")
    if res:
        print(f"results {res['state']}")
        for job, fails in res.get("failures", {}).items():
            for f in fails:
                print(f"  FAIL {job}: {f['test']}")
                for line in f["tail"]:
                    print(f"      {line}")
    named = {job for job, fails in (res or {}).get("failures", {}).items()
             if any(f["test"] for f in fails)}
    for job, log in (logs or {}).items():
        if job in named:
            continue                       # the results above already name its failing tests
        print(f"log     {job}" + (f": {log['error']}" if log["error"] else " (end of the failing step)"))
        for summary in log["summaries"]:
            print(f"  {summary}")
        if log["tests"]:
            print(f"  failing tests: {', '.join(log['tests'])}")
        for line in log["tail"]:
            print(f"      {line}")
    if prev:
        print(f"preview {prev['url'] or '-'}  {prev.get('http', '')}  ({prev['note']})")


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ref", nargs="?", help="branch name or commit sha (default: current branch)")
    ap.add_argument("--wait", action="store_true", help="poll until every job has finished")
    ap.add_argument("--timeout", type=int, default=3600, help="--wait gives up after this (s)")
    ap.add_argument("--interval", type=int, default=60,
                    help="--wait poll interval in seconds; at least 60 (the forge bans faster pollers)")
    ap.add_argument("--json", action="store_true", help="print one JSON object")
    ap.add_argument("--run", type=int, metavar="N", help="report run number N (e.g. a manual run)")
    ap.add_argument("--dispatch", choices=SANITIZERS, metavar="SANITIZER",
                    help="start a manual sanitizer run (asan|tsan|valgrind|all) on the branch, "
                         "then report it")
    ap.add_argument("--log-lines", type=int, default=60,
                    help="lines of a failed job's log to show (default 60)")
    args = ap.parse_args()
    if args.interval < 60:
        ap.error("--interval must be at least 60: the forge rate-limits and bans faster polling")
    if args.run is not None and (args.ref or args.dispatch):
        ap.error("--run N names one run: give no REF and no --dispatch with it")
    if args.dispatch and args.ref and re.fullmatch(r"[0-9a-f]{7,40}", args.ref):
        ap.error("--dispatch runs on a branch: give a branch name, not a sha")
    try:
        forge = Forge()
        deadline = time.monotonic() + args.timeout
        number = args.run
        if args.dispatch:
            _, branch = resolve(forge, args.ref)
            number = dispatch(forge, branch, args.dispatch, args.interval)
            print(f"dispatched {args.dispatch} on {branch}: run {number}", file=sys.stderr)
        # Polls make one forge request each, at most once a minute: the forge's rate limit
        # and fail2ban ban an address that polls faster, and every agent shares one.
        if number is not None:
            found = runs_for(forge, number=number, pages=10)
            if not found:
                raise CIError(f"run {number} is not among the newest 500 runs")
            run = found[0]
            while True:
                snap = run_snapshot(forge, run, number)
                if not args.wait or snap["state"] in FINISHED or time.monotonic() > deadline:
                    break
                time.sleep(args.interval)
            sha = snap["sha"]
        else:
            sha, branch = resolve(forge, args.ref)
            while args.wait:
                state = snapshot(forge, sha, branch, with_run=False)["state"]
                if state in FINISHED or time.monotonic() > deadline:
                    break
                time.sleep(args.interval)
            snap = snapshot(forge, sha, branch)
        manual = bool(snap["run"]) and snap["run"]["event"] == "workflow_dispatch"
        finished = snap["state"] in FINISHED
        passed = snap["state"] == "success"
        failed_jobs = [n for n, j in snap["jobs"].items() if j["status"] in ("failure", "error")]
        # A manual run publishes nothing and deploys nothing: its logs are the result.
        res = results(forge, sha, [j for j in failed_jobs if j != "publish"],
                      publish_failed="publish" in failed_jobs) if finished and not manual else None
        logs = {n: log_tail(forge, snap["jobs"][n]["id"], args.log_lines)
                for n in failed_jobs if snap["jobs"][n].get("id")} if finished else {}
        prev = preview(snap["branch"], passed) if finished and not manual else None
        # A new branch's host appears some minutes after CI passes (the platform deploys it).
        while (args.wait and passed and prev and prev["url"] and prev.get("http") != 200
               and time.monotonic() < deadline):
            time.sleep(args.interval)
            prev = preview(snap["branch"], passed)
    except CIError as e:
        print(f"ci_status: {e}", file=sys.stderr)
        return EXIT_ERROR
    if args.json:
        print(json.dumps({**snap, "results": res, "logs": logs, "preview": prev}, indent=2))
    else:
        report(snap, res, prev, logs)
    return EXIT_OK if passed else EXIT_FAIL if finished else EXIT_PENDING


if __name__ == "__main__":
    sys.exit(main())
