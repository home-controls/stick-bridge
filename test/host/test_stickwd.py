"""Host tests for the stick watchdog (main/stickwd_core.c).

Builds stickwd_harness.c with ASan + UBSan in WSL and runs its scenarios: a USB error gets the stick reopened, the
next steps (USB power cycle, restart) only when the last one didn't help and never twice in one burst of errors,
silence from a stick that answered before, no action on a stick that never answered or nobody writes to, the retry
wait after the last step.

Then a mutation check: each rule is broken on purpose in a copy of stickwd_core.c and the harness must fail, so the
scenarios really pin the rules down.

  python test_stickwd.py
"""

import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
MAIN = HERE.parent.parent / "main"
EXE = "/tmp/stickwd_harness"

# (what it breaks, text in stickwd_core.c, replacement)
MUTATIONS = [
    ("never-answered stick escalates", "return s->answered ? 3 : 1;", "return s->answered ? 3 : 3;"),
    ("answered stick never restarts", "return s->answered ? 3 : 1;", "return s->answered ? 2 : 1;"),
    ("no retry wait", "if (now_us - s->step_us < SW_RETRY_US) return SW_NONE;", ""),
    ("never starts over", "        s->step = 0;\n    }", "        return SW_NONE;\n    }"),
    ("silence from a never-answered stick counts", "bool silent = s->answered && s->waiting_since_us", "bool silent = s->waiting_since_us"),
    ("silence ignored", "if (!silent && !err) return SW_NONE;", "if ((silent && 0) || !err) return SW_NONE;"),
    ("silence too soon", "now_us - s->waiting_since_us >= SW_SILENT_US", "now_us - s->waiting_since_us >= SW_SILENT_US / 2"),
    ("no gap between steps", "(s->step == 0 || now_us - s->step_us >= SW_ERR_GAP_US)", "(1)"),
    ("first error waits", "(s->step == 0 || now_us - s->step_us >= SW_ERR_GAP_US)", "(now_us - s->step_us >= SW_ERR_GAP_US)"),
    ("step not counted", "    s->step++;\n    s->step_us", "    s->step_us"),
    ("pending error kept after a step", "    s->step_us = now_us;\n    s->err_pending = false;", "    s->step_us = now_us;"),
    ("silence clock kept after a step", "    s->err_pending = false;\n    s->waiting_since_us = 0;\n    return", "    s->err_pending = false;\n    return"),
    ("answer doesn't end the episode", "    s->waiting_since_us = 0;\n    s->step = 0;\n}", "    s->waiting_since_us = 0;\n}"),
    ("answer doesn't count", "    s->answered = true;\n", ""),
    ("later writes restart the silence clock", "if (s->waiting_since_us == 0) s->waiting_since_us = now_us;", "s->waiting_since_us = now_us;"),
    ("closing keeps the old port's errors", "void sw_closed(sw_t *s) {\n    s->err_pending = false;", "void sw_closed(sw_t *s) {"),
    (
        "wrong order",
        "s->step == 1 ? SW_REOPEN : s->step == 2 ? SW_POWER_CYCLE : SW_REBOOT",
        "s->step == 1 ? SW_POWER_CYCLE : s->step == 2 ? SW_REOPEN : SW_REBOOT",
    ),
]


def wsl_path(p: Path) -> str:
    if sys.platform != "win32":  # Linux (CI): run_all.py puts linux/wsl in front, paths stay as they are
        return p.resolve().as_posix()
    s = str(p.resolve()).replace("\\", "/")
    return f"/mnt/{s[0].lower()}{s[2:]}"


def wsl(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["wsl", "--", *args], capture_output=True, text=True, check=False)


def build(core: Path, exe: str, inc: Path) -> subprocess.CompletedProcess:
    return wsl(
        "gcc",
        "-std=c11",
        "-O1",
        "-g",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-fsanitize=address,undefined",
        "-fno-sanitize-recover=all",
        "-I",
        wsl_path(inc),
        wsl_path(HERE / "stickwd_harness.c"),
        wsl_path(core),
        "-o",
        exe,
    )


def main() -> int:
    r = build(MAIN / "stickwd_core.c", EXE, MAIN)
    if r.returncode:
        print(r.stdout, r.stderr)
        return 1
    r = wsl(EXE, "selftest")
    print(r.stdout.strip())
    if r.returncode:
        print(r.stderr)
        return r.returncode

    src = (MAIN / "stickwd_core.c").read_text(encoding="utf-8")
    survived = []
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        (tmp / "stickwd_core.h").write_text((MAIN / "stickwd_core.h").read_text(encoding="utf-8"), encoding="utf-8")
        for name, old, new in MUTATIONS:
            if old not in src:
                print(f"mutation '{name}': text not found in stickwd_core.c (update the test)")
                return 1
            (tmp / "stickwd_core.c").write_text(src.replace(old, new, 1), encoding="utf-8")
            exe = "/tmp/stickwd_harness_mut"
            b = build(tmp / "stickwd_core.c", exe, tmp)
            if b.returncode:  # a mutation that doesn't compile proves nothing
                print(f"mutation '{name}': does not compile\n{b.stderr}")
                return 1
            if wsl(exe, "selftest").returncode == 0:
                survived.append(name)
    if survived:
        print("mutations the scenarios did not catch: " + ", ".join(survived))
        return 1
    print(f"mutation check: all {len(MUTATIONS)} caught")
    return 0


if __name__ == "__main__":
    sys.exit(main())
