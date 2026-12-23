"""Runs one part of the tests; run-tests.sh runs all parts at the same time.

    python3 -m tests.part NUMBER

Only the long tests are assigned by name, everything else is in the last part,
so a new test cannot be forgotten. No split gets below the longest test, the
complete guided run of about 200 s; the other parts stay shorter than that.
"""

import sys
import unittest

SINGLE = "tests.test_script.SingleTests"
LONG_TESTS = [
    {"tests.test_script.AllTests.test_a_healthy_soloist_passes_with_a_trial_run_marked_as_such"},
    {
        f"{SINGLE}.test_stuck_skips_are_reported_and_a_test_can_be_repeated",  # 90 s
        f"{SINGLE}.test_a_silent_next_track_is_found",  # 80 s
    },
]


def every_test(suite: unittest.TestSuite):
    for entry in suite:
        if isinstance(entry, unittest.TestSuite):
            yield from every_test(entry)
        else:
            yield entry


def main() -> int:
    number = int(sys.argv[1])
    tests = {test.id(): test for test in every_test(unittest.defaultTestLoader.discover("tests", top_level_dir="."))}
    assigned = set().union(*LONG_TESTS)
    if missing := assigned - tests.keys():
        sys.exit(f"tests/part.py names tests that do not exist: {', '.join(sorted(missing))}")
    chosen = LONG_TESTS[number - 1] if number <= len(LONG_TESTS) else tests.keys() - assigned
    suite = unittest.TestSuite(test for name, test in tests.items() if name in chosen)
    return 0 if unittest.TextTestRunner().run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
