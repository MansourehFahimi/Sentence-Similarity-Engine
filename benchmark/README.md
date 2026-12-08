# Reproduce the release benchmark

Build the C++17 detector in Release mode. Run the following commands from the repository root with Python 3. Install Matplotlib to generate the plot.

```sh
python benchmark/make_datasets.py --sample examples/benchmark-input --out data/bench --seed 2026 --sample-sizes 1 5 --synthetic-sizes 10 25 50 --repetitive-sizes 10 25 --sents-per-doc 40
python benchmark/check_labels.py data/bench
python benchmark/bench.py --exe build/sentence_detector --data data/bench --out data/results --runs 10
python benchmark/score_labels.py --exe build/sentence_detector --data data/bench --mode baseline
python benchmark/score_labels.py --exe build/sentence_detector --data data/bench --mode indexed
python -m unittest benchmark.test_bench
```

For multi-config generators, use the executable in the Release subdirectory. The generator calls the subsets drawn from the included fictional inputs “sample” workloads. Timing includes startup, input, search and output. Runs alternate order between modes after warmup and compare displayed output. See the [technical report](../docs/TECHNICAL_REPORT.md) for measured results and limits.
