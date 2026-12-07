"""Run the upstream automatic_shift pure-core regressions on a host, not firmware."""
from pathlib import Path
import os, subprocess, tempfile
root=Path(__file__).resolve().parents[1]
tests=["test_gear_shift_control.cpp","test_v12_live_decision.cpp","test_gear_hint_display.cpp"]
with tempfile.TemporaryDirectory(prefix="t2can-gearshift-host-") as tmp:
    for name in tests:
        binary=Path(tmp)/name.replace(".cpp","")
        subprocess.run([os.environ.get("CXX","g++"),"-std=c++17","-Wall","-Wextra","-Werror",
                        "-Wno-unused-function","-Wno-misleading-indentation","-fsanitize=address,undefined",
                        "-I",str(root),str(root/"automatic_shift/tests"/name),"-o",str(binary)],check=True)
        subprocess.run([str(binary)],check=True)
    runtime=Path(tmp)/"gear-shift-runtime"
    subprocess.run([os.environ.get("CXX","g++"),"-std=c++17","-Wall","-Wextra","-Werror",
                    "-Wno-unused-function","-Wno-misleading-indentation","-fsanitize=address,undefined",
                    "-I",str(root),str(root/"tests/test_gear_shift_runtime_host.cpp"),"-o",str(runtime)],check=True)
    subprocess.run([str(runtime)],check=True)
print("PASS upstream automatic_shift core and t2can runtime adaptation")