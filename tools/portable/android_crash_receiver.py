"""Private crash report ingestion. Keep Android and launcher schemas separate."""
import argparse
import base64
import binascii
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import socket
import tempfile
import threading
import time


ROUTE = "/openpal4/android/vk/crash-report"
LAUNCHER_ROUTE = "/openpal4/launcher/vk/crash-report"
LAUNCHER_FIELDS = {
    "schema": int, "platform": str, "version": str, "reportId": str,
    "crashTimeMs": int, "reason": str, "description": str,
}
BODY_LIMIT = 2 * 1024 * 1024
DISK_LIMIT = 256 * 1024 * 1024
FILE_LIMIT = 2000
ID_PATTERN = re.compile(r"[0-9a-f]{32}")
REQUIRED = {
    "schema": int, "packageName": str, "reportId": str,
    "observedVersionName": str, "observedVersionCode": int,
    "crashTimeMs": int, "reason": str, "apiLevel": int, "deviceModel": str, "abis": list,
}
OPTIONAL = {
    "crashVersionName": str, "crashVersionCode": int, "description": str,
    "statusCode": int, "runtimeLog": str, "sceneStatus": str,
    "nativeTraceBase64": str, "nativeTraceTruncated": bool,
}


def unique_object(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError("duplicate key")
    return result


def bounded_integer(token):
    if len(token) > 20:
        raise ValueError("integer outside signed 64-bit range")
    value = int(token)
    if not -(2**63) <= value < 2**63:
        raise ValueError("integer outside signed 64-bit range")
    return value


def reject_number(token):
    raise ValueError("only integers are supported")


def parse_report(raw, route=ROUTE):
    value = json.loads(raw.decode("utf-8"), object_pairs_hook=unique_object,
        parse_int=bounded_integer, parse_float=reject_number, parse_constant=reject_number)
    if route == LAUNCHER_ROUTE:
        allowed = LAUNCHER_FIELDS | {"runtimeLog": str}
        if (type(value) is not dict or not LAUNCHER_FIELDS.keys() <= value.keys() <= allowed.keys()
                or any(type(field) is not allowed[key] for key, field in value.items())
                or value["schema"] != 1 or value["platform"] not in {"windows", "linux", "switch", "ios", "macos"}
                or not ID_PATTERN.fullmatch(value["reportId"]) or value["crashTimeMs"] < 0
                or not 0 < len(value["version"]) <= 128 or not value["version"].isprintable()
                or value["reason"] not in {"native", "process"}
                or not 0 < len(value["description"]) <= 16384
                or len(value.get("runtimeLog", "")) > 131072):
            raise ValueError("invalid launcher report")
        return value["reportId"], json.dumps(value, ensure_ascii=False, sort_keys=True,
                                              separators=(",", ":")).encode("utf-8")
    if route != ROUTE:
        raise ValueError("unknown crash channel")
    if type(value) is not dict or not REQUIRED.keys() <= value.keys() <= (REQUIRED | OPTIONAL).keys():
        raise ValueError("invalid fields")
    if any(type(field) is not (REQUIRED | OPTIONAL)[key] for key, field in value.items()):
        raise ValueError("invalid field types")
    if (value["schema"] != 1 or value["packageName"] != "org.pal4.port" or
            not ID_PATTERN.fullmatch(value["reportId"]) or
            value["reason"] not in {"native", "java", "process"} or
            any(value[key] < 0 for key in ("observedVersionCode", "crashTimeMs", "apiLevel")) or
            value.get("crashVersionCode", 0) < 0):
        raise ValueError("invalid field values")
    if (len(value["abis"]) > 16 or
            any(type(abi) is not str or not 0 < len(abi) <= 64 for abi in value["abis"])):
        raise ValueError("invalid ABI list")
    for key in ("observedVersionName", "crashVersionName", "deviceModel"):
        if len(value.get(key, "")) > 256:
            raise ValueError("invalid metadata length")
    if "nativeTraceBase64" in value:
        base64.b64decode(value["nativeTraceBase64"], validate=True)
    contents = json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode("utf-8")
    return value["reportId"], contents


class ReportStore:
    def __init__(self, directory):
        self.directory = directory
        self.lock = threading.Lock()
        if not directory.is_dir() or directory.stat().st_mode & 0o077:
            raise RuntimeError("report directory must already exist and be private")
        for pending in directory.glob(".incoming-*"):
            pending.unlink()

    def save(self, report_id, contents):
        target = self.directory / (report_id + ".json")
        with self.lock:
            if target.exists():
                return 200 if target.read_bytes() == contents else 409
            sizes = [entry.stat().st_size for entry in self.directory.iterdir() if entry.is_file()]
            if len(sizes) >= FILE_LIMIT or sum(sizes) + len(contents) > DISK_LIMIT:
                return 507
            fd, name = tempfile.mkstemp(prefix=".incoming-", dir=self.directory)
            try:
                with os.fdopen(fd, "wb") as output:
                    output.write(contents)
                    output.flush()
                    os.fsync(output.fileno())
                os.replace(name, target)
                directory_fd = os.open(self.directory, os.O_RDONLY)
                try:
                    os.fsync(directory_fd)
                finally:
                    os.close(directory_fd)
            finally:
                Path(name).unlink(missing_ok=True)
            return 200


class Receiver(ThreadingHTTPServer):
    request_queue_size = 16
    daemon_threads = True

    def __init__(self, port, store):
        self.store = store
        self.slots = threading.BoundedSemaphore(8)
        super().__init__(("127.0.0.1", port), Handler)

    def process_request(self, request, address):
        if not self.slots.acquire(blocking=False):
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, address)
        except BaseException:
            self.slots.release()
            raise

    def process_request_thread(self, request, address):
        try:
            super().process_request_thread(request, address)
        finally:
            self.slots.release()

    def handle_error(self, request, address):
        print("crash receiver request I/O failed", flush=True)


