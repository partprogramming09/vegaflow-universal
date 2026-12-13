import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import vfverdict  # noqa: E402


def _write_csv(path, frametime_ms, seconds=10):
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write("TimeInMs,MsBetweenPresents\n")
        for s in range(seconds):
            for i in range(10):
                t_ms = s * 1000 + i * 100
                f.write(f"{t_ms},{frametime_ms}\n")


class TestVfVerdict(unittest.TestCase):
    def test_classify_table(self):
        cases = [
            (5.0, 1.0, 9.0, "mejora"),
            (-5.0, -9.0, -1.0, "empeora"),
            (1.0, -0.1, 2.1, "igual"),
            (0.3, -1.1, 1.8, "igual"),
            (2.0, -1.0, 5.0, "no concluyente"),
            (4.0, -0.5, 8.0, "no concluyente"),
            (3.0, 0.5, 3.0, "igual"),
        ]
        for d, lo, hi, expected in cases:
            with self.subTest(d=d, lo=lo, hi=hi):
                self.assertEqual(vfverdict.classify(d, lo, hi), expected)

    def test_end_to_end_equal_and_improved(self):
        with tempfile.TemporaryDirectory() as tmp:
            for i in range(3):
                _write_csv(os.path.join(tmp, f"a_{i}.csv"), 20.0)
                _write_csv(os.path.join(tmp, f"b_eq_{i}.csv"), 20.0)
                _write_csv(os.path.join(tmp, f"b_fast_{i}.csv"), 16.0)

            res_eq = vfverdict.analyze(
                os.path.join(tmp, "a_*.csv"),
                os.path.join(tmp, "b_eq_*.csv"),
                warmup=2.0,
            )
            self.assertEqual(res_eq["verdict"], "igual")
            self.assertEqual(res_eq["n_a"], 3)
            self.assertEqual(res_eq["n_b"], 3)

            res_fast = vfverdict.analyze(
                os.path.join(tmp, "a_*.csv"),
                os.path.join(tmp, "b_fast_*.csv"),
                warmup=2.0,
            )
            self.assertEqual(res_fast["verdict"], "mejora")

    def test_missing_files_exits(self):
        with tempfile.TemporaryDirectory() as tmp:
            _write_csv(os.path.join(tmp, "a_0.csv"), 20.0)
            with self.assertRaises(SystemExit) as ctx:
                vfverdict.analyze(
                    os.path.join(tmp, "a_*.csv"),
                    os.path.join(tmp, "nope_*.csv"),
                )
            self.assertEqual(ctx.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
