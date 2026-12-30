"""rgOS demo run: boot the real signed image for RG_DEMO_SECS (default 8; `make demo-test`
runs 60) and check the UART log with check_demo.py (interleaving, preemption, queue
paths, canaries, attested measurement)."""
import os
import subprocess
import sys

from conftest import BUILD, ROOT


def test_rgos_demo(lab, host_measurement):
    secs = int(os.environ.get("RG_DEMO_SECS", "8"))
    b = lab.boot(BUILD / "image.flash", until=r"$^", timeout=secs)   # never matches: run it all
    log = lab.tmp / "demo.log"
    log.write_text(b.out)
    r = subprocess.run([sys.executable, str(ROOT / "tests" / "check_demo.py"), str(log),
                        str(secs), host_measurement], capture_output=True, text=True)
    print(r.stdout)
    assert r.returncode == 0, r.stdout
