"""Build host checks and exercise the actual C++ receiver over loopback TCP."""
import json
import os
from pathlib import Path
import selectors
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def line_from(process, timeout=5):
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        if not selector.select(timeout):
            raise AssertionError('Timed out waiting for server output')
        return process.stdout.readline().decode().strip()


with tempfile.TemporaryDirectory(prefix='bluesense-tests-') as tmp:
    test_bin = str(Path(tmp) / 'telemetry_test')
    server_bin = str(Path(tmp) / 'server')
    subprocess.run([os.getenv('CC', 'cc'), '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-I', str(ROOT / 'firmware/src'),
                    str(ROOT / 'tests/telemetry_test.c'),
                    str(ROOT / 'firmware/src/telemetry.c'), '-o', test_bin], check=True)
    wire_record = subprocess.check_output([test_bin])
    expected = json.loads(wire_record)
    assert expected['temperature_c'] == 22.562
    assert expected['turbidity_sensor_mv'] == 3552
    print('PASS: sensor conversion, negative temperatures, error/null fields, buffer bounds')
    subprocess.run([os.getenv('CXX', 'c++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    str(ROOT / 'server/server.cpp'), '-o', server_bin], check=True)
    with socket.socket() as reserve:
        reserve.bind(('127.0.0.1', 0))
        port = reserve.getsockname()[1]
    with tempfile.TemporaryFile() as errors:
        server = subprocess.Popen([server_bin, str(port)], stdout=subprocess.PIPE,
                                  stderr=errors, bufsize=0)
        try:
            assert 'Server listening' in line_from(server)
            # Send a record in deliberately separated writes to expose single-recv bugs.
            with socket.create_connection(('127.0.0.1', port), timeout=2) as client:
                for start in range(0, len(wire_record), 11):
                    client.sendall(wire_record[start:start+11])
                    time.sleep(0.005)
                received = line_from(server)
                assert received.startswith('Received: '), received
                assert json.loads(received[len('Received: '):]) == expected
            # Reject a truncated record, then serve the next connection normally.
            with socket.create_connection(('127.0.0.1', port), timeout=2) as client:
                client.sendall(b'{"sequence":')
            with socket.create_connection(('127.0.0.1', port), timeout=2) as client:
                client.sendall(wire_record)
                assert json.loads(line_from(server)[len('Received: '):]) == expected
            # Bound input memory and recover after an oversized record.
            with socket.create_connection(('127.0.0.1', port), timeout=2) as client:
                client.sendall(b'x' * 4097 + b'\n')
            with socket.create_connection(('127.0.0.1', port), timeout=2) as client:
                client.sendall(wire_record)
                assert json.loads(line_from(server)[len('Received: '):]) == expected
            errors.seek(0)
            diagnostics = errors.read().decode()
            assert 'Incomplete record' in diagnostics, diagnostics
            assert 'Record exceeds' in diagnostics, diagnostics
            print('PASS: fragmented TCP record, repeated connections, incomplete/oversized rejection')
        finally:
            server.terminate()
            server.wait(timeout=5)
    assert subprocess.run([server_bin, 'invalid'], capture_output=True).returncode != 0
    print('PASS: server rejects invalid port')
