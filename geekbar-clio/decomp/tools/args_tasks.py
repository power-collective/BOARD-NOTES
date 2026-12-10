"""Argument generators / known artefacts for tools/equiv.py, module `tasks` (src/tasks.c).

All three functions take no arguments; the random machine state is what matters, and
tools/tasks_cov.py plants realistic state for the paths random RAM rarely reaches
(state bytes 0..3, counters just past 50 / 60 / 100, mV around each threshold)."""
ARGS = {}
KNOWN = {}
