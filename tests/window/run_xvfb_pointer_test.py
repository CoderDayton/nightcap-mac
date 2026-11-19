# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later

import os
import subprocess
import sys


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: run_xvfb_pointer_test.py XVFB TEST [ARGS...]", file=sys.stderr)
        return 2
    xvfb, test, extra = sys.argv[1], sys.argv[2], sys.argv[3:]
    read_end, write_end = os.pipe()
    server = subprocess.Popen(
        [xvfb, "-displayfd", str(write_end), "-screen", "0", "3840x1080x24", "-nolisten", "tcp", "-noreset"],
        pass_fds=(write_end,),
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    os.close(write_end)
    try:
        with os.fdopen(read_end) as pipe:
            number = pipe.readline().strip()
        if not number:
            print("Xvfb did not report a display", file=sys.stderr)
            return 1
        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env.update(DISPLAY=":" + number, SDL_VIDEO_DRIVER="x11", NIGHTCAP_POINTER_TEST_XVFB="1")
        return subprocess.run([test, *extra], env=env, timeout=240).returncode
    finally:
        server.terminate()
        try:
            server.wait(timeout=10)
        except subprocess.TimeoutExpired:
            server.kill()
            server.wait()


if __name__ == "__main__":
    sys.exit(main())
