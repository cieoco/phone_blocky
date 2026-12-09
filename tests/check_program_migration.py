"""Run the real NVS migration against a fault-injecting storage adapter."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
fixture = root / "tests/program_migration"
with tempfile.TemporaryDirectory() as directory:
    binary = Path(directory) / "check"
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-I", str(fixture), "-I", str(root / "src"),
                    str(fixture / "check.cpp"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
