"""Select API-013 cases and decide whether scheduled CI needs a full run."""

import argparse
import json
import subprocess
import sys
import xml.etree.ElementTree as ET

STRIDE = 50
CONCLUSIONS = {"action_required", "cancelled", "failure", "neutral", "skipped",
               "stale", "success", "timed_out", "startup_failure"}


def sample(run_number, registered):
    start = run_number % STRIDE + 1
    count = len(range(start, registered + 1, STRIDE))
    if not count:
        raise ValueError("empty API-013 sample")
    return start, count


def count_matches(path, expected):
    count = 0
    try:
        for _, case in ET.iterparse(path):
            if case.tag == "testcase":
                if case.get("status") != "run" or case.find("skipped") is not None:
                    return False
                count += 1
                case.clear()
    except (OSError, ET.ParseError):
        return False
    return count == expected and count > 0


def github_api(endpoint):
    return json.loads(subprocess.check_output(["gh", "api", endpoint], timeout=20))


def already_green(repository, commit, fetch=github_api):
    """Read one newest-first page. Uncertainty always keeps the full run."""
    actions = f"repos/{repository}/actions"
    try:
        runs = fetch(f"{actions}/workflows/ci.yml/runs?branch=main&head_sha={commit}"
                     "&status=completed&per_page=100")["workflow_runs"]
        if not isinstance(runs, list):
            return False, "invalid workflow runs"
        for run in runs:
            if not all(isinstance(run[key], str) and run[key] for key in
                       ("head_branch", "head_sha", "event", "status", "conclusion")):
                return False, "invalid workflow run"
            if (run["head_branch"] != "main" or run["head_sha"] != commit
                    or run["event"] not in ("schedule", "workflow_dispatch")):
                continue
            number = run["id"]
            if type(number) is not int or number <= 0 or run["status"] != "completed":
                return False, "invalid completed run"
            jobs = fetch(f"{actions}/runs/{number}/jobs?per_page=100")["jobs"]
            if not isinstance(jobs, list) or not all(isinstance(job["name"], str) for job in jobs):
                return False, "invalid jobs"
            native, = [job for job in jobs if job["name"] == "native"]
            result = run["conclusion"]
            if (native["status"] != "completed" or native["conclusion"] not in CONCLUSIONS
                    or result not in CONCLUSIONS):
                return False, "invalid run or native result"
            if native["conclusion"] == "skipped":
                continue
            return result == "success", f"full run {number} concluded {result}"
        return False, "no completed full run found"
    except (KeyError, TypeError, ValueError, OSError, RecursionError, subprocess.SubprocessError) as error:
        return False, f"cannot verify full run ({type(error).__name__})"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    select = commands.add_parser("sample")
    select.add_argument("--run-number", type=int, required=True)
    select.add_argument("--registered", type=int, required=True)
    check = commands.add_parser("check-count")
    check.add_argument("report")
    check.add_argument("expected", type=int)
    green = commands.add_parser("already-green")
    green.add_argument("--repository", required=True)
    green.add_argument("--commit", required=True)
    args = parser.parse_args()
    if args.command == "sample":
        try:
            print(*sample(args.run_number, args.registered))
        except ValueError as error:
            parser.error(str(error))
    elif args.command == "check-count":
        if not count_matches(args.report, args.expected):
            parser.error(f"expected {args.expected} executed API-013 cases in {args.report}")
    else:
        decision, reason = already_green(args.repository, args.commit)
        print(reason, file=sys.stderr)
        print("true" if decision else "false")


if __name__ == "__main__":
    main()
