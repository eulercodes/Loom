"""Training bricks against real PyTorch. Skipped when torch is not installed.

Runs in CI (.github/workflows/python-tests.yml) on the CPU wheel. Not run in the authoring sandbox.
"""
import os, sys, unittest

sys.path.insert(0, os.path.dirname(__file__))
from helpers import by_event, edge, graph, node, run_graph  # noqa: E402

try:
    import torch  # noqa: F401
except ImportError:
    torch = None

CODE = '''
import numpy as np
import torch
torch.manual_seed(0)

def make_xy():
    rng = np.random.default_rng(0)
    X = rng.standard_normal((256, 4)).astype("float32")
    y = (X @ np.array([1.5, -2.0, 0.5, 3.0], dtype="float32") + 0.1).astype("float32")
    return X, y

def make_cls():
    rng = np.random.default_rng(1)
    X = rng.standard_normal((300, 4)).astype("float32")
    return X, X[:, :3].argmax(1).astype("int64")

def weighted_mse(pred, target):
    return ((pred.reshape(target.shape) - target) ** 2).mean()
'''


def regression_graph(loss_params, custom_loss=False):
    nodes = [
        node(1, "loom.ModelInput", params={"shape": "(16, 4)"}),
        node(2, "torch.nn.Linear", "class", {"in_features": "4", "out_features": "16"}),
        node(3, "torch.nn.ReLU", "class"),
        node(4, "torch.nn.Linear", "class", {"in_features": "16", "out_features": "1"}),
        node(5, "loom.Model"),
        node(6, "loom_custom.make_xy"),
        node(7, "loom.Train", params=loss_params),
        node(8, "loom.Predict"),
    ]
    edges = [edge(1, 2), edge(2, 3), edge(3, 4), edge(4, 5), edge(5, 7), edge(6, 7, 0), edge(6, 7, 1),
             edge(7, 8), edge(6, 8, 0)]
    if custom_loss:
        nodes.append(node(9, "loom_custom.weighted_mse"))
        edges.append(edge(9, 7, "obj"))
    return graph(nodes, edges, CODE)


@unittest.skipIf(torch is None, "torch not installed")
class TorchTraining(unittest.TestCase):
    def test_architecture_is_built_from_layer_bricks_and_dry_run_reports_shapes(self):
        ev, err, rc = run_graph(regression_graph({"epochs": "1"}))
        self.assertEqual(rc, 0, err)
        done = {e["id"]: e for e in by_event(ev, "done")}
        self.assertEqual(done[2]["summary"]["shape"], [16, 16])
        self.assertEqual(done[4]["summary"]["shape"], [16, 1])
        self.assertEqual(done[5]["summary"]["params"], 4 * 16 + 16 + 16 * 1 + 1)      # 97
        self.assertEqual(done[5]["summary"]["type"], "LoomModel")

    def test_training_reduces_the_loss_and_streams_every_epoch(self):
        ev, err, rc = run_graph(regression_graph({"epochs": "40", "lr": "0.01", "batch_size": "64", "loss": "mse"}))
        self.assertEqual(rc, 0, err)
        prog = by_event(ev, "progress")
        self.assertEqual([p["epoch"] for p in prog], list(range(1, 41)))
        self.assertLess(prog[-1]["loss"], prog[0]["loss"] * 0.5)
        done = {e["id"]: e for e in by_event(ev, "done")}
        self.assertEqual(done[8]["summary"]["shape"], [256, 1])                       # Predict on the trained model

    def test_custom_loss_function_is_used_through_an_object_edge(self):
        ev, err, rc = run_graph(regression_graph({"epochs": "30", "lr": "0.01"}, custom_loss=True))
        self.assertEqual(rc, 0, err)
        prog = by_event(ev, "progress")
        self.assertLess(prog[-1]["loss"], prog[0]["loss"])
        self.assertEqual({e["id"]: e for e in by_event(ev, "done")}[9]["summary"]["type"], "function")

    def test_classification_reports_validation_loss_and_accuracy(self):
        g = graph([
            node(1, "loom.ModelInput", params={"shape": "(8, 4)"}),
            node(2, "torch.nn.Linear", "class", {"in_features": "4", "out_features": "3"}),
            node(3, "loom.Model"),
            node(4, "loom_custom.make_cls"),
            node(5, "loom.Train", params={"epochs": "60", "lr": "0.05", "loss": "cross_entropy", "val_split": "0.2"}),
        ], [edge(1, 2), edge(2, 3), edge(3, 5), edge(4, 5, 0), edge(4, 5, 1)], CODE)
        ev, err, rc = run_graph(g)
        self.assertEqual(rc, 0, err)
        last = by_event(ev, "progress")[-1]
        self.assertIsNotNone(last["val_loss"])
        self.assertGreater(last["metric"], 0.6)

    def test_a_cached_model_is_copied_so_a_rerun_trains_from_scratch(self):
        """Through the worker: the Model brick is cached, so Train must work on a copy of it. If it trained the cached
        model itself, the second run would start from the first run's weights and its first loss would be much lower."""
        from test_worker import Worker, cached
        w = Worker()
        try:
            # full batch (256 rows): every epoch sees the same data, so the first epochs are comparable between runs
            first = w.run(regression_graph({"epochs": "3", "lr": "0.01", "batch_size": "256"}), timeout=120)
            second = w.run(regression_graph({"epochs": "5", "lr": "0.01", "batch_size": "256"}), timeout=120)
            self.assertTrue(cached(second)[5], "the Model brick should come from the cache")
            self.assertFalse(cached(second)[7], "Train has new parameters, so it must run again")
            p1, p2 = by_event(first, "progress"), by_event(second, "progress")
            self.assertEqual(len(p2), 5)
            for a, b in zip(p1, p2[:3]):
                self.assertAlmostEqual(a["loss"], b["loss"], places=4)     # same start, so the same first epochs
        finally:
            w.close()

    def test_unknown_loss_is_a_clear_error(self):
        ev, _, rc = run_graph(regression_graph({"epochs": "1", "loss": "nope"}))
        self.assertEqual(rc, 1)
        self.assertIn("unknown loss", by_event(ev, "error")[0]["message"])


if __name__ == "__main__":
    unittest.main()
