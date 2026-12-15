import os
import sys
import unittest
from pathlib import Path

from no_compile_job import run_restricted


@unittest.skipUnless(os.name == "nt", "Windows job objects required")
class NoCompileJobTests(unittest.TestCase):
    def test_denies_child_process_even_when_parent_requests_one(self):
        code = (
            "import subprocess,sys\n"
            "try:\n"
            " subprocess.run([sys.executable,'-c','pass'], check=True)\n"
            "except OSError:\n"
            " sys.exit(0)\n"
            "sys.exit(9)\n"
        )
        self.assertEqual(run_restricted(sys.executable, ["-c", code], Path.cwd(),
                                        os.environ.copy(), 20), 0)

    def test_timeout_terminates_process(self):
        assigned = []
        with self.assertRaises(TimeoutError):
            run_restricted(sys.executable, ["-c", "import time; time.sleep(20)"], Path.cwd(),
                           os.environ.copy(), 1, on_assigned=assigned.append)
        self.assertEqual(len(assigned), 1)
        self.assertGreater(assigned[0], 0)

    def test_evidence_failure_prevents_process_resume(self):
        def fail(_):
            raise RuntimeError("evidence unavailable")
        with self.assertRaisesRegex(RuntimeError, "evidence unavailable"):
            run_restricted(sys.executable, ["-c", "raise SystemExit(9)"], Path.cwd(),
                           os.environ.copy(), 20, on_assigned=fail)


if __name__ == "__main__":
    unittest.main()
