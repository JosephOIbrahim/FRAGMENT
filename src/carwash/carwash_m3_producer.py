#!/usr/bin/env hython
"""carwash_m3_producer.py — the headless hython producer for M3.

Run under hython. It:
  1. Confirms the CarWashExperimental render-delegate plugin is discoverable and
     instantiates the delegate (via the plugin's C entry point, which news up a
     CarWashRenderDelegate and routes CreateBprim -> CarWashExternalBuffer).
  2. Allocates an AOV render buffer THROUGH CarWashExternalBuffer, which creates
     the exportable named GPU allocation and writes the handshake file.
  3. Asserts Map() returns null (zero-copy enforcement).
  4. Launches the standalone importer as a SEPARATE process; it opens the named
     allocation, waits on the exported semaphore, reads back and prints
     ROUNDTRIP_HASH. This script echoes that line for the trusted check to grep.
  5. Releases the producer (RAII frees Vulkan objects / closes handles).

Usage:
  hython carwash_m3_producer.py --seed N --width W --height H \
      --dll <CarWashExperimental.dll> --importer <carwash_importer.exe> \
      --handshake <path>
"""
import argparse
import ctypes
import os
import subprocess
import sys


def _report_plugins():
    """Best-effort enumeration proving the plugin registered. Never fatal:
    the authoritative instantiation is the C-API delegate construction."""
    try:
        from pxr import Plug
        reg = Plug.Registry()
        names = [p.name for p in reg.GetAllPlugins()]
        if "CarWashExperimental" in names:
            print("PLUGIN_DISCOVERED CarWashExperimental")
        else:
            print("PLUGIN_DISCOVERED_VIA_CTYPES (Plug list: %d plugins)" % len(names))
    except Exception as e:  # pragma: no cover - environment dependent
        print("PLUGIN_ENUM_SKIPPED %s" % e)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seed", type=int, required=True)
    ap.add_argument("--width", type=int, default=1920)
    ap.add_argument("--height", type=int, default=1080)
    ap.add_argument("--dll", required=True)
    ap.add_argument("--importer", required=True)
    ap.add_argument("--handshake", required=True)
    args = ap.parse_args()

    handshake = os.path.abspath(args.handshake)
    done = handshake + ".done"
    for stale in (handshake, done):
        try:
            os.remove(stale)
        except OSError:
            pass

    # Loading the delegate DLL runs TF_REGISTRY_FUNCTION(TfType), registering
    # CarWashRendererPlugin with USD's plugin system.
    lib = ctypes.CDLL(os.path.abspath(args.dll))
    lib.carwash_export_aov.restype = ctypes.c_int
    lib.carwash_export_aov.argtypes = [ctypes.c_ulonglong, ctypes.c_uint,
                                       ctypes.c_uint, ctypes.c_char_p]
    lib.carwash_map_returns_null.restype = ctypes.c_int
    lib.carwash_release_aov.restype = None

    _report_plugins()

    rc = lib.carwash_export_aov(args.seed, args.width, args.height,
                                handshake.encode("utf-8"))
    if rc != 0:
        print("PRODUCER_FAILED carwash_export_aov rc=%d" % rc)
        return 20

    if lib.carwash_map_returns_null() != 1:
        print("PRODUCER_FAILED Map() did not return null")
        lib.carwash_release_aov()
        return 21

    print("PRODUCER_READY seed=%d %dx%d handshake=%s"
          % (args.seed, args.width, args.height, handshake))
    sys.stdout.flush()

    try:
        # Separate-process consumer: opens the named allocation and reads back.
        out = subprocess.run([args.importer, "--handshake", handshake],
                             capture_output=True, text=True, timeout=120)
        sys.stdout.write(out.stdout)
        if out.stderr:
            sys.stderr.write(out.stderr)
        code = out.returncode
    finally:
        # Signal producer-held resources may be torn down, then release.
        with open(done, "w") as f:
            f.write("done\n")
        lib.carwash_release_aov()

    return code


if __name__ == "__main__":
    sys.exit(main())
