"""Run summon range unlock pure-logic regression on a host, not firmware."""
from pathlib import Path
import os, subprocess, tempfile
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="t2can-sru-host-") as tmp:
    binary=Path(tmp)/"sru-test"
    subprocess.run([os.environ.get("CXX","g++"),"-std=c++17","-Wall","-Wextra","-Werror",
                    "-Wno-unused-function","-fsanitize=address,undefined",
                    "-I",str(root),str(root/"tests/test_summon_range_unlock_pure.cpp"),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
    runtime=Path(tmp)/"sru-runtime-test"
    subprocess.run([os.environ.get("CXX","g++"),"-std=c++17","-Wall","-Wextra","-Werror",
                    "-Wno-unused-function","-fsanitize=address,undefined",
                    "-I",str(root),str(root/"tests/test_summon_range_unlock_runtime.cpp"),"-o",str(runtime)],check=True)
    subprocess.run([str(runtime)],check=True)
print("PASS summon range unlock pure logic and runtime: layout, gating, distance, exemption, overlay, heartbeat, persistence")