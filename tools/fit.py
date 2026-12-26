"""Fit and export one C++ predictor from paired float32 feature rows."""

import argparse
import os
from pathlib import Path
import sys
import tempfile
import subprocess as sp

os.environ.setdefault("OMP_NUM_THREADS", "4")
os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")
import numpy as np
from sklearn.ensemble import HistGradientBoostingRegressor


def export(model, handle):
    """Write a fitted scalar booster as C++ split tables to an open text handle.

    The example uses at most 29 leaves per tree and one tree per iteration.
    Private scikit-learn fields must match this layout. fit checks a sample
    of the compiled predictions before publishing a header.
    """
    handle.write("""// Small regression tree ensemble. Predicts a bounded luminance correction.
struct Split{int index,left,right;float value;};
constexpr Split Tree[][57]={
""")
    # scikit-learn exposes this representation through private attributes.
    # Verify the exported C++ predictions before accepting the file.
    for iteration in model._predictors:
        handle.write("{\n")
        for node in iteration[0].nodes:
            field = -1 if node["is_leaf"] else int(node["feature_idx"])
            val = float(node["value"] if field < 0 else node["num_threshold"])
            handle.write("{%d,%d,%d,%.10ef},\n" % (field, node["left"], node["right"], val))
        handle.write("},\n")
    handle.write(
        "};\ninline float predict(const float* f) {\n float r=%.10ef;\n"
        % float(model._baseline_prediction[0, 0])
    )
    handle.write(""" for(const auto &tree:Tree){
  const auto *p=tree;
  while(p->index>=0)p=&tree[f[p->index]<=p->value?p->left:p->right];
  r+=p->value;
 }
 return r;
}
""")


def fit(args):
    """Train one predictor and save a new checked header from CLI arguments.

    args.data lists native float32 files with 45 values per row. args.loss
    selects absolute or squared error. args.out must be unused. The first
    columns hold the signed correction and positive scale. Keep the remaining
    43 values in the exact order defined by the feature reference.
    """
    if os.path.lexists(args.out):
        sys.exit("Use a new output header name.")
    rows = []
    for filename in args.data:
        if filename.stat().st_size % 180:
            sys.exit(f"Incomplete 45-float record in {filename}.")
        rows.append(np.fromfile(filename, dtype="=f4").reshape(-1, 45))
    data = np.concatenate(rows)
    if len(data) < 320 or not np.isfinite(data).all() or np.any(data[:, 1] <= 0):
        sys.exit("Supply at least 320 finite examples with positive scales.")
    correction, scale = data[:, 0], data[:, 1]
    features = np.ascontiguousarray(data[:, 2:])
    target = (correction / scale).clip(-1.32, 1.32)
    weight_exponent, trees = (1.06, 108) if args.loss == "absolute" else (1.14, 92)
    weights = scale**weight_exponent
    weights /= weights.mean()
    model = HistGradientBoostingRegressor(
        loss=args.loss + "_error",
        learning_rate=0.13,
        max_iter=trees,
        max_leaf_nodes=29,
        min_samples_leaf=160,
        l2_regularization=1.4,
        max_bins=126,
        early_stopping=False,
        random_state=5,
    )
    model.fit(features, target, sample_weight=weights)
    with tempfile.TemporaryDirectory(dir=args.out.parent) as work:
        root = Path(work)
        header = root / "model.hpp"
        with header.open("x", encoding="ascii") as f:
            export(model, f)
        source, exe = root / "check.cpp", root / "check"
        source.write_text(
            """#include <cstdio>
#include "model.hpp"
int main(){
    float features[43];
    while(std::fread(features,sizeof(float),43,stdin)==43){
        float p=predict(features);
        if(std::fwrite(&p,sizeof(float),1,stdout)!=1)return 1;
    }
    return std::ferror(stdin) || std::fflush(stdout);
}
""",
            encoding="ascii",
        )
        sp.run(["c++", "-O2", "-std=c++17", source, "-o", exe], check=True)
        check = features[:: max(1, len(features) // 2048)]
        observed = np.frombuffer(sp.check_output([exe], input=check.tobytes()), dtype="=f4")
        np.testing.assert_allclose(observed, model.predict(check), rtol=1e-5, atol=3e-6)
        os.link(header, args.out)
    print(f"{len(features)} examples, {trees} trees, {len(check)} export checks passed.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("loss", choices=("absolute", "squared"))
    p.add_argument("out", type=Path)
    p.add_argument("data", nargs="+", type=Path)
    fit(p.parse_args())
