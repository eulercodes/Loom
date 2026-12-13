import json, os, sys, tempfile, unittest

sys.path.insert(0, os.path.dirname(__file__))
from helpers import PY, by_event, edge, graph, node, run_graph, run_script  # noqa: E402

sys.path.insert(0, PY)
try:
    import numpy as np
except ImportError:                       # pragma: no cover
    np = None

CODE = '''
import numpy as np

class Module:
    pass

# loom: category=Losses
def huber(pred, target, delta=1.0):
    """Huber loss."""
    d = pred - target
    return float(np.mean(np.where(abs(d) < delta, 0.5 * d * d, delta * (abs(d) - 0.5 * delta))))

def swish(x):
    return x / (1 + np.exp(-x))

class Scale:
    """Multiplies by k."""
    def __init__(self, k: float = 2.0):
        self.k = k
    def __call__(self, x):
        return x * self.k

def add_one(x):
    return x + 1

def make_data():
    return np.arange(12, dtype="float64").reshape(4, 3)

class Block(Module):
    def __init__(self, width, depth=2): ...
    def forward(self, x): ...

class Normalizer:
    def fit(self, X): ...
    def transform(self, X): ...

def _private(): ...
'''


def introspect(code):
    with tempfile.TemporaryDirectory() as d:
        src, out = os.path.join(d, "c.py"), os.path.join(d, "o.json")
        with open(src, "w") as f:
            f.write(code)
        run_script("introspect_code.py", src, "--out", out)
        with open(out) as f:
            return json.load(f)


class CustomCodeBricks(unittest.TestCase):
    def test_functions_and_classes_become_bricks_without_executing(self):
        d = introspect("raise SystemExit('must not run')\n" + CODE)       # parsing must never execute the code
        b = {x["name"]: x for x in d["bricks"]}
        self.assertNotIn("_private", b)
        self.assertEqual(b["huber"]["category"], "Losses")                # directive comment
        self.assertEqual([p["name"] for p in b["huber"]["params"]], ["pred", "target", "delta"])
        self.assertEqual(b["huber"]["params"][2]["default"], "1.0")
        self.assertTrue(b["huber"]["params"][0]["required"])
        self.assertEqual(b["swish"]["category"], "Activations")           # from the name
        self.assertEqual(b["Block"]["category"], "Layers")                # Module subclass
        self.assertIn("forward", b["Block"]["caps"])
        self.assertEqual(b["Normalizer"]["category"], "Transformers")
        self.assertEqual(b["Scale"]["kind"], "class")
        self.assertEqual(b["Scale"]["params"][0]["annotation"], "float")  # __init__ params for classes
        self.assertEqual(b["Scale"]["doc"], "Multiplies by k.")
        self.assertTrue(all(x["id"].startswith("loom_custom.") for x in d["bricks"]))

    def test_syntax_error_is_reported_with_a_line(self):
        d = introspect("def ok():\n    pass\n\ndef broken(:\n    pass\n")
        self.assertEqual(d["bricks"], [])
        self.assertEqual(d["errors"][0]["line"], 4)


