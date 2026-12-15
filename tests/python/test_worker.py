"""The persistent worker: protocol, result cache, invalidation, cancellation and the mutable-model hazard."""
import json, os, queue, subprocess, sys, tempfile, threading, time, unittest

sys.path.insert(0, os.path.dirname(__file__))
from helpers import PY, by_event, edge, graph, node  # noqa: E402

sys.path.insert(0, PY)
try:
    import numpy  # noqa: F401
    HAVE_NUMPY = True
except ImportError:
    HAVE_NUMPY = False


class Worker:
    def __init__(self, env=None):
        e = dict(os.environ, PYTHONUNBUFFERED="1", PYTHONIOENCODING="utf-8", **(env or {}))
        self.p = subprocess.Popen([sys.executable, os.path.join(PY, "worker.py")], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, text=True, env=e)
        self.q = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()
        self.ready = self.wait("ready")

    def _read(self):
        for line in self.p.stdout:
            try:
                self.q.put(json.loads(line))
            except ValueError:
                pass
        self.q.put({"event": "eof"})

    def send(self, **cmd):
        self.p.stdin.write(json.dumps(cmd) + "\n")
        self.p.stdin.flush()

    def wait(self, *names, timeout=60):
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                ev = self.q.get(timeout=0.2)
            except queue.Empty:
                continue
            if ev["event"] in names or ev["event"] == "eof":
                return ev
        raise AssertionError(f"timed out waiting for {names}")

    def run(self, g, fresh=False, timeout=60):
        self.send(cmd="run", graph=g, fresh=fresh)
        events, deadline = [], time.time() + timeout
        while time.time() < deadline:
            try:
                ev = self.q.get(timeout=0.2)
            except queue.Empty:
                continue
            events.append(ev)
            if ev["event"] in ("finished", "error", "cancelled", "eof"):
                return events
        raise AssertionError("run timed out")

    def close(self):
        try:
            self.send(cmd="shutdown")
            self.p.wait(timeout=5)
        except Exception:  # noqa: BLE001
            self.p.kill()
        for pipe in (self.p.stdin, self.p.stdout):
            try:
                pipe.close()
            except Exception:  # noqa: BLE001
                pass


def cached(events):
    return {e["id"]: e.get("cached", False) for e in by_event(events, "done")}


