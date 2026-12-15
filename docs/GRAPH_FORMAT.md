# Graph format

Loom saves pipelines as JSON with `"format": "loom-graph"`. The desktop app, the runner (`resources/python/runner.py`) and the web viewer all read the same file.

```jsonc
{
  "format": "loom-graph",
  "version": 1,
  "nodes": [
    {
      "id": 3,                                   // unique integer
      "target": "sklearn.preprocessing.StandardScaler",  // import path run by the runner
      "kind": "class",                           // "class" | "function"
      "title": "StandardScaler",                 // display name
      "category": "Preprocessing",
      "package": "sklearn",
      "x": 500, "y": 0,                          // canvas position
      "params": { "with_mean": "True" },         // only values the user set; Python literals as strings
      "brick": { "...": "full brick metadata: module, doc, params, caps" }   // optional but recommended
    }
  ],
  "edges": [
    { "from": 2, "to": 3, "slot": 0 }            // slot: null = whole output, n = item n, "obj" = fitted object
  ],
  "custom_code": "def my_loss(pred, target): ...",   // optional: your functions/classes, run as module `loom_custom`
  "meta": { "model": { "path": "m.onnx", "format": "onnx", "params": 1418 } },   // optional: present for model views
  "run": {                                        // optional, written when the pipeline was run before saving
    "3": {
      "ms": 1.57, "type": "ndarray", "shape": "(112, 4)", "dtype": "float64", "bytes": 3584,
      "stats": { "min": -2.4, "max": 3.1, "mean": 0.0, "std": 1.0, "nan": 0, "inf": 0, "zero_frac": 0.0, "hist": [1, 4, 9] },
      "preview": "[[ 0.1  -1.2 ...]]",
      "train": { "loss": [1.0, 0.7], "val_loss": [null, 0.8], "metric": [0.5, 0.6], "metric_name": "accuracy", "epochs": 2 }
    }
  }
}
```

**Order matters.** The inputs of a node are its incoming edges in the order they appear in `edges`.

**Brick metadata.** If `brick` is missing, Loom still runs the pipeline from `target` and `kind`. The analyzer and viewer need `brick.caps` and `brick.category` to recognise preprocessing and metrics.

**Edge slots.** `null` passes the whole output, an integer picks one item of a tuple/list output, `"obj"` passes the object itself: the fitted estimator for a class brick, the function for a function brick, the instance for an untrained model. A node with no inputs whose outgoing edges are all `"obj"` is not called; it only provides the object.

**Always re-run.** A node may carry `"cache": false`; its result is never reused from the cache, and neither is anything downstream of it. The key is omitted otherwise.

**Training bricks.** `loom.ModelInput`, `loom.Model` and `loom.Train` are built in. Everything between a `ModelInput` and a `Model` is assembled into one model. `Train` takes `model, X, y` and optionally a loss (an `"obj"` edge), in the order of the edges.

**Custom code.** `custom_code` is executed before the graph runs as the module `loom_custom`, so a brick with target `loom_custom.my_loss` resolves normally. Loom reads it with `ast` to build bricks and never executes it for that.

**Model views.** A graph with `meta.model` shows a model file (ONNX): bricks have `kind: "op"` and `target: "onnx::Conv"`, nodes carry read-only `info` (`params`, `weights` with statistics, `outputs` with shapes), and *Run* traces the file instead of executing bricks. A relative `meta.model.path` is resolved next to the graph file.

**Values.** `null` in a curve means unknown (an estimator without a loss); `"nan"` or `"inf"` means the trainer diverged.

**Multiple edges between two nodes** are allowed, typically with different slots: `load_iris` feeding `train_test_split` with `[0]` (features) and `[1]` (labels).
