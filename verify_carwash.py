"""Build the paired Windows checkouts and verify one GPU-backed service frame in each host."""
import argparse
import os
from pathlib import Path
import secrets
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--carwash", type=Path, required=True)
    parser.add_argument("--hfs", type=Path, required=True)
    parser.add_argument("--bash", type=Path, default=Path("C:/Program Files/Git/bin/bash.exe"))
    parser.add_argument("--no-hosts", action="store_true",
                        help="Run standalone GPU checks and skip package installation and host launches.")
    args = parser.parse_args()
    fragment = Path(__file__).resolve().parent
    carwash = args.carwash.resolve()
    hfs = args.hfs.resolve()
    build = carwash / "build" / ("fragment-" + hfs.name.replace(" ", "-"))
    package = build / "package"
    env = os.environ.copy()
    env["FRAGMENT_PYTHON"] = Path(sys.executable).as_posix()

    # Git Bash's python3 may be the Windows Store alias. Use the interpreter
    # that launched this script to run the harness's independent reference.
    check = 'function python3() { "$FRAGMENT_PYTHON" "$@"; }; export -f python3; exec bash verify/run_checks.sh "$1"'
    subprocess.run([args.bash, "-c", check, "m2", str(secrets.randbits(64))],
                   cwd=fragment, env=env, timeout=900, check=True)
    subprocess.run(["cmake", "-S", carwash, "-B", build, "-G", "Visual Studio 17 2022",
                    "-A", "x64", f"-DHoudini_DIR={hfs}/toolkit/cmake",
                    f"-DCARWASH_FRAGMENT_ROOT={fragment}",
                    "-DHDCARWASH_BUILD_PLATFORM_PROBES=ON"], check=True)
    subprocess.run(["cmake", "--build", build, "--config", "Release", "--target",
                    "hdCarWash", "carwashd", "carwash_fragment_export_test",
                    "carwash_fragment_import_test", "--parallel", "3"], check=True)
    env["VK_INSTANCE_LAYERS"] = "VK_LAYER_KHRONOS_validation"
    subprocess.run(["ctest", "--test-dir", build, "-C", "Release", "-R",
                    "^CarWash.Platform.FragmentCrossProcess$", "--no-tests=error", "-V"],
                   env=env, check=True)
    if args.no_hosts:
        return
    subprocess.run(["cmake", "--install", build, "--config", "Release", "--prefix", package],
                   check=True)
    for mode in ("husk", "solaris"):
        subprocess.run([sys.executable, carwash / "test/verify_service_frame.py", mode,
                        "--package", package, "--hfs", hfs, "--fragment-transport"],
                       check=True)


if __name__ == "__main__":
    main()
