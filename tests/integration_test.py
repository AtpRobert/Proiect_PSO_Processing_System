#!/usr/bin/env python3
"""Launch a server and agent, then test scheduling over loopback sockets."""

import json
import os
import signal
import socket
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BIN = ROOT / "build"
PORT = 50381
TOKEN = "local-test-secret"
ENV = {**os.environ, "PSO_TOKEN": TOKEN}


def rpc(action, **kwargs):
    """Send one authenticated request to the test server."""
    data = json.dumps({"action": action, "token": TOKEN, **kwargs}).encode()
    with socket.create_connection(("127.0.0.1", PORT), 3) as sock:
        sock.sendall(data + b"\n")
        line = b""
        while not line.endswith(b"\n"):
            chunk = sock.recv(65536)
            if not chunk:
                raise RuntimeError("server disconnected")
            line += chunk
    return json.loads(line)


def wait_for(predicate, seconds=12):
    """Wait until a predicate returns a truthy value or time out."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(0.15)
    raise AssertionError("Timeout waiting for condition")


def is_up():
    """Return whether the test server accepts loopback connections."""
    try:
        with socket.create_connection(("127.0.0.1", PORT), 0.5):
            return True
    except OSError:
        return False


def main():
    storage = tempfile.TemporaryDirectory()
    ENV["PSO_STATE_FILE"] = str(Path(storage.name) / "jobs.json")
    server = subprocess.Popen(
        [
            str(BIN / "pso_server"),
            "--bind",
            "127.0.0.1",
            "--port",
            str(PORT),
            "--timeout",
            "6",
        ],
        env=ENV,
        stdout=subprocess.DEVNULL,
    )
    agents = []

    try:
        wait_for(lambda: server.poll() is None and is_up())
        assert rpc("ListAgents")["status"] == "ok"
        assert (
            rpc("DispatchJob", type="shell", payload="rm -rf /")["status"]
            == "error"
        )
        assert (
            rpc("DispatchJob", type="sleep", payload="1", priority="101")[
                "status"
            ]
            == "error"
        )

        low_priority_job = int(
            rpc("DispatchJob", type="sum", payload="1,2,3", priority="1")[
                "job_id"
            ]
        )
        high_priority_job = int(
            rpc("DispatchJob", type="fibonacci", payload="10", priority="10")[
                "job_id"
            ]
        )
        unmatched_job = int(
            rpc(
                "DispatchJob",
                type="uppercase",
                payload="tagtest",
                tags=["never"],
            )["job_id"]
        )
        assert rpc("GetJobStatus", job_id=unmatched_job)["state"] == "queued"

        agent = subprocess.Popen(
            [
                str(BIN / "pso_agent"),
                "--host",
                "127.0.0.1",
                "--port",
                str(PORT),
                "--heartbeat",
                "1",
                "--name",
                "test-agent",
            ],
            env=ENV,
            stdout=subprocess.DEVNULL,
        )
        agents.append(agent)
        wait_for(lambda: len(rpc("ListAgents").get("agents", [])) == 1)

        def jobs_finished():
            states = [
                rpc("GetJobStatus", job_id=job_id)["state"]
                for job_id in (low_priority_job, high_priority_job)
            ]
            return all(state == "finished" for state in states)

        wait_for(jobs_finished)
        assert rpc("GetJobStatus", job_id=low_priority_job)["result"] == "6"
        assert rpc("GetJobStatus", job_id=high_priority_job)["result"] == "55"
        assert rpc("CancelJob", job_id=unmatched_job)["state"] == "cancelled"

        long_job = int(
            rpc("DispatchJob", type="sleep", payload="15")["job_id"]
        )
        wait_for(
            lambda: rpc("GetJobStatus", job_id=long_job)["state"] == "running"
        )
        assert rpc("CancelJob", job_id=long_job)["state"] == "cancelling"
        wait_for(
            lambda: rpc("GetJobStatus", job_id=long_job)["state"] == "cancelled"
        )
        assert rpc("GetJobStatus", job_id=99999)["status"] == "error"

        def status(job):
            return rpc("GetJobStatus", job_id=job)

        def submit(kind, payload, **options):
            return int(rpc("DispatchJob", type=kind, payload=payload, **options)["job_id"])

        for kind, payload, expected in [
            ("factorial", "5", "120"),
            ("prime", "97", "true"),
            ("lowercase", "AbC", "abc"),
            ("word_count", "a  b c", "3"),
            ("sort", "4,-1,4,2", "-1,2,4,4"),
        ]:
            job = submit(kind, payload)
            wait_for(lambda: status(job)["state"] == "finished")
            assert status(job)["result"] == expected

        bad = submit("factorial", "21")
        wait_for(lambda: status(bad)["state"] == "failed")
        assert int(status(bad)["attempt"]) == 3
        assert status(bad)["error"]

        pending = submit("sum", "1,2", tags=["missing"])
        active = submit("sleep", "4")
        wait_for(lambda: status(active)["state"] == "running")
        old = status(active)
        server.kill()
        server.wait(timeout=5)
        server = subprocess.Popen(server.args, env=ENV, stdout=subprocess.DEVNULL)
        wait_for(lambda: server.poll() is None and is_up())
        assert status(pending)["state"] == "queued"
        assert status(long_job)["state"] == "cancelled"
        assert status(high_priority_job)["result"] == "55"
        assert rpc("JobResult", agent_id=old["agent_id"], job_id=active,
                   attempt=old["attempt"], state="finished", result="stale")["status"] == "error"
        wait_for(lambda: status(active)["state"] == "finished", seconds=30)
        assert agent.poll() is None
        assert int(status(active)["attempt"]) == 2
        assert status(active)["result"] != "stale"

        interrupted = submit("sleep", "3")
        assert interrupted > active
        wait_for(lambda: status(interrupted)["state"] == "running")
        agent.kill()
        agent.wait(timeout=5)
        agents.append(subprocess.Popen(agent.args, env=ENV, stdout=subprocess.DEVNULL))
        wait_for(lambda: status(interrupted)["state"] == "finished", seconds=30)
        assert int(status(interrupted)["attempt"]) == 2

        unauthenticated_request = json.dumps({"action": "ListAgents"}).encode()
        with socket.create_connection(("127.0.0.1", PORT), 3) as sock:
            sock.sendall(unauthenticated_request + b"\n")
            assert b"Unauthorized" in sock.recv(4096)

        print(
            "PASS: registration, authentication, queue, priority, "
            "capability tags, execution, status, cancellation, input validation, restart, retry, failover"
        )
    finally:
        processes = agents + [server]
        for process in processes:
            if process.poll() is None:
                process.send_signal(signal.SIGTERM)
        for process in processes:
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        storage.cleanup()


if __name__ == "__main__":
    main()
