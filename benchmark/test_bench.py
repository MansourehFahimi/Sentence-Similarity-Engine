"""Harness tests against the mock CLI (not real measurements).  Run: python -m unittest benchmark.test_bench -v"""
import csv
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
import bench  # noqa: E402
import check_labels  # noqa: E402
import make_datasets  # noqa: E402
import score_labels  # noqa: E402

MOCK = f'"{sys.executable}" "{Path(__file__).parent / "mock_detector.py"}"'


def tiny_dataset(root, name, n_docs):
    docs = [(f"document{i}.txt", f"Sentence number {i} is here. Another one follows today.") for i in range(1, n_docs + 1)]
    make_datasets.write_dataset(root, name, "A main sentence here. Another one follows today.", docs,
                                {"series": "tiny"})


class BenchTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.data = Path(self.tmp.name, "data")
        for n in (1, 3):
            tiny_dataset(self.data, f"tiny_{n}", n)
        self.out = Path(self.tmp.name, "out")
        os.environ.pop("MOCK_FAIL", None)
        os.environ.pop("MOCK_DIFF", None)

    def tearDown(self):
        os.environ.pop("MOCK_FAIL", None)
        os.environ.pop("MOCK_DIFF", None)
        self.tmp.cleanup()

    def test_csv_format_and_counts(self):
        raw = bench.run_benchmark(MOCK, self.data, self.out, runs=3, timeout=30, log=lambda *_: None)
        self.assertEqual(len(raw), 2 * 3 * 2)
        with open(self.out / "raw_runs.csv") as f:
            rows = list(csv.DictReader(f))
        self.assertEqual(len(rows), 12)
        for col in ("series", "folder", "n_docs", "mode", "run", "wall_ms", "search"):
            self.assertIn(col, rows[0])
        with open(self.out / "summary.csv") as f:
            summ = list(csv.DictReader(f))
        self.assertEqual(len(summ), 4)
        self.assertTrue(any(r["speedup"] for r in summ))
        self.assertTrue((self.out / "environment.json").is_file())

    def test_alternating_order(self):
        raw = bench.run_benchmark(MOCK, self.data, self.out, runs=2, timeout=30, log=lambda *_: None)
        first = [r["mode"] for r in raw if r["folder"] == "tiny_1" and r["run"] in (1, 2)]
        self.assertEqual(first, ["baseline", "indexed", "indexed", "baseline"])

    def test_nonzero_exit_is_caught(self):
        os.environ["MOCK_FAIL"] = "indexed"
        with self.assertRaises(bench.BenchError):
            bench.run_benchmark(MOCK, self.data, self.out, runs=1, timeout=30, log=lambda *_: None)

    def test_output_mismatch_is_caught(self):
        os.environ["MOCK_DIFF"] = "1"
        with self.assertRaises(bench.BenchError):
            bench.run_benchmark(MOCK, self.data, self.out, runs=1, timeout=30, log=lambda *_: None)

    def test_missing_executable_is_caught(self):
        with self.assertRaises(bench.BenchError):
            bench.run_benchmark("no_such_program_xyz", self.data, self.out, runs=1, timeout=30, log=lambda *_: None)

    def test_labels_match_document_content(self):
        import random
        rng = random.Random(7)
        words = [f"word{i}" for i in range(300)]

        def sent():
            return " ".join(rng.choice(words) for _ in range(rng.randint(8, 16))) + "."

        sample = Path(self.tmp.name, "sample")
        (sample / "documents").mkdir(parents=True)
        main_sents = [sent() for _ in range(30)]
        (sample / "main_doc.txt").write_text(" ".join(main_sents))
        for i in range(1, 21):
            (sample / "documents" / f"document{i}.txt").write_text(" ".join(sent() for _ in range(40)))
        out = Path(self.tmp.name, "gen")
        make_datasets.build_synthetic(sample, out, [300], seed=1, sents_per_doc=12)
        d = out / "synthetic_300"
        with open(d / "labels.csv") as f:
            labels = list(csv.DictReader(f))
        per_doc = {}
        for lab in labels:
            per_doc.setdefault(lab["document"], []).append(lab)
        self.assertGreater(sum(len(v) for v in per_doc.values()), 100)
        for doc, labs in per_doc.items():
            text = (d / "documents" / doc).read_text()
            self.assertLessEqual(len(labs), 12)
            for lab in labs:
                if lab["kind"] == "exact":
                    self.assertIn(main_sents[int(lab["main_sentence_1based"]) - 1], text,
                                  f"{doc}: exact label overwritten")
        total, problems = check_labels.audit(d)
        self.assertGreater(total, 100)
        self.assertEqual(problems, [])
        with open(d / "labels.csv", newline="") as f:
            rows = list(csv.DictReader(f))
        self.assertEqual(len({(r["document"], r["main_sentence_1based"]) for r in rows}), len(rows),
                         "same main sentence labelled twice in one document")
        # tamper with one label: the audit must notice
        first = rows[0]
        wrong = {"exact": "edit2", "edit1": "exact", "edit2": "exact", "hardneg": "exact"}[first["kind"]]
        rows[0]["kind"] = wrong
        with open(d / "labels.csv", "w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            w.writerows(rows)
        self.assertNotEqual(check_labels.audit(d)[1], [])

    def test_edits_keep_sentence_ending(self):
        import random
        rng = random.Random(11)
        vocab = [f"v{i}" for i in range(50)]
        for _ in range(500):
            words = [rng.choice(["the", "of", "state", "law", "we", "people"]) for _ in range(rng.randint(7, 20))]
            words[-1] = "people."
            for edits in (1, 2, 5):
                out = make_datasets.edit_words(rng, words, edits, vocab)
                self.assertTrue(out.endswith("."), out)
                self.assertEqual(len(make_datasets.split_sentences(out)), 1, out)
        self.assertTrue(make_datasets.edit_words(rng, "we say \"yes.\"".split() + ["to", "all", "of", "you", "now."], 2, vocab).endswith("."))

    def test_planted_distance_is_the_label(self):
        import random
        rng = random.Random(5)
        vocab = [f"v{i}" for i in range(80)]
        for _ in range(300):
            words = [rng.choice(["alpha", "beta", "gamma", "delta", "-", "x"] + vocab[:5]) for _ in range(rng.randint(6, 25))]
            text = " ".join(words) + "."
            for intended in (1, 2):
                cand, kind, dist = make_datasets.make_planted(rng, text, intended, vocab)
                self.assertEqual(make_datasets.real_distance(text, cand), dist)
                self.assertIn(kind, ("exact", f"edit{intended}"))
                self.assertEqual(dist, 0 if kind == "exact" else intended)

    def test_hard_negatives_never_match(self):
        import random
        rng = random.Random(3)
        for vocab in (["alpha", "beta", "gamma", "delta"], [f"v{i}" for i in range(500)]):
            for trial in range(400):
                words = [rng.choice(["the", "of", "state,", "power.", "to", "a", "law", "we"] + vocab[:3])
                         for _ in range(rng.randint(12, 30))]
                neg = make_datasets.make_hard_negative(rng, words, vocab)
                self.assertFalse(make_datasets.is_match(" ".join(words), neg), f"{words} -> {neg}")

    def test_osa_helper(self):
        self.assertEqual(make_datasets.osa(["a", "b", "c"], ["a", "c", "b"]), 1)
        self.assertEqual(make_datasets.osa(["a", "b"], ["a", "b"]), 0)
        self.assertEqual(make_datasets.osa([], ["a", "b"]), 2)
        self.assertEqual(make_datasets.osa("we read old books daily".split(), "we read new books daily".split()), 1)

    def test_score_labels_counts_found_missed_and_extra(self):
        # The mock prints "1) document1.txt   similarity 10.0%"; with 10 main sentences that is 1 match.
        def make(name, labels):
            d = make_datasets.write_dataset(self.data, name, "x. y.", [("document1.txt", "a b c d e.")],
                                            {"series": "t", "main_sentences": 10}, labels)
            return d
        ok = make("score_ok", [("document1.txt", 1, "exact", 0)])
        s, problems = score_labels.score_dataset(MOCK, ok, "indexed")
        self.assertEqual((s["planted"], s["found"], s["missed"], s["extra"]), (1, 1, 0, 0))
        self.assertEqual(problems, [])
        miss = make("score_miss", [("document1.txt", 1, "exact", 0), ("document1.txt", 2, "edit1", 1)])
        s, problems = score_labels.score_dataset(MOCK, miss, "indexed")
        self.assertEqual((s["planted"], s["found"], s["missed"], s["extra"]), (2, 1, 1, 0))
        self.assertEqual(len(problems), 1)
        extra = make("score_extra", [("document1.txt", 1, "hardneg", 6)])
        s, problems = score_labels.score_dataset(MOCK, extra, "indexed")
        self.assertEqual((s["planted"], s["found"], s["missed"], s["extra"]), (0, 0, 0, 1))
        self.assertEqual(s["extra_in_docs_with_hardneg"], 1)

    def test_score_labels_parses_output_blocks(self):
        out = ("1) document7.txt   similarity 42.5%\n   \"a\"\n   \"b\"\n"
               "2) document2.txt   similarity 18.0%\n3) document1.txt   similarity 0.0%\n")
        self.assertEqual(score_labels.reported_matches(out, 200), {"document7.txt": 85, "document2.txt": 36, "document1.txt": 0})

    def test_split_sentences_keeps_abbreviations_together(self):
        s = make_datasets.split_sentences
        self.assertEqual(s("He remained at St. Petersburg, and left. Then he came back."),
                         ["He remained at St. Petersburg, and left.", "Then he came back."])
        self.assertEqual(s("Mr. Webster spoke. The end."), ["Mr. Webster spoke.", "The end."])
        self.assertEqual(s("By J. K. Rowling it was written. Next."), ["By J. K. Rowling it was written.", "Next."])
        self.assertEqual(s("It was 3.5 percent. Yes!  Really?"), ["It was 3.5 percent.", "Yes!", "Really?"])
        self.assertEqual(s("They moved on. St. Paul is a city."), ["They moved on.", "St. Paul is a city."])

    def test_split_exe_handles_spaces_relative_and_forward_slash_paths(self):
        folder = Path(self.tmp.name, "my dir")
        folder.mkdir()
        exe = folder / "detector.exe"
        exe.write_text("x")
        expected = [os.path.abspath(exe)]
        # absolute path with spaces, unquoted
        self.assertEqual(bench.split_exe(str(exe)), expected)
        # the same path with forward slashes
        self.assertEqual(bench.split_exe(str(exe).replace("\\", "/")), expected)
        # quoted path
        self.assertEqual(bench.split_exe('"' + str(exe) + '"'), expected)
        # relative path with forward slashes, from another working directory
        old = os.getcwd()
        try:
            os.chdir(self.tmp.name)
            actual = bench.split_exe("my dir/detector.exe")
            self.assertEqual(len(actual), 1)
            self.assertTrue(os.path.isabs(actual[0]))
            self.assertTrue(os.path.samefile(actual[0], exe))
        finally:
            os.chdir(old)
        # a command line is still split, and an existing first word becomes absolute
        script = Path(self.tmp.name, "tool.py")
        script.write_text("x")
        try:
            os.chdir(self.tmp.name)
            self.assertEqual(bench.split_exe("python tool.py"), ["python", "tool.py"])
            actual = bench.split_exe("tool.py --x")
            self.assertEqual(actual[1:], ["--x"])
            self.assertTrue(os.path.isabs(actual[0]))
            self.assertTrue(os.path.samefile(actual[0], script))
        finally:
            os.chdir(old)
        cmd = bench.command(str(exe), "some data", "indexed")
        self.assertEqual(cmd, expected + ["--data-dir", "some data", "--mode", "indexed", "--timings"])

    def test_relative_forward_slash_exe_actually_runs(self):
        # Reproduces the Windows crash: a relative path with forward slashes to a real program.
        import stat
        folder = Path(self.tmp.name, "tool dir")
        folder.mkdir()
        if os.name == "nt":
            exe = folder / "tool.cmd"
            exe.write_text("@echo off\r\necho 1) document1.txt   similarity 10.0%%\r\nexit /b 0\r\n")
        else:
            exe = folder / "tool.sh"
            exe.write_text("#!/bin/sh\necho '1) document1.txt   similarity 10.0%'\n")
            exe.chmod(exe.stat().st_mode | stat.S_IEXEC)
        old = os.getcwd()
        try:
            os.chdir(self.tmp.name)
            wall, phases, out = bench.run_once("tool dir/" + exe.name, self.tmp.name, "indexed", 30, capture_stdout=True)
        finally:
            os.chdir(old)
        self.assertIn(b"similarity 10.0%", out)

    def test_empty_data_folder(self):
        empty = Path(self.tmp.name, "empty")
        empty.mkdir()
        with self.assertRaises(bench.BenchError):
            bench.run_benchmark(MOCK, empty, self.out, runs=1, timeout=30, log=lambda *_: None)


if __name__ == "__main__":
    unittest.main()
