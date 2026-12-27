Milestone 13 with a real mouse and keyboard, 2026-12-27, Ryzen 7 5800X, RTX 3080, Release, build of 7717501

Tests/RealInput/milestone13_scripts.ps1: the list of findings, the script debugger, its breakpoints after a restart of the editor,
and Script Performance.

run_1_stopped.txt   19 checks passed, then the script stopped: it looked for a file in the Asset Browser, but the restarted editor had
                    remembered that the Script Editor's tab was in front. A fault of the script, not of the editor: the
                    script now brings the Asset Browser forward first.
run_2_passed.txt    the whole script, 23 of 23 checks passed, exit code 0.

The pictures are of the second run.
