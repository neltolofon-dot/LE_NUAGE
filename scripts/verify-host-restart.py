#!/usr/bin/env python3
"""Private, disposable real-process persistence check; loopback only, no keys logged."""

import argparse
import hashlib
import hmac
import json
import os
from pathlib import Path
import re
import secrets
import select
import socket
import struct
import subprocess
import tempfile
import time


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":")).encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, required=True)
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    process = None
    with tempfile.TemporaryDirectory(prefix="nimbus-release-") as directory:
        state = Path(directory)
        secret = secrets.token_bytes(32)
        profile = {"keyId": "release-check", "actor": "", "secretHex": secret.hex()}

        def private(name, value):
            path = state / name
            with open(path, "x", opener=lambda p, f: os.open(p, f, 0o600)) as stream:
                stream.write(value)
            return str(path)

        env = dict(
            os.environ, QT_QPA_PLATFORM="offscreen", NIMBUS_STATE_DIR=str(state),
            NIMBUS_KEY_FILE=private("credentials.json", json.dumps(profile)),
            NIMBUS_AUDIT_KEY_FILE=private("audit.key", secrets.token_hex(32)),
            NIMBUS_VAULT_KEY_FILE=private("vault.key", secrets.token_hex(32)),
            NIMBUS_PORT="0", NIMBUS_DEMO="1",
        )
        # Do not inherit an unrelated caller's bootstrap request.
        env.pop("NIMBUS_BOOTSTRAP", None)

        def start():
            nonlocal process
            process = subprocess.Popen(
                [str(binary)], env=env, stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE, text=True,
            )
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                if not select.select([process.stderr], [], [], 1)[0]:
                    continue
                line = process.stderr.readline()
                if not line:
                    raise RuntimeError("host startup refused")
                match = re.search(r"Loopback API listening on (\d+)", line)
                if match:
                    return int(match.group(1))
            raise RuntimeError("host startup timeout")

        def stop(crash=False):
            nonlocal process
            if process is not None:
                if process.poll() is None:
                    process.kill() if crash else process.terminate()
                process.wait(timeout=10)
                process.stderr.close()
                process = None

        def call(port, method, path, params, key=0):
            envelope = dict(
                method=method, path=path, params=params,
                timestamp=int(time.time() * 1000), nonce=secrets.token_hex(32),
                keyId=profile["keyId"],
            )
            envelope["signatureHex"] = hmac.new(
                secret, canonical(envelope), hashlib.sha256,
            ).hexdigest()
            envelope["idempotencyKey"] = key
            payload = canonical(envelope)

            def exact(connection, count):
                result = bytearray()
                while len(result) < count:
                    chunk = connection.recv(count - len(result))
                    if not chunk:
                        raise RuntimeError("incomplete response")
                    result.extend(chunk)
                return result

            with socket.create_connection(("127.0.0.1", port), timeout=10) as connection:
                connection.sendall(struct.pack(">I", len(payload)) + payload)
                size = struct.unpack(">I", exact(connection, 4))[0]
                if size > 16 * 1024 * 1024:
                    raise RuntimeError("oversized response")
                return json.loads(exact(connection, size))

        def body(response, expected=200):
            if response["status"] != expected:
                raise RuntimeError(f"unexpected API status {response['status']}")
            return response["body"]

        try:
            setup = subprocess.run(
                [str(binary)], env=dict(env, NIMBUS_BOOTSTRAP="1"),
                capture_output=True, text=True, timeout=30, check=False,
            )
            if setup.returncode:
                raise RuntimeError("bootstrap refused")
            match = re.search(r": ([0-9a-f]{32})", setup.stderr)
            if not match:
                raise RuntimeError("bootstrap missing actor")
            profile["actor"] = match.group(1)
            (state / "credentials.json").write_text(json.dumps(profile))
            port = start()
            token = body(call(port, "POST", "/sessions", {}), 201)["sessionToken"]
            snapshot = body(call(port, "GET", "/snapshot", {"sessionToken": token}))
            ids = sorted(row["id"] for row in snapshot["resources"])
            if len(ids) != 3:
                raise RuntimeError("unexpected initial demo resources")
            advance = {"sessionToken": token, "idempotencyKey": 701, "milliseconds": 60000}
            first = body(call(port, "POST", "/simulation/advance", advance, 701))
            period = {"sessionToken": token, "from": 0, "to": 60000}
            invoice = body(call(port, "GET", "/billing/invoice", period))
            if invoice["total"] <= 0:
                raise RuntimeError("real metering did not produce a charge")
            if body(call(port, "GET", "/billing/recompute", period))["total"] != invoice["total"]:
                raise RuntimeError("independent recomputation differs")
            stop(crash=True)
            print("PASS: SIGKILL after acknowledged mutation and nonzero invoice")
            port = start()
            token = body(call(port, "POST", "/sessions", {}), 201)["sessionToken"]
            restored = body(call(port, "GET", "/snapshot", {"sessionToken": token}))
            if ids != sorted(row["id"] for row in restored["resources"]):
                raise RuntimeError("resources lost or duplicated after crash")
            if restored["at"] != 60000:
                raise RuntimeError("simulation clock not durable")
            advance["sessionToken"] = token
            if body(call(port, "POST", "/simulation/advance", advance, 701)) != first:
                raise RuntimeError("idempotent result not restored")
            restored = body(call(port, "GET", "/snapshot", {"sessionToken": token}))
            if restored["at"] != 60000:
                raise RuntimeError("retry repeated simulation effect")
            period["sessionToken"] = token
            if body(call(port, "GET", "/billing/invoice", period)) != invoice:
                raise RuntimeError("persisted billing differs after restart")
            print("PASS: real host restart, resource IDs, tick, billing and retry without duplicate effect")
        finally:
            stop()
    print("PASS: disposable profile removed; no credentials logged")


if __name__ == "__main__":
    main()
