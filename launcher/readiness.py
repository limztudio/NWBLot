import socket
import time


READINESS_OPTION = "--readiness-token"
READINESS_NOTIFY_PORT_OPTION = "--readiness-notify-port"
MAX_HEADER_BYTES = 8192
MAX_NOTIFY_BYTES = 1024
POLL_SECONDS = 0.2


class ReadinessError(RuntimeError):
    pass


def _remaining(deadline, process):
    if process.poll() is not None:
        raise ReadinessError(f"logserver exited during readiness (exit {process.returncode})")
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise ReadinessError("logserver readiness timed out")
    return remaining


class ReadinessChannel:
    def __init__(self):
        self._socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._socket.bind(("127.0.0.1", 0))
        self._socket.listen(1)
        self.port = int(self._socket.getsockname()[1])

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.close()

    def close(self):
        self._socket.close()

    def wait(self, token, timeout_seconds, process):
        deadline = time.monotonic() + timeout_seconds
        while True:
            self._socket.settimeout(min(POLL_SECONDS, _remaining(deadline, process)))
            try:
                connection, _ = self._socket.accept()
                break
            except socket.timeout:
                continue
            except OSError as exc:
                raise ReadinessError(f"logserver readiness accept failed: {exc}") from exc

        with connection:
            received = b""
            while b"\n" not in received:
                connection.settimeout(min(POLL_SECONDS, _remaining(deadline, process)))
                try:
                    chunk = connection.recv(MAX_NOTIFY_BYTES)
                except socket.timeout:
                    continue
                except OSError as exc:
                    raise ReadinessError(f"logserver readiness notify read failed: {exc}") from exc
                if not chunk:
                    raise ReadinessError("logserver closed readiness channel before sending bound port")
                received += chunk
                if len(received) > MAX_NOTIFY_BYTES:
                    raise ReadinessError("logserver returned an oversized readiness notification")

        line = received.split(b"\n", 1)[0].decode("ascii", errors="strict")
        parts = line.split(" ", 1)
        if len(parts) != 2 or not parts[0].isdigit():
            raise ReadinessError("logserver sent malformed readiness notification")
        bound_port = int(parts[0])
        if bound_port < 1 or bound_port > 65535:
            raise ReadinessError(f"logserver reported invalid bound port {bound_port}")
        if parts[1] != token:
            raise ReadinessError("logserver readiness channel answered with a different readiness identity")

        remaining = max(0.0, deadline - time.monotonic())
        wait_for_logserver(bound_port, token, remaining, process)
        return bound_port


def _request_identity(port, expected, deadline, process):
    with socket.create_connection(("127.0.0.1", port), timeout=min(POLL_SECONDS, _remaining(deadline, process))) as connection:
        connection.settimeout(min(POLL_SECONDS, _remaining(deadline, process)))
        connection.sendall(b"GET /ready HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n")
        received = b""
        while b"\r\n\r\n" not in received:
            connection.settimeout(min(POLL_SECONDS, _remaining(deadline, process)))
            try:
                chunk = connection.recv(1024)
            except socket.timeout:
                continue
            if not chunk:
                raise ReadinessError(f"port {port} closed an incomplete readiness response")
            received += chunk
            if len(received) > MAX_HEADER_BYTES + len(expected):
                raise ReadinessError(f"port {port} returned an oversized readiness response")
        header, body = received.split(b"\r\n\r\n", 1)
        if len(header) > MAX_HEADER_BYTES:
            raise ReadinessError(f"port {port} returned oversized readiness headers")
        lines = header.split(b"\r\n")
        status = lines[0].split()
        lengths = [line.partition(b":")[2].strip() for line in lines[1:] if line.partition(b":")[0].strip().lower() == b"content-length"]
        if len(status) < 2 or status[1] != b"200" or lengths != [str(len(expected)).encode("ascii")]:
            raise ReadinessError(f"port {port} answered with a different readiness identity")
        while len(body) < len(expected):
            connection.settimeout(min(POLL_SECONDS, _remaining(deadline, process)))
            try:
                chunk = connection.recv(len(expected) - len(body))
            except socket.timeout:
                continue
            if not chunk:
                raise ReadinessError(f"port {port} closed an incomplete readiness response")
            body += chunk
        if body != expected:
            raise ReadinessError(f"port {port} answered with a different readiness identity")
        _remaining(deadline, process)


def wait_for_logserver(port, token, timeout_seconds, process):
    deadline = time.monotonic() + timeout_seconds
    expected = token.encode("ascii")
    _remaining(deadline, process)
    try:
        _request_identity(port, expected, deadline, process)
    except OSError as exc:
        raise ReadinessError(f"port {port} readiness check failed: {exc}") from exc
