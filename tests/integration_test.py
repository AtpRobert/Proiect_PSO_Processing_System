#!/usr/bin/env python3
"""Launch a server and agent, then test scheduling over loopback sockets."""

import json
import os
import signal
import socket
import subprocess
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

        unauthenticated_request = json.dumps({"action": "ListAgents"}).encode()
        with socket.create_connection(("127.0.0.1", PORT), 3) as sock:
            sock.sendall(unauthenticated_request + b"\n")
            assert b"Unauthorized" in sock.recv(4096)

        print(
            "PASS: registration, authentication, queue, priority, "
            "capability tags, execution, status, cancellation, input validation"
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


if __name__ == "__main__":
    main()
