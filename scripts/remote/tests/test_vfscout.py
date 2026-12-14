"""Tests for vfscout (A/B table, report) and the non-CSV rejection of vfframes/vfregress."""
import json
import os
import re
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import vfscout  # noqa: E402

CONFIG_RS = os.path.join(REPO, "rust", "vegaflow-core", "src", "policy", "config_file.rs")
MANIFEST = os.path.join(HERE, "winbridge-package", "manifest.json")


def _bool_fields():
    with open(CONFIG_RS, encoding="utf-8") as f:
        return set(re.findall(r"pub (\w+): bool,", f.read()))


class TestScoutTable(unittest.TestCase):
    def test_keys_exist_and_values_pass_manifest_regex(self):
        with open(MANIFEST, encoding="utf-8") as f:
            manifest = json.load(f)
        params = manifest["jobs"]["ab"]["params"]
        fields = _bool_fields()
        self.assertIn("restrict_game_cpu_sets", fields)
        table = vfscout.load_table()
        items = [it for lst in table.values() for it in lst]
        self.assertTrue(any(it["name"] == "cpusets" for it in table["always"]))
        for it in items:
            for k in ("ConfigA", "ConfigB"):
                self.assertRegex(it[k], params[k])
                for pair in it[k].split(","):
                    key, val = pair.split("=")
                    self.assertIn(key, fields, f"{key} no existe en config_file.rs")
                    self.assertIn(val, ("true", "false"))

    def test_bad_tables_are_rejected(self):
        good = {"name": "x", "ConfigA": "a_b=false", "ConfigB": "a_b=true"}
        cases = [
            ({"gpu": []}, "always"),
            ({"always": [], "otra": []}, "clase desconocida"),
            ({"always": [dict(good, ConfigA="A=1")]}, "patron"),
            ({"always": [dict(good, name="Bad Name")]}, "name"),
            ({"always": [{"name": "x"}]}, "exactos"),
        ]
        for table, msg in cases:
            with tempfile.TemporaryDirectory() as d:
                path = os.path.join(d, "t.json")
                with open(path, "w", encoding="utf-8") as f:
                    json.dump(table, f)
                with self.assertRaises(SystemExit) as cm:
                    vfscout.load_table(path)
                self.assertIn(msg, str(cm.exception))

    def test_abs_for_always_first_without_repeats(self):
        a = {"name": "a", "ConfigA": "k=false", "ConfigB": "k=true"}
        b = {"name": "b", "ConfigA": "k=false", "ConfigB": "k=true"}
        table = {"always": [a], "gpu": [a, b]}
        self.assertEqual([i["name"] for i in vfscout.abs_for(table, "gpu")], ["a", "b"])
        self.assertEqual([i["name"] for i in vfscout.abs_for(table, "-")], ["a"])


class TestScoutReport(unittest.TestCase):
    DIAG = {"class": "gpu", "frame_ms": 16.7, "fps": 59.9, "gpu_busy_ms": 15.1, "cpu_busy_ms": 6.0, "low1": 48.2,
            "present_mode": "Hardware: Independent Flip", "flags": ["tirones"], "hint": "baja la carga", "n_captures": 1,
            "n_frames": 7000}

    def test_report_rows(self):
        ok = {"verdict": "mejora", "change_pct": 4.5, "ci_lo": 1.2, "ci_hi": 7.8}
        text = vfscout.build_report("octopath", "2026-12-13", self.DIAG,
                                    [("cpusets", "k=false", "k=true", ok), ("otro", "k=false", "k=true", None)])
        self.assertIn("Clase: **gpu**", text)
        self.assertIn("| cpusets | `k=false` | `k=true` | mejora | +4.5 % | [+1.2 %, +7.8 %] |", text)
        self.assertIn("| otro | `k=false` | `k=true` | fallo | NA | NA |", text)
        self.assertIn("1 de 2", text)

    def test_report_without_diagnosis(self):
        text = vfscout.build_report("x", "2026-12-13", {}, [])
        self.assertIn("Clase: **sin datos**", text)
        self.assertNotIn("FPS medio", text)

    def test_write_report_from_files(self):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "diag.json"), "w") as f:
                json.dump(self.DIAG, f)
            with open(os.path.join(d, "ab.tsv"), "w") as f:
                f.write("cpusets\tk=false\tk=true\nmissing\tk=false\tk=true\n")
            with open(os.path.join(d, "cpusets.json"), "w") as f:
                json.dump({"verdict": "igual", "change_pct": 0.4, "ci_lo": -1.0, "ci_hi": 1.8}, f)
            out = vfscout.write_report(d, "octopath", "2026-12-13")
            with open(out, encoding="utf-8") as f:
                text = f.read()
        self.assertIn("| cpusets | `k=false` | `k=true` | igual | +0.4 % | [-1.0 %, +1.8 %] |", text)
        self.assertIn("| missing | `k=false` | `k=true` | fallo |", text)

    def test_read_class_falls_back(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "d.json")
            self.assertEqual(vfscout.read_class(p), "sin datos")
            for body, want in (("{}", "sin datos"), ('{"class": "cpu"}', "cpu"), ('{"class": "raro"}', "sin datos"), ("no json", "sin datos")):
                with open(p, "w") as f:
                    f.write(body)
                self.assertEqual(vfscout.read_class(p), want)


class TestNonCsvRejected(unittest.TestCase):
    def test_regress_and_frames_reject_json(self):
        with tempfile.TemporaryDirectory() as d:
            bad = os.path.join(d, "x.json")
            with open(bad, "w") as f:
                json.dump({"a": 1}, f)
            base = os.path.join(HERE, "baselines", "octopath_world.json")
            for cmd in (["vfregress.py", base, bad], ["vfframes.py", bad, bad]):
                r = subprocess.run([sys.executable, "-I", os.path.join(HERE, cmd[0])] + cmd[1:], capture_output=True, text=True)
                self.assertNotEqual(r.returncode, 0)
                self.assertIn("no es un CSV de PresentMon", r.stderr)
                self.assertNotIn("Traceback", r.stderr)


if __name__ == "__main__":
    unittest.main()
