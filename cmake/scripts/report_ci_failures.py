#!/usr/bin/env python3
"""Show what failed in a CI step as GitHub annotations: they are on the run's page for everyone, the log only for people
signed in. Used by .github/workflows/ci.yml after a failed step.

    python -I cmake/scripts/report_ci_failures.py build build.log
    python -I cmake/scripts/report_ci_failures.py tests ctest-results.xml
"""

import re
import sys
import xml.etree.ElementTree as ElementTree

# GitHub keeps ten errors of a step. The last one lists what is left, so nothing goes unseen.
LIMIT = 9
ERROR = re.compile(r"(\berror [A-Z]+\d+\s*:|\bfatal error\b|: error:|CMake Error|undefined reference|ninja: error)")


def escape(text):
    return text.replace("%", "%25").replace("\r", "").replace("\n", "%0A")


def annotate(title, text):
    title = escape(title).replace(":", "%3A").replace(",", "%2C")
    print(f"::error title={title}::{escape(text)}")


def report(failures):
    for title, text in failures[:LIMIT]:
        annotate(title, text[-1500:])
    rest = failures[LIMIT:]
    if rest:
        annotate(f"{len(rest)} more", "\n".join(title for title, _ in rest)[:30000])


def build_failures(path):
    with open(path, encoding="utf-8", errors="replace") as log:
        lines = log.read().splitlines()
    found = {}
    for index, line in enumerate(lines):
        if ERROR.search(line):
            # CMake puts its message on the lines after "CMake Error".
            text = "\n".join(lines[index : index + 8]) if "CMake Error" in line else line
            found.setdefault(line.strip(), text.strip())
    return [("Build", text) for text in found.values()]


def test_failures(path):
    failures = []
    for case in ElementTree.parse(path).getroot().iter("testcase"):
        if case.find("failure") is not None:
            output = (case.findtext("system-out") or "").strip()
            failures.append((case.get("name", "?"), output or "no output"))
    return failures


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("build", "tests"):
        sys.exit(__doc__)
    try:
        failures = build_failures(sys.argv[2]) if sys.argv[1] == "build" else test_failures(sys.argv[2])
    except (OSError, ElementTree.ParseError) as error:
        sys.exit(f"{sys.argv[2]}: {error}")
    report(failures)
    print(f"{len(failures)} reported from {sys.argv[2]}")


if __name__ == "__main__":
    main()