class WorkerCase(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.counter = os.path.join(self.tmp, "ticks.txt")
        self.w = Worker()
        self.addCleanup(self.w.close)

    def ticks(self):
        if not os.path.exists(self.counter):
            return 0
        with open(self.counter) as f:
            return len(f.read())

    def code(self, extra=""):
        return f'''
COUNTER = {self.counter!r}
def tick(x=None, value=1):
    with open(COUNTER, "a") as f:
        f.write("x")
    return value

def add(a, b=0, k=0):
    return a + b + k

def slow(x=None, seconds=0.4):
    import time
    time.sleep(seconds)
    return 1
{extra}'''

    def basic(self, v2="10", k="0", n1_extra=None, code=None):
        n1 = node(1, "loom_custom.tick", params={"value": "1"})
        n1.update(n1_extra or {})
        return graph([n1, node(2, "loom_custom.tick", params={"value": v2}),
                      node(3, "loom_custom.add", params={"k": k})], [edge(1, 3), edge(2, 3)], code or self.code())

    def test_worker_announces_itself_and_answers_ping(self):
        self.assertIn("python", self.w.ready)
        self.w.send(cmd="ping")
        self.assertEqual(self.w.wait("pong")["event"], "pong")

    def test_unchanged_bricks_are_reused_on_the_second_run(self):
        ev1 = self.w.run(self.basic())
        self.assertEqual(self.ticks(), 2)
        self.assertEqual(cached(ev1), {1: False, 2: False, 3: False})
        self.assertEqual(by_event(ev1, "finished")[0]["cache"]["misses"], 3)
        ev2 = self.w.run(self.basic())
        self.assertEqual(self.ticks(), 2)                                   # nothing executed again
        self.assertEqual(cached(ev2), {1: True, 2: True, 3: True})
        fin = by_event(ev2, "finished")[0]["cache"]
        self.assertEqual((fin["hits"], fin["misses"]), (3, 0))
        self.assertGreaterEqual(fin["saved_ms"], 0)
        done3 = {e["id"]: e for e in by_event(ev2, "done")}[3]
        self.assertEqual(done3["summary"]["preview"], "11")                 # the same result, from the cache
        self.assertEqual(done3["ms"], 0.0)
        self.assertIn("orig_ms", done3)

    def test_changing_a_parameter_reruns_only_that_brick_and_what_depends_on_it(self):
        self.w.run(self.basic())
        ev = self.w.run(self.basic(v2="20"))
        self.assertEqual(cached(ev), {1: True, 2: False, 3: False})
        self.assertEqual(self.ticks(), 3)                                   # only brick 2 ticked again
        self.assertEqual({e["id"]: e for e in by_event(ev, "done")}[3]["summary"]["preview"], "21")

    def test_changing_only_the_last_brick_reuses_everything_upstream(self):
        self.w.run(self.basic())
        ev = self.w.run(self.basic(k="5"))
        self.assertEqual(cached(ev), {1: True, 2: True, 3: False})
        self.assertEqual(self.ticks(), 2)

    def test_fresh_run_ignores_and_clears_the_cache(self):
        self.w.run(self.basic())
        ev = self.w.run(self.basic(), fresh=True)
        self.assertEqual(cached(ev), {1: False, 2: False, 3: False})
        self.assertEqual(self.ticks(), 4)

    def test_always_rerun_bricks_and_their_downstream_skip_the_cache(self):
        self.w.run(self.basic(n1_extra={"cache": False}))
        ev = self.w.run(self.basic(n1_extra={"cache": False}))
        self.assertEqual(cached(ev), {1: False, 2: True, 3: False})         # 3 depends on the volatile brick 1
        self.assertEqual(self.ticks(), 3)

    def test_editing_the_custom_code_invalidates_custom_bricks(self):
        self.w.run(self.basic())
        ev = self.w.run(self.basic(code=self.code("# a comment is still a change\n")))
        self.assertEqual(cached(ev), {1: False, 2: False, 3: False})

    def test_editing_a_file_named_by_a_parameter_invalidates_the_brick_that_reads_it(self):
        data = os.path.join(self.tmp, "data.txt")
        with open(data, "w") as f:
            f.write("abc")
        code = "def size(path=''):\n    return len(open(path).read())\n"
        g = lambda: graph([node(1, "loom_custom.size", params={"path": repr(data)})], [], code)
        self.assertEqual({e["id"]: e for e in by_event(self.w.run(g()), "done")}[1]["summary"]["preview"], "3")
        self.assertEqual(cached(self.w.run(g())), {1: True})
        time.sleep(0.02)
        with open(data, "w") as f:
            f.write("abcdef")
        ev = self.w.run(g())
        self.assertEqual(cached(ev), {1: False})
        self.assertEqual({e["id"]: e for e in by_event(ev, "done")}[1]["summary"]["preview"], "6")

    def test_clear_cache_command(self):
        self.w.run(self.basic())
        self.w.send(cmd="clear_cache")
        self.assertEqual(self.w.wait("cache")["entries"], 0)
        self.assertEqual(cached(self.w.run(self.basic())), {1: False, 2: False, 3: False})

    def test_a_failing_brick_does_not_kill_the_worker_or_poison_the_cache(self):
        bad = graph([node(1, "loom_custom.tick"), node(2, "loom_custom.boom")], [edge(1, 2)],
                    self.code("def boom(x=None):\n    raise ValueError('nope')\n"))
        ev = self.w.run(bad)
        self.assertEqual(by_event(ev, "error")[0]["id"], 2)
        ev2 = self.w.run(self.basic())                                      # still alive and well
        self.assertEqual(by_event(ev2, "finished")[0]["event"], "finished")

    def test_stop_is_cooperative_and_keeps_what_was_computed(self):
        chain = lambda: graph([node(i, "loom_custom.slow", params={"seconds": "0.5"}) for i in range(1, 7)],
                              [edge(i, i + 1) for i in range(1, 6)], self.code())
        self.w.send(cmd="run", graph=chain())
        started = 0
        while started < 2:                                                  # let the first brick finish, the second begin
            started += self.w.wait("start")["event"] == "start"
        self.w.send(cmd="cancel")
        last = self.w.wait("cancelled", "finished", "error")
        self.assertEqual(last["event"], "cancelled")
        ev = self.w.run(chain())                                            # the worker is still alive
        done = cached(ev)
        self.assertTrue(done[1], "the brick that finished before Stop is reused")
        self.assertEqual(by_event(ev, "finished")[0]["event"], "finished")

    def test_warm_imports_modules_and_reports_back(self):
        self.w.send(cmd="warm", modules=["json", "collections", "no_such_module_xyz"])
        ev = self.w.wait("warmed")
        self.assertEqual(ev["modules"], 2)                                  # the unknown one is skipped silently

    def test_closing_stdin_ends_the_worker(self):
        self.w.p.stdin.close()
        self.assertEqual(self.w.p.wait(timeout=5), 0)

    @unittest.skipUnless(HAVE_NUMPY, "numpy not installed")
    def test_a_cached_model_replays_its_layers_as_cached(self):
        code = "def add_one(x):\n    return x + 1\n\nclass Scale:\n    def __init__(self, k=2.0):\n        self.k = k\n    def __call__(self, x):\n        return x * self.k\n"
        g = lambda k: graph([node(1, "loom.ModelInput", params={"shape": "(4, 3)"}),
                             node(2, "loom_custom.Scale", "class", {"k": k}), node(3, "loom_custom.add_one"), node(4, "loom.Model")],
                            [edge(1, 2), edge(2, 3), edge(3, 4)], code)
        first = self.w.run(g("2"))
        self.assertTrue({1, 2, 3, 4} <= {e["id"] for e in by_event(first, "done")})
        second = self.w.run(g("2"))
        self.assertEqual(cached(second), {1: True, 2: True, 3: True, 4: True})   # layers are reported again, as cached
        third = self.w.run(g("3"))
        self.assertEqual(cached(third), {1: False, 2: False, 3: False, 4: False})


@unittest.skipUnless(HAVE_NUMPY, "numpy not installed")
class ModelProtection(unittest.TestCase):
    def test_a_deep_copied_model_owns_its_layers(self):
        """Regression: layers were read from a closure, so a copy shared (and trained) the original's layers."""
        import copy
        import runner
        runner.load_custom("class Counter:\n    def __init__(self):\n        self.n = 0\n    def __call__(self, x):\n        self.n += 1\n        return x\n")
        nodes = {1: node(1, "loom.ModelInput", params={"shape": "(2, 2)"}), 2: node(2, "loom_custom.Counter", "class"), 3: node(3, "loom.Model")}
        edges = [edge(1, 2), edge(2, 3)]
        model, rec = runner.build_model(nodes[3], {1, 2}, nodes, edges, [1, 2, 3], {})
        original = model._plain[2][1]
        before = original.n
        clone = copy.deepcopy(model)
        clone(__import__("numpy").zeros((2, 2)))
        self.assertEqual(original.n, before)                                  # the original is untouched
        self.assertEqual(clone._plain[2][1].n, before + 1)
        self.assertTrue(rec)

    def test_training_never_continues_from_a_cached_model(self):
        try:
            import sklearn  # noqa: F401
        except ImportError:
            self.skipTest("scikit-learn not installed")
        w = Worker()
        try:
            g = lambda epochs: graph([
                node(1, "sklearn.datasets.load_iris", params={"return_X_y": "True"}),
                node(2, "sklearn.linear_model.SGDClassifier", "class", {"random_state": "0"}),
                node(3, "loom.Train", params={"epochs": str(epochs)}),
            ], [edge(2, 3, "obj"), edge(1, 3, 0), edge(1, 3, 1)])
            first = w.run(g(3))
            second = w.run(g(5))                                              # the untrained model is cached; Train re-runs
            self.assertEqual(cached(second), {1: True, 2: True, 3: False})
            p1, p2 = by_event(first, "progress"), by_event(second, "progress")
            self.assertEqual(len(p2), 5)
            self.assertEqual(p2[0]["metric"], p1[0]["metric"])                # epoch 1 again, from scratch, not epoch 4
            self.assertEqual([p["metric"] for p in p2[:3]], [p["metric"] for p in p1])
        finally:
            w.close()


class CacheUnit(unittest.TestCase):
    def test_lru_eviction_and_oversized_entries(self):
        import runner
        c = runner.Cache(1000)
        for k in "abc":
            self.assertTrue(c.put(k, {"bytes": 400, "value": k}))
        self.assertEqual(list(c.d), ["b", "c"])                               # "a" was least recently used
        c.get("b")
        c.put("d", {"bytes": 400, "value": "d"})
        self.assertEqual(list(c.d), ["b", "d"])                               # "c" went, because "b" was just used
        self.assertFalse(c.put("huge", {"bytes": 5000}))                      # never cached, nothing evicted for it
        self.assertEqual(list(c.d), ["b", "d"])
        self.assertEqual(c.bytes, 800)
        c.clear()
        self.assertEqual((len(c.d), c.bytes), (0, 0))

    def test_keys_change_with_params_upstream_and_code(self):
        import runner
        base = lambda v, code="": (graph([node(1, "loom_custom.a", params={"v": v}), node(2, "loom_custom.b")], [edge(1, 2)], code))
        keys = lambda g: runner.compute_keys(g, {n["id"]: n for n in g["nodes"]}, g["edges"], [1, 2])
        k1, k2, k3, k4 = keys(base("1")), keys(base("1")), keys(base("2")), keys(base("1", "x=1"))
        self.assertEqual(k1, k2)                                              # deterministic
        self.assertNotEqual(k1[1], k3[1])
        self.assertNotEqual(k1[2], k3[2])                                     # downstream keys change too
        self.assertNotEqual(k1[1], k4[1])                                     # custom code is part of custom bricks' keys


if __name__ == "__main__":
    unittest.main()
