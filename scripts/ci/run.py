"""Runs a build or test command and, when it fails, repeats what went wrong where people look first.

    python scripts/ci/run.py cmake --build --preset windows-ninja -- -k 0

The full log of a cloud run is thousands of lines long and only visible after signing in. This keeps the lines
that matter (compiler errors, failed tests) and shows them as annotations and in the summary of the run.
"""
import os
import re
import subprocess
import sys

COMPILER = re.compile(r"(\berror [A-Z]+\d+\b|\bfatal error\b|: error:|\bLNK\d{4}\b.*error|error LNK|CMake Error|undefined symbol)")
TEST = re.compile(r"(^stuck: |\*\*\*(Failed|Timeout|Not Run|Exception)|: FAILED:|^\s+(REQUIRE|CHECK)\w*\(|due to (a fatal error|unexpected))")
CONTEXT_AFTER_FAILURE = 8  # Catch2 prints the expression and its values below "FAILED:"

GROUP_CHARS = 3500  # one annotation holds about 4000 characters
GROUPS = 9          # and one step shows at most ten of them


def main() -> int:
    command = sys.argv[1:]
    if not command:
        print(__doc__)
        return 2
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    important: list[str] = []
    seen: set[str] = set()
    following = 0
    root = os.getcwd()
    for raw in process.stdout:
        line = raw.decode("utf-8", errors="replace").rstrip()
        print(line, flush=True)
        hit = COMPILER.search(line) or TEST.search(line)
        if ": FAILED:" in line:
            following = CONTEXT_AFTER_FAILURE + 1
        if hit or following > 0:
            following -= 1
            short = line.replace(root + os.sep, "").strip()[:600]
            if short and short not in seen:
                seen.add(short)
                important.append(short)
    code = process.wait()
    if code == 0:
        return 0

    important = important or ["The command failed without a line that looks like an error: " + " ".join(command)]
    groups = [""]
    for line in important:
        if len(groups[-1]) + len(line) > GROUP_CHARS:
            groups.append("")
        groups[-1] += line + "\n"
    for text in groups[:GROUPS]:
        escaped = text.strip().replace("%", "%25").replace("\r", "").replace("\n", "%0A")
        print(f"::error title={len(important)} lines with problems::{escaped}")
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a", encoding="utf-8") as file:
            file.write("```\n" + "\n".join(important)[:60000] + "\n```\n")
    return code if 0 < code < 256 else 1


if __name__ == "__main__":
    sys.exit(main())
