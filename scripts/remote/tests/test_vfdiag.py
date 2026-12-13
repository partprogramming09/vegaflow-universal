import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import vfdiag  # noqa: E402


class TestVfDiag(unittest.TestCase):
    def test_classify_table(self):
        cases = [
            (20.0, 18.5, 10.0, 0.0, "gpu"),
            (20.0, 10.0, 16.5, 0.0, "cpu"),
            (20.0, 10.0, 10.0, 5.0, "tope"),
            (20.0, 10.0, 10.0, 1.0, "mixto"),
            (20.0, None, 10.0, 0.0, "sin datos"),
            (20.0, 10.0, None, 0.0, "sin datos"),
        ]
        for frame, gb, cb, cw, expected in cases:
            with self.subTest(frame=frame, gb=gb, cb=cb, cw=cw):
                self.assertEqual(vfdiag.classify(frame, gb, cb, cw), expected)

    def test_end_to_end_gpu_and_composed(self):
        with tempfile.TemporaryDirectory() as tmp:
            csv_path = os.path.join(tmp, "cap.csv")
            with open(csv_path, "w", encoding="utf-8", newline="") as f:
                f.write(
                    "TimeInMs,MsBetweenPresents,MsGPUBusy,MsCPUBusy,MsGPUWait,MsCPUWait,PresentMode\n"
                )
                for s in range(8):
                    for i in range(5):
                        t_ms = s * 1000 + i * 200
                        f.write(f"{t_ms},50.0,47.0,20.0,0.5,0.0,Composed: Flip\n")

            res = vfdiag.analyze(os.path.join(tmp, "*.csv"), warmup=2.0)
            self.assertEqual(res["class"], "gpu")
            self.assertIn("composed", res["flags"])
            self.assertNotIn("tirones", res["flags"])

    def test_rejects_non_presentmon_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            with open(os.path.join(tmp, "x.csv"), "w", encoding="utf-8") as f:
                f.write("a,b\n1,2\n")
            with self.assertRaises(SystemExit) as cm:
                vfdiag.analyze(os.path.join(tmp, "*.csv"))
            self.assertIn("no es un CSV de PresentMon", str(cm.exception))


if __name__ == "__main__":
    unittest.main()
