# What the two predictors learned

[Overview](../README.md) · [Case study](case-study.md) · [Developer guide](developer-guide.md) · [Model inputs](features.md) · [Thresholds](thresholds.md)

The detector proposes a column. The motion checks decide whether an edit is justified. Only then do the fitted trees estimate a brightness correction for an individual pixel. They have no vocabulary of faces, objects or costumes.

## Origin of the included tables

Both predictors were fitted from one 834-frame excerpt of *Durch die Wüste*. Clean regions were moved into the test strip and paired with transferred or simulated damage. Examples included narrow, wide, broken and tilted lines, variations in opacity, light and dark edges, gaps and intact regions. A second 1,308-frame excerpt was used during development and testing. It was not an independent, untouched benchmark.

| C++ table | Objective | Pixel examples | Trees | Weight exponent |
|---|---|---:|---:|---:|
| [absolute.hpp](../engine/models/absolute.hpp) | Absolute error | 2,509,220 | 108 | 1.06 |
| [squared.hpp](../engine/models/squared.hpp) | Squared error | 1,750,331 | 92 | 1.14 |

Pixel examples share underlying frames. Millions of rows still represent a very small range of films, scans and textures. The two headers contain the fitted splits and leaf values. They load without Python model files, a network connection or a training library.

## The correction

See `recover` in [repair.hpp](../engine/repair.hpp). At a pixel with observed luma `p`, define `a` as its difference from a spatial estimate and `b` as its difference from a motion-aligned temporal median. The scale is `3 + 0.54 × |a| + 0.46 × |b|`.

The [43 model inputs](features.md) include those differences, local gradients, side-to-side contrast, temporal spread, support from clean views and the quality of the motion fit. The training target is `(p − clean) / scale` clipped to ±1.32. Weights are proportional to the scale raised to the exponent in the table, normalised to mean one.

The initial estimate combines 69% of the absolute-error prediction and 31% of the squared-error prediction, multiplied by the scale. Local checks adjust the blend when the trees disagree, when a short event has a trustworthy clear view or when a broken bright line has strong support. The code clips the correction, tapers the strip edges and leaves very small changes alone.

## Train an example on the synthetic pan

This optional exercise lets you follow the path from pairs of pictures to portable C++ tables. It uses NumPy and scikit-learn. The main application needs neither. Run it in a Python environment where those two packages are installed. The writer was tested with scikit-learn 1.8.0 and uses its internal tree representation.

From the project root, choose an unused build folder and run

```sh
mkdir -p build
c++ -std=c++17 -O2 -ffp-contract=off -pthread tools/rows.cpp -lz -o build/rows
./build/rows > build/example.f32
python3 tools/fit.py absolute build/absolute.hpp build/example.f32
python3 tools/fit.py squared build/squared.hpp build/example.f32
```

[rows.cpp](../tools/rows.cpp) uses the same [landscape](../examples/pattern.hpp) as the demo, with strong, faint and absent damage. It supplies a known centre, selects four frames per condition and collects a regular subsample of the actual reconstruction features. Each record is 45 native-endian float32 values, with the observed-minus-clean luma difference first, then the positive scale and the 43 features in source order. The [input reference](features.md) gives the byte offsets and shows how to trace a single column through the exporter.

[fit.py](../tools/fit.py) accepts one or more such files. The reference exercise yielded 29,436 records. For each model, the exporter compiled the new header and compared 2,103 C++ predictions with the Python model before saving it. This checks conversion accuracy. It says nothing about how good the fitted model is on new material.

The new headers stay in `build/`. The film-trained tables remain installed. The private training rows and saved pixel patches are absent, so the example cannot reproduce those original weights. Using this exercise to train on the pan and then reporting the same pan as an independent test would be misleading.

For a new study, separate whole films or scans before making any crops. Reserve clean footage with real vertical lines and hold out difficult damaged passages. Measure detection, unwanted changes and reconstruction separately. Inspect the failures in motion alongside the numbers.
