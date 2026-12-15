#!/usr/bin/env python3
"""Loom worker: one long-lived Python process that runs graphs for the desktop app.

Keeping the interpreter alive means imports (numpy, scikit-learn, torch ...) are paid once, and results of
bricks that did not change are reused between runs (see runner.Cache). Commands arrive as one JSON object
per line on stdin; events leave as one JSON object per line on stdout (same events as runner.py).

    {"cmd": "run", "graph": {...}, "fresh": false}    run a graph ("fresh": ignore and clear the cache)
    {"cmd": "cancel"}                                  stop at the next safe point (between bricks / epochs)
    {"cmd": "warm", "modules": ["sklearn", ...]}       import modules ahead of time while idle
    {"cmd": "clear_cache"}  {"cmd": "cache_info"}  {"cmd": "ping"}  {"cmd": "shutdown"}

Environment: LOOM_CACHE_MB (default 1024) is the budget for cached results.
"""
import importlib, json, os, queue, sys, threading, time, traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import runner  # noqa: E402


def warm(modules):
    t0, ok = time.perf_counter(), 0
    for m in modules:
        try:
            importlib.import_module(m)
            ok += 1
        except BaseException:  # noqa: BLE001 - optional deps, SystemExit from odd packages, ...
            pass
    runner.emit(event="warmed", modules=ok, ms=round((time.perf_counter() - t0) * 1000.0, 1))


def main():
    try:
        sys.stdin.reconfigure(encoding="utf-8")
    except Exception:  # noqa: BLE001
        pass
    cache = runner.Cache(int(float(os.environ.get("LOOM_CACHE_MB", "1024")) * 1024 * 1024))
    commands = queue.Queue()

    def reader():                                      # a thread, so "cancel" is heard while a brick is running
        for line in sys.stdin:
            line = line.strip()
            if not line:
                continue
            try:
                cmd = json.loads(line)
            except ValueError:
                continue
            if cmd.get("cmd") == "cancel":
                runner.CANCEL.set()
            else:
                commands.put(cmd)
        commands.put({"cmd": "shutdown"})              # stdin closed: the app is gone

    threading.Thread(target=reader, daemon=True).start()
    runner.emit(event="ready", pid=os.getpid(), python=sys.version.split()[0])
    while True:
        cmd = commands.get()
        name = cmd.get("cmd")
        if name == "shutdown":
            return 0
        if name == "run":
            runner.CANCEL.clear()
            try:
                runner.execute(cmd["graph"], cache=cache, fresh=bool(cmd.get("fresh")))
            except BaseException as exc:  # noqa: BLE001 - the worker must survive a bad run
                runner.emit(event="error", id=None, message=f"{type(exc).__name__}: {exc}", trace=traceback.format_exc(limit=6))
        elif name == "warm":
            warm(cmd.get("modules", []))
        elif name == "clear_cache":
            cache.clear()
            runner.emit(event="cache", entries=0, bytes=0)
        elif name == "cache_info":
            runner.emit(event="cache", entries=len(cache.d), bytes=cache.bytes)
        elif name == "ping":
            runner.emit(event="pong")


if __name__ == "__main__":
    sys.exit(main())
