import os
import signal
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path.cwd()
SERVER_CMD = [sys.executable, "-m", "q_learning.server"]
SIM = Path.home() / "ns-3.47/build/scratch/resilientai-net/ns3.47-resilientai-net-default"
CHECKPOINT = ROOT / "q_learning/q_table_real_data_fine_delay.json"
LIVE_TABLE = ROOT / "q_learning/q_table_live_metrics.json"
OUT = ROOT / "outputs/rf_ablation_batch"
TABLES = OUT / "q_tables"

OUT.mkdir(parents=True, exist_ok=True)
TABLES.mkdir(parents=True, exist_ok=True)

if not CHECKPOINT.is_file() or not SIM.is_file():
    raise SystemExit("Missing Q-table checkpoint or ns-3 executable.")

with socket.socket() as sock:
    if sock.connect_ex(("127.0.0.1", 5000)) == 0:
        raise SystemExit("Port 5000 is already in use. Stop the existing server first.")

trials = [(seed, rf) for seed in (44, 45, 46) for rf in (1, 0)]

for seed, rf in trials:
    label = f"seed{seed}_rf{'on' if rf else 'off'}"
    server_log = OUT / f"{label}_server.log"
    sim_log = OUT / f"{label}_simulation.log"

    print(f"\n===== STARTING {label} =====", flush=True)
    shutil.copy2(CHECKPOINT, LIVE_TABLE)

    env = os.environ.copy()
    env["RESILIENTAI_RANDOM_SEED"] = str(seed)
    env["RESILIENTAI_USE_RF"] = str(rf)
    env["PYTHONUNBUFFERED"] = "1"

    with server_log.open("w") as sf:
        server = subprocess.Popen(
            SERVER_CMD, cwd=ROOT, env=env,
            stdout=sf, stderr=subprocess.STDOUT
        )

        try:
            ready = False
            deadline = time.time() + 30
            while time.time() < deadline:
                if server.poll() is not None:
                    raise RuntimeError(f"{label}: server exited during startup.")
                sf.flush()
                if "Listening on 127.0.0.1:5000" in server_log.read_text():
                    ready = True
                    break
                time.sleep(0.25)

            if not ready:
                raise RuntimeError(f"{label}: server did not become ready.")

            command = [
                str(SIM), "--routingMode=ai", f"--seed={seed}",
                "--runNumber=1", "--mainPackets=80", "--probePackets=0"
            ]
            with sim_log.open("w") as f:
                result = subprocess.run(
                    command, cwd=ROOT, env=env,
                    stdout=f, stderr=subprocess.STDOUT, timeout=180
                )

            if result.returncode != 0:
                raise RuntimeError(f"{label}: ns-3 exited with {result.returncode}.")

        finally:
            if server.poll() is None:
                server.send_signal(signal.SIGINT)
                try:
                    server.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    server.kill()
                    server.wait()
                    raise RuntimeError(f"{label}: server did not shut down gracefully.")

    server_text = server_log.read_text()
    sim_text = sim_log.read_text()

    if "Q-table saved. Server stopped." not in server_text:
        raise RuntimeError(f"{label}: Q-table save was not confirmed.")
    if "Simulation completed successfully!" not in sim_text:
        raise RuntimeError(f"{label}: successful simulation completion not confirmed.")
    if not LIVE_TABLE.is_file():
        raise RuntimeError(f"{label}: live Q-table is missing.")

    shutil.copy2(LIVE_TABLE, TABLES / f"{label}_q_table.json")
    print(f"COMPLETED {label}: simulation and Q-table save verified.", flush=True)

print("\nAll six matched trials completed successfully.")
print(f"Logs and Q-table snapshots: {OUT}")
