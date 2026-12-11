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
  "run": {                                        // optional, written when the pipeline was run before saving
    "3": { "ms": 1.57, "type": "ndarray", "shape": "(112, 4)", "bytes": 3584 }
  }
}
```

**Order matters.** The inputs of a node are its incoming edges in the order they appear in `edges`.

**Brick metadata.** If `brick` is missing, Loom still runs the pipeline from `target` and `kind`. The analyzer and viewer need `brick.caps` and `brick.category` to recognise preprocessing and metrics.

**Multiple edges between two nodes** are allowed, typically with different slots: `load_iris` feeding `train_test_split` with `[0]` (features) and `[1]` (labels).
