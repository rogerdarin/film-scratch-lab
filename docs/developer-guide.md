# Running and adapting Film Scratch Lab

[Overview](../README.md) · [Case study](case-study.md) · [Thresholds](thresholds.md) · [Model inputs](features.md) · [Model training](training.md)

## First run

Use Python 3.9 or later, a C++17 compiler available as `c++`, the zlib development files, `ffmpeg` with libx264 and `-fps_mode` support, and `ffprobe`. Use a local directory with hard-link support and room for both input and output. The C++ program builds in a temporary directory on each run. The driver uses the Python standard library. The consolidated release was tested on Linux. The original restoration ran on macOS.

Run these commands from the repository root. The first makes the demo. The second inspects the created input and writes a CSV without rendering. The third applies example decisions to that same input and verifies a new movie.

```sh
python3 -I demo.py
python3 -I restore.py demo-output/input.mkv demo-output/scan.csv --scan
python3 -I restore.py demo-output/input.mkv demo-output/reviewed.mkv --rules examples/demo.txt
```

The [demo instructions](../examples/demo.txt) protect ten frames, supply a position on the next ten and leave the remaining 64 to the automatic pass. The reference run changed 74 of 84 frames. For another run, choose new output names. `python3 -I demo.py another-folder` creates a fresh demo.

### On a matching clip

```sh
python3 -I restore.py "clip.mkv" "proposals.csv" --scan
python3 -I restore.py "clip.mkv" "automatic.mkv"
python3 -I restore.py "clip.mkv" "reviewed.mkv" --rules "my-edits.txt"
```

The last command assumes you have written your own rules. Each render rescans the original, writes a new MKV and creates a CSV with the same stem. A scan CSV is an inspection report. Only the text file supplied with `--rules` changes the plan.

**Input limits.** Use one progressive, square-pixel 1,488 × 1,080, 8-bit `yuv420p` video stream in Matroska at 25 fps with a 1/1000 time base. A missing field-order tag is accepted, so check that the footage really is progressive. Video timestamps must be nonnegative and spaced 40 ms apart. A final packet delayed by one or two frames is allowed and retains its timestamp. The driver rejects rotated or incompatible material. Even a technically compatible transfer needs its own evaluation.

**Output.** The driver sends the repaired luma and original chroma to lossless H.264 in Matroska. It asks FFmpeg to stream-copy the other tracks and carry across chapters. It checks video timestamps, expected colour tags, selected track properties and chapter times and titles. It decodes the result and checks a CRC32 against each planned YUV frame. This detects accidental encoding or transport changes. It cannot tell whether an edit was aesthetically right. The checks do not compare every stream payload or metadata field.

**Storage.** Allow generous free space. The original 84-minute project produced a master of about 28 GB from a roughly 2 GB input. The output size depends on the pictures. The program refuses existing destinations and links completed files from a temporary directory on the same volume after validation. A filesystem without hard links will fail at this step.

## Review a decision

The CSV uses zero-based frame numbers. `time` measures elapsed time from the first displayed picture. `cut` marks a detected shot boundary. The two candidate slots can change roles between frames. A column of −1 means no candidate.

| CSV fields | How to use them |
|---|---|
| `x1`, `x2` | Centre columns proposed by the scanner, before vetoes |
| `local1`, `local2` | Decision codes after checking nearby pictures |
| `decision1`, `decision2` | Codes after the whole-shot pass |
| `flicker1`, `flicker2` | Final variation flags used for repair, including reinstated proposals |
| `review_x`, `review_strength` | Possible weak line for human review. The strength is an internal ranking value, never a probability. |
| `override`, `finish` | Instructions supplied by the user |
| `changed` | 1 if any decoded luma sample changed, 0 otherwise. Blank on a scan. |

Read a decision code only when the corresponding column exists. For example, `x1=220, decision1=0, override=skip, changed=0` means the detector accepted the candidate but the user kept the source.

| Code | Interpretation |
|---:|---|
| 0 | No veto |
| 1 | The line appears to follow the picture or travel coherently |
| 2 | Too little variation or too few useful neighbouring frames |
| 3 | Weak or ambiguous evidence |
| 4 | The column lacks independent support |
| 5 | Vertical motion consistent with scrolling |
| 6 | Too close to the image margin |
| 7 | Surrounding decisions argue against this proposal |
| 8 | Persistent track outside the calibrated positions |

### Write a correction

Use a UTF-8 text file. Blank lines and comments starting with `#` are allowed. Times use `[hh:]mm:ss.decimal`, in steps of 0.04 seconds. Include the start and exclude the end. Column 0 is the leftmost pixel.

| Rule | Effect |
|---|---|
| `skip START END` | Use the original frame as the base. |
| `repair START END X` | Replace automatic choices in the interval with a single position, 64–1,424. The estimator may still decide to change nothing. |
| `thin START END X` | Re-evaluate a fine bright mark from the source within X ± 8, with X from 12 to 1,475. Edits outside that strip survive. |
| `fold START END X` | Apply the robe-specific refinement to an existing repair. X ranges from 30 to 1,454. Only rows below 440 and columns X − 13 through X + 15 can darken. |

Only `skip` and `thin` may overlap. Conflicting instructions stop the run. The [film example](../examples/film.txt) belongs to one particular cut. It never loads implicitly. An edit affects the output of its own frames. It does not change the evidence used to match neighbouring pictures.

