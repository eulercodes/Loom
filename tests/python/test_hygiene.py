"""Guards against insecure patterns that static analysis (CodeQL) flags. Cheap, so they run everywhere."""
import ast, os, unittest

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
SKIP = {"build", ".git", "node_modules", "__pycache__", ".venv"}


def python_files():
    for base, dirs, files in os.walk(ROOT):
        dirs[:] = [d for d in dirs if d not in SKIP]
        for f in files:
            if f.endswith(".py"):
                yield os.path.join(base, f)


class Hygiene(unittest.TestCase):
    def test_no_tempfile_mktemp(self):
        """mktemp() returns a name, not a file: another process can claim it before it is opened (CWE-377)."""
        offenders = []
        for path in python_files():
            with open(path, encoding="utf-8") as f:
                tree = ast.parse(f.read(), path)
            for node in ast.walk(tree):
                if isinstance(node, ast.Call):
                    name = node.func.attr if isinstance(node.func, ast.Attribute) else getattr(node.func, "id", "")
                    if name in ("mktemp", "tempnam", "tmpnam"):
                        offenders.append(f"{os.path.relpath(path, ROOT)}:{node.lineno}")
        self.assertEqual(offenders, [], "use tempfile.TemporaryDirectory / NamedTemporaryFile / mkstemp instead")

    def test_no_shell_true_with_formatted_commands(self):
        offenders = []
        for path in python_files():
            with open(path, encoding="utf-8") as f:
                tree = ast.parse(f.read(), path)
            for node in ast.walk(tree):
                if isinstance(node, ast.Call) and any(k.arg == "shell" and getattr(k.value, "value", False) is True for k in node.keywords):
                    offenders.append(f"{os.path.relpath(path, ROOT)}:{node.lineno}")
        self.assertEqual(offenders, [], "never run a command through a shell")


if __name__ == "__main__":
    unittest.main()