class RunnerFeatures(unittest.TestCase):
    def test_custom_bricks_run_with_params_and_rich_stats(self):
        g = graph([node(1, "loom_custom.make_data"), node(2, "loom_custom.Scale", "class", {"k": "3"}),
                   node(3, "loom_custom.add_one")], [edge(1, 2), edge(2, 3)], CODE)
        ev, err, rc = run_graph(g)
        self.assertEqual(rc, 0, err)
        done = {e["id"]: e for e in by_event(ev, "done")}
        self.assertEqual(done[3]["summary"]["shape"], [4, 3])
        st = done[3]["summary"]["stats"]
        self.assertAlmostEqual(st["mean"], 3 * 5.5 + 1)                   # arange mean 5.5, *3, +1
        self.assertEqual(st["min"], 1.0)
        self.assertEqual(sum(st["hist"]), 12)
        self.assertEqual(st["nan"], 0)
        self.assertIn("preview", done[3]["summary"])
        self.assertEqual(by_event(ev, "finished")[0]["event"], "finished")

    def test_stats_report_nan_and_zero_fraction(self):
        from runner import summarize
        s = summarize(np.array([0.0, 0.0, 1.0, np.nan, np.inf]))["stats"]
        self.assertEqual((s["nan"], s["inf"]), (1, 1))
        self.assertAlmostEqual(s["zero_frac"], 2 / 3)

    def test_events_are_strict_json_even_when_training_diverges(self):
        import io
        import runner
        buf, real = io.StringIO(), sys.__stdout__
        sys.__stdout__ = buf
        try:
            runner.emit(event="progress", loss=float("nan"), val_loss=float("inf"), metric=0.5, nested=[1.0, float("-inf")])
        finally:
            sys.__stdout__ = real
        ev = json.loads(buf.getvalue())                                   # would raise on a bare NaN
        self.assertEqual((ev["loss"], ev["val_loss"], ev["nested"][1]), ("nan", "inf", "-inf"))

    def test_a_failing_brick_reports_only_your_code_in_the_traceback(self):
        code = "def boom(x=None):\n    raise ValueError('column age has 3 NaN values')\n"
        g = graph([node(1, "loom_custom.boom"), node(2, "loom_custom.boom")], [edge(1, 2)], code)
        ev, _, rc = run_graph(g)
        self.assertEqual(rc, 1)
        err = by_event(ev, "error")[0]
        self.assertEqual(err["id"], 1)
        self.assertIn("ValueError: column age has 3 NaN values", err["message"])
        self.assertIn("raise ValueError('column age has 3 NaN values')", err["trace"])   # your source line is shown
        self.assertIn("<loom custom code>", err["trace"])
        self.assertNotIn("run_node", err["trace"])                                         # Loom's own frames are not

    def test_custom_code_errors_are_reported(self):
        ev, _, rc = run_graph(graph([node(1, "loom_custom.x")], [], "def x(:\n"))
        self.assertEqual(rc, 1)
        self.assertIn("custom code", by_event(ev, "error")[0]["message"])

    def test_function_reference_node_passes_the_function_itself(self):
        # huber has no inputs and only an "obj" edge, so it is not called: Show receives the function.
        code = CODE + "\ndef take_fn(f):\n    return f.__name__\n"
        g = graph([node(1, "loom_custom.huber"), node(2, "loom_custom.take_fn")], [edge(1, 2, "obj")], code)
        ev, err, rc = run_graph(g)
        self.assertEqual(rc, 0, err)
        done = {e["id"]: e for e in by_event(ev, "done")}
        self.assertEqual(done[1]["summary"]["type"], "function")
        self.assertEqual(done[2]["summary"]["type"], "str")

    def test_model_builder_assembles_layers_and_animates_a_dry_run(self):
        g = graph([
            node(1, "loom.ModelInput", params={"shape": "(5, 3)"}),
            node(2, "loom_custom.Scale", "class", {"k": "2"}),
            node(3, "loom_custom.add_one"),
            node(4, "loom.Model"),
            node(5, "loom_custom.make_data"),
            node(6, "loom.Predict"),
        ], [edge(1, 2), edge(2, 3), edge(3, 4), edge(4, 6), edge(5, 6)], CODE)
        ev, err, rc = run_graph(g)
        self.assertEqual(rc, 0, err)
        plan = by_event(ev, "plan")[0]["order"]
        self.assertNotIn(2, plan)                                       # layers are owned by the model
        self.assertNotIn(3, plan)
        started = [e["id"] for e in ev if e["event"] == "start"]
        self.assertTrue(set([1, 2, 3, 4, 6]) <= set(started))
        self.assertLess(started.index(2), started.index(3))             # layer order is preserved
        done = {e["id"]: e for e in by_event(ev, "done")}
        self.assertEqual(done[2]["summary"]["shape"], [5, 3])           # dry-run shapes per layer
        self.assertEqual(done[4]["summary"]["type"], "LoomModel")
        self.assertAlmostEqual(done[6]["summary"]["stats"]["mean"], 2 * 5.5 + 1)   # model(X) via Predict
        flows = {(e["src"], e["dst"]) for e in by_event(ev, "flow")}
        self.assertTrue({(1, 2), (2, 3), (3, 4)} <= flows)

    def test_model_without_layers_is_a_clear_error(self):
        g = graph([node(1, "loom.ModelInput", params={"shape": "(2, 2)"}), node(2, "loom.Model")], [edge(1, 2)])
        ev, _, rc = run_graph(g)
        self.assertEqual(rc, 1)
        self.assertIn("Model", by_event(ev, "error")[0]["message"])

    def test_train_streams_progress_for_estimators_with_partial_fit(self):
        try:
            import sklearn  # noqa: F401
        except ImportError:
            self.skipTest("scikit-learn not installed")
        g = graph([
            node(1, "sklearn.datasets.load_iris", params={"return_X_y": "True"}),
            node(2, "sklearn.linear_model.SGDClassifier", "class", {"random_state": "0"}),
            node(3, "loom.Train", params={"epochs": "4"}),
        ], [edge(2, 3, "obj"), edge(1, 3, 0), edge(1, 3, 1)])
        ev, err, rc = run_graph(g)
        self.assertEqual(rc, 0, err)
        prog = by_event(ev, "progress")
        self.assertEqual([p["epoch"] for p in prog], [1, 2, 3, 4])
        self.assertTrue(all(p["id"] == 3 and p["epochs"] == 4 and 0 <= p["metric"] <= 1 for p in prog))
        done = {e["id"]: e for e in by_event(ev, "done")}
        self.assertEqual(done[2]["summary"]["type"], "SGDClassifier")   # reference node: built, not fitted
        self.assertEqual(done[3]["summary"]["type"], "SGDClassifier")