class Handler(BaseHTTPRequestHandler):
    timeout = 10

    def log_message(self, format, *args):
        pass

    def respond(self, code, value):
        body = json.dumps(value, separators=(",", ":")).encode("ascii")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        self.respond(405, {"error": "POST required"})

    def do_POST(self):
        if self.path not in (ROUTE, LAUNCHER_ROUTE):
            return self.respond(404, {"error": "not found"})
        if (self.headers.get_content_type() != "application/json" or
                self.headers.get("Content-Encoding") or self.headers.get("Transfer-Encoding")):
            return self.respond(415, {"error": "unencoded JSON required"})
        lengths = self.headers.get_all("Content-Length", [])
        if len(lengths) != 1 or not re.fullmatch(r"[0-9]{1,12}", lengths[0]):
            return self.respond(411, {"error": "content length required"})
        remaining = int(lengths[0])
        if remaining > BODY_LIMIT:
            return self.respond(413, {"error": "report too large"})
        data = bytearray()
        deadline = time.monotonic() + self.timeout
        try:
            while remaining:
                time_left = deadline - time.monotonic()
                if time_left <= 0:
                    raise socket.timeout()
                self.connection.settimeout(time_left)
                block = self.rfile.read1(min(remaining, 65536))
                if not block:
                    raise ValueError("truncated body")
                data.extend(block)
                remaining -= len(block)
            report_id, contents = parse_report(data, self.path)
        except socket.timeout:
            return self.respond(408, {"error": "body read timed out"})
        except (ValueError, UnicodeError, binascii.Error, RecursionError):
            return self.respond(400, {"error": "invalid report"})
        try:
            code = self.server.store.save(report_id, contents)
        except OSError:
            print("crash receiver storage operation failed", flush=True)
            code = 503
        if code == 200:
            return self.respond(200, {"reportId": report_id})
        error = "report ID conflict" if code == 409 else "report storage unavailable"
        return self.respond(code, {"error": error})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default=41827, type=int)
    parser.add_argument("--directory", required=True, type=Path)
    args = parser.parse_args()
    with Receiver(args.port, ReportStore(args.directory)) as server:
        server.serve_forever()


if __name__ == "__main__":
    main()
