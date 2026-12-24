#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Flash MuseFM (Fase 1 BLE spike) on an FM-1 over USB-MIDI.

Wraps fm1-base/tools/fm1_install.py (needs mido + python-rtmidi):

  app/tools/flash.py                 build (open toolchain) if needed, then install app/build/musefm.fwsc
  app/tools/flash.py --build         force a firmware build first
  app/tools/flash.py --port FM-1     only the MIDI port whose name contains FM-1
  app/tools/flash.py --yes           do not ask for confirmation
  app/tools/flash.py --info          print the connected FM-1 identity and exit
  app/tools/flash.py --install-deps  pip install mido + python-rtmidi into this interpreter, then continue
  app/tools/flash.py --web           print how to use the browser Web Installer instead

The toolchain build uses fm1-base's open pi32v2 LLVM toolchain (fm1.toml toolchain = "open"), found at
FM1B_OPEN_TC, .toolchain/open/*/bin, or ~/.pi32v2-llvm/current/bin. Python for the build is
MuseFM/.venv-build (x86_64 Pillow with raqm, an Intel Mac or Rosetta) or MuseFM/.venv when it has raqm.
MIDI runs on a native arm64 interpreter with mido + python-rtmidi (MuseFM/.venv-arm64); this script
re-execs itself through it when needed.
"""
import argparse
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
APP = HERE.parents[1]                         # MuseFM/app
ROOT = APP.parent                             # MuseFM
BASE = ROOT / "firmware" / "fm1-base"
PKG = APP / "build" / "musefm.fwsc"


def _pil_ok(py):
    r = subprocess.run([str(py), "-c", "from PIL import features; raise SystemExit(0 if features.check('raqm') else 1)"],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return r.returncode == 0


def python_for_build():
    for name in (".venv-build", ".venv"):
        venv = ROOT / name / "bin" / "python"
        if venv.exists() and _pil_ok(venv):
            return str(venv)
    return sys.executable


def _midi_ok(py, force_arm64=False):
    cmd = [str(py), "-c", "import mido, rtmidi"]
    if force_arm64 and sys.platform == "darwin":
        cmd = ["/usr/bin/arch", "-arm64", *cmd]
    r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return r.returncode == 0


def ensure_midi_python():
    """Use a native arm64 interpreter with python-rtmidi. A terminal running under Rosetta (x86_64) would
    otherwise load the x86_64 slice of the venv's universal Python and fail on the arm64 rtmidi wheel."""
    if _midi_ok(sys.executable):
        return
    for name in (".venv-arm64", ".venv", ".venv-build"):
        cand = ROOT / name / "bin" / "python"
        if not cand.exists():
            continue
        if _midi_ok(cand):
            if os.path.realpath(cand) != os.path.realpath(sys.executable):
                os.execv(str(cand), [str(cand), str(HERE), *sys.argv[1:]])
            return
        if sys.platform == "darwin" and _midi_ok(cand, force_arm64=True):
            os.execv("/usr/bin/arch", ["/usr/bin/arch", "-arm64", str(cand), str(HERE), *sys.argv[1:]])


def open_toolchain():
    env = os.environ.get("FM1B_OPEN_TC")
    if env and (Path(env) / "clang").exists():
        return env
    for d in sorted((BASE / ".toolchain" / "open").glob("*/bin")):
        if (d / "clang").exists() and (d / "ld.lld").exists():
            return str(d)
    d = Path.home() / ".pi32v2-llvm" / "current" / "bin"
    if (d / "clang").exists():
        return str(d)
    raise SystemExit("build: open pi32v2 toolchain not found (set FM1B_OPEN_TC to its bin/)")


def build():
    env = dict(os.environ)
    env["FM1B_OPEN_TC"] = open_toolchain()
    cmd = [python_for_build(), str(BASE / "tools" / "build.py"), str(APP)]
    print("building:", " ".join(cmd), file=sys.stderr)
    r = subprocess.run(cmd, cwd=BASE, env=env)
    if r.returncode:
        raise SystemExit(r.returncode)


def check_mido(install):
    try:
        import mido  # noqa: F401
        import rtmidi  # noqa: F401
        return True
    except Exception as e:
        if not install:
            print(f"error: cannot load mido/python-rtmidi from {sys.executable}: {e}", file=sys.stderr)
            return False
    print("installing mido + python-rtmidi into", sys.executable, file=sys.stderr)
    r = subprocess.run([sys.executable, "-m", "pip", "install", "mido==1.3.3", "python-rtmidi==1.5.8"])
    return r.returncode == 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", action="store_true", help="force a firmware build first")
    ap.add_argument("--package", metavar="FILE", help="another .fwsc (default: app/build/musefm.fwsc)")
    ap.add_argument("--port", metavar="NAME", help="only the USB-MIDI port whose name contains NAME")
    ap.add_argument("--yes", action="store_true", help="do not ask for confirmation")
    ap.add_argument("--classic", action="store_true", help="do not ask the loader for the fast install")
    ap.add_argument("--info", action="store_true", help="print the connected FM-1 identity and exit")
    ap.add_argument("--install-deps", action="store_true", help="pip install mido + python-rtmidi if missing")
    ap.add_argument("--web", action="store_true", help="print how to use the browser Web Installer instead")
    a = ap.parse_args()

    if a.web:
        print("Web Installer (Chrome or Edge, Web MIDI):")
        print("  1. Build a release:  tools/build.py app --release 0.1")
        print("     (plus the browser emulator: tools/build.py app --web, if the site is built whole)")
        print("  2. Build the installer page: tools/make_site.py app app/build/musefm-0.1.fwsc 0.1 ../site")
        print("  3. Serve ../site and open install/index.html, or open the published site's installer.")
        print("     For a direct USB flash from this terminal use this script without --web.")
        return 0

    ensure_midi_python()
    if a.build or (not a.info and not PKG.exists()):
        build()
    pkg = Path(a.package) if a.package else PKG
    if not a.info and not pkg.exists():
        raise SystemExit(f"missing package {pkg}: run with --build")

    if not check_mido(a.install_deps):
        print("error: needs mido and python-rtmidi; run:", file=sys.stderr)
        print(f"  {sys.executable} -m pip install mido==1.3.3 python-rtmidi==1.5.8", file=sys.stderr)
        print("  or run this script with --install-deps", file=sys.stderr)
        return 2

    cmd = [sys.executable, str(BASE / "tools" / "fm1_install.py")]
    if a.info:
        cmd.append("--info")
    else:
        cmd.append(str(pkg))
    if a.port:
        cmd += ["--port", a.port]
    if a.yes:
        cmd.append("--yes")
    if a.classic:
        cmd.append("--classic")
    return subprocess.run(cmd).returncode


if __name__ == "__main__":
    sys.exit(main())