@unittest.skipUnless(os.environ.get("LOOM_SKIP_ONNX") != "1", "onnx tests disabled")
class OnnxInspector(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        try:
            import onnx  # noqa: F401
            import onnxruntime  # noqa: F401
        except ImportError:
            raise unittest.SkipTest("onnx / onnxruntime not installed")
        from onnx import TensorProto, helper, numpy_helper
        rng = np.random.default_rng(1)
        W = numpy_helper.from_array(rng.standard_normal((4, 3, 3, 3)).astype("float32"), "conv_w")
        B = numpy_helper.from_array(np.zeros(4, "float32"), "conv_b")
        G = numpy_helper.from_array(rng.standard_normal((4, 2)).astype("float32"), "fc_w")
        nodes = [
            helper.make_node("Conv", ["x", "conv_w", "conv_b"], ["c"], pads=[1, 1, 1, 1]),
            helper.make_node("Relu", ["c"], ["r"]),
            helper.make_node("GlobalAveragePool", ["r"], ["p"]),
            helper.make_node("Flatten", ["p"], ["f"]),
            helper.make_node("MatMul", ["f", "fc_w"], ["y"]),
        ]
        graph_ = helper.make_graph(nodes, "tiny", [helper.make_tensor_value_info("x", TensorProto.FLOAT, [1, 3, 8, 8])],
                                   [helper.make_tensor_value_info("y", TensorProto.FLOAT, [1, 2])], [W, B, G])
        model = helper.make_model(graph_, opset_imports=[helper.make_opsetid("", 13)])
        cls.dir = tempfile.mkdtemp()
        cls.path = os.path.join(cls.dir, "tiny.onnx")
        onnx.save(model, cls.path)

    def test_graph_has_ops_edges_weights_and_param_counts(self):
        out = os.path.join(self.dir, "g.json")
        run_script("inspect_model.py", "graph", self.path, "--out", out)
        with open(out) as f:
            g = json.load(f)
        ops = [n["brick"]["name"] for n in g["nodes"]]
        self.assertEqual(ops, ["Input", "Conv", "Relu", "GlobalAveragePool", "Flatten", "MatMul", "Output"])
        cats = {n["brick"]["name"]: n["category"] for n in g["nodes"]}
        self.assertEqual((cats["Conv"], cats["Relu"], cats["GlobalAveragePool"], cats["Flatten"]),
                         ("Layers", "Activations", "Pooling", "Tensor ops"))
        self.assertEqual(g["meta"]["model"]["params"], 4 * 3 * 3 * 3 + 4 + 8)
        conv = next(n for n in g["nodes"] if n["brick"]["name"] == "Conv")
        self.assertEqual(conv["info"]["params"], 112)
        self.assertEqual(conv["params"]["pads"], "[1, 1, 1, 1]")
        self.assertEqual(conv["info"]["weights"][0]["shape"], [4, 3, 3, 3])
        self.assertIn("std", conv["info"]["weights"][0])
        self.assertEqual(conv["info"]["outputs"][0]["shape"], [1, 4, 8, 8])     # from shape inference
        self.assertEqual(len(g["edges"]), 6)
        self.assertEqual(g["meta"]["model"]["inputs"][0]["shape"], [1, 3, 8, 8])

    def test_trace_streams_per_operator_time_shape_and_stats(self):
        ev, err, rc = run_script("inspect_model.py", "trace", self.path)[0], None, 0
        done = {e["id"]: e for e in by_event(ev, "done")}
        self.assertEqual(len(done), 7)
        self.assertEqual(done[2]["summary"]["shape"], [1, 4, 8, 8])            # Conv
        self.assertEqual(done[5]["summary"]["shape"], [1, 4])                  # Flatten
        self.assertEqual(done[6]["summary"]["shape"], [1, 2])                  # MatMul
        self.assertGreaterEqual(min(d["ms"] for d in done.values()), 0.0)
        self.assertGreater(done[2]["ms"], 0.0)                                 # real kernel timing from the profiler
        self.assertAlmostEqual(done[3]["summary"]["stats"]["min"], 0.0)       # ReLU output is non-negative
        self.assertGreater(done[3]["summary"]["stats"]["zero_frac"], 0.0)
        self.assertEqual(by_event(ev, "finished")[0]["event"], "finished")
        self.assertEqual({(e["src"], e["dst"]) for e in by_event(ev, "flow")},
                         {(1, 2), (2, 3), (3, 4), (4, 5), (5, 6), (6, 7)})

    def test_trace_honours_a_user_input_shape(self):
        ev = run_script("inspect_model.py", "trace", self.path, "--shape", "1,3,8,8")[0]
        self.assertEqual({e["id"]: e for e in by_event(ev, "done")}[1]["summary"]["shape"], [1, 3, 8, 8])


if __name__ == "__main__":
    unittest.main()