## Where to change the code

To trace a frame through the program, start with the CSV and follow the rows below in order. The [threshold guide](thresholds.md) gives the units and boundary cases behind the decisions. Once inside `recover`, the numbered comments beside `features[]` match the [model input reference](features.md).

| Task | Starting point |
|---|---|
| Read a movie and control the pipeline | [restore.py](../restore.py), [media.py](../engine/media.py) |
| Detect lines and possible cuts | [core.cpp](../engine/core.cpp), [secondary.hpp](../engine/secondary.hpp), [wide.hpp](../engine/wide.hpp), [burst.hpp](../engine/burst.hpp) |
| Compare a line with scene motion | [motion.hpp](../engine/motion.hpp), [decide.hpp](../engine/decide.hpp), [support.hpp](../engine/support.hpp) |
| Bridge short gaps without crossing a cut | [continuity.py](../engine/continuity.py) |
| Match neighbouring frames, compute features and predict a correction | [repair.hpp](../engine/repair.hpp), [fitted tables](../engine/models/) |
| Limit flicker, protect edges and recover fine detail | [residual.hpp](../engine/residual.hpp), [consensus.hpp](../engine/consensus.hpp), [ridgefix.hpp](../engine/ridgefix.hpp) |
| Apply reviewed exceptions | [rules.py](../engine/rules.py), [finishing.hpp](../engine/finishing.hpp), [edge.hpp](../engine/edge.hpp), [fold.hpp](../engine/fold.hpp) |
| Render in batches and record checksums | [render.hpp](../engine/render.hpp) |

The C++ implementation builds as a single translation unit. The headers share state and include order. Each command runs in its own process. Do not assume that two simultaneous clips can share the global frame buffers in a native app.

## A practical first Mac app

Start with a review window. Run the scanner as a background process, group consecutive positions into passages within each shot and put them on a timeline. Let a click jump to a loop with the source and repair synchronised at normal speed. Add a magnified crop and a switch that shows the actual changed pixels. A user reviewing the door should be able to keep it and still remove the nearby scratch.

Store choices in an editable sidecar beside a project file, together with the source identity and time base. The current CSV and text format let a SwiftUI prototype exercise this interaction before moving the image processing into an app. A preview needs the same shot decisions and neighbouring frames as the full render. Running the detector on a tightly trimmed clip can give different answers.

For a native port, first separate frame storage, motion state and fitted tables. Pass explicit plane strides, dimensions, timestamps and immutable shot decisions across a narrow C or C++ boundary. Keep one processing context per clip. Preserve the current implementation as a reference until the decoded output, masks and frame timing agree on identical fixtures.

**Generalisation needs new evidence.** The main search is concentrated at columns 116–320. The persistent secondary track is constrained to 570–620. Short events have different checks. The main scratch also has a fitted tilt. Strip widths, row bands, time windows and the lower part of the robe are calibrated in pixels or frames. Change them together and validate on unrelated scans. Resizing every movie to this transfer would disguise these assumptions.

## Tests and illustrations

```sh
python3 -I tests/test_motion.py
python3 -I tests/test_pipeline.py
```

The first checks the shared middle frame, the deliberately ambiguous fixed scratch and seven shot-level rules. The second exercises invalid edits, timing boundaries, the film list, scan/render agreement, all four edits, stream copying, chapter retention and refusal to overwrite. Its media fixture uses silence and a one-word subtitle.

A third script, [compare.py](../tools/compare.py), measures the program against DeScratch on excerpts of the original film. It needs that film and extra packages. The [case study](case-study.md#how-it-compares-with-descratch) explains the set-up and the results.

The lattice, the door studs and the opening door in its `CLEAN` list are the known failures of the automatic pass, with exact start times. Use them to check any change to the motion test. Run the `KNOWN` and `REAL` passages as well, because a detector that finds nothing would also leave the clean ones alone.

### Checking a port or a refactor

Keep one baseline build and run both builds on the same demo input with identical instructions. Compare the CSVs first. If they differ, look for the earliest difference in a proposed column, veto, flicker flag or override. Next compare the decoded pictures. For example, from a directory containing `baseline.mkv` and `candidate.mkv`, run

```sh
for clip in baseline candidate; do
  ffmpeg -nostdin -v error -i "$clip.mkv" -map 0:v:0 -pix_fmt yuv420p \
    -fps_mode passthrough -c:v rawvideo -f framemd5 -hash sha256 - > "$clip.frames" || exit 1
done
diff -u baseline.frames candidate.frames
```

Each data row records timing, size and a SHA-256 digest of a decoded frame including both chroma planes. If the tools have different versions, compare the data rows separately from the header comments. The container bytes may vary between encodes. For a model port, compare the [training rows](features.md) as well. Matching output on one pan cannot establish how the detector behaves on a new collection.

### Illustrations

To regenerate the two synthetic illustrations, first run `demo.py`. The comparison renderer also uses Inkscape and DejaVu fonts. The [door timeline](door.svg) is a static figure from the historical edit log.

```sh
c++ -std=c++17 -O2 tests/experiment.cpp -o experiment
./experiment --slice | python3 -I tools/chart.py > docs/trace.svg
python3 -I tools/figure.py
```
