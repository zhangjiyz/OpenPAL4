"""Exercise both POST contracts in a private loopback store, never on a real service."""
import http.client
import json
from pathlib import Path
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/portable"))
from android_crash_receiver import LAUNCHER_ROUTE, ROUTE, Receiver, ReportStore, parse_report

ANDROID = dict(schema=1, packageName="org.pal4.port", reportId="a" * 32,
               observedVersionName="0.1.27", observedVersionCode=28,
               crashTimeMs=1, reason="java", apiLevel=33, deviceModel="test",
               abis=["arm64-v8a"], nativeTraceBase64="YWJj")
LAUNCHER = dict(schema=1, platform="switch", reportId="b" * 32, version="0.1.3",
                crashTimeMs=2, reason="native", description="合成报告\n测试")


class ReceiverTests(unittest.TestCase):
    def test_schema_isolation(self):
        for old, new in ((ANDROID, LAUNCHER_ROUTE), (LAUNCHER, ROUTE)):
            with self.assertRaises(ValueError):
                parse_report(json.dumps(old).encode(), new)
        for patch in [dict(platform="android"), dict(platform="macos-arm64"), dict(platform="apple"),
                      dict(schema=True), dict(version=""),
                      dict(reportId="../bad"), dict(crashTimeMs=-1), dict(reason="java"),
                      dict(description="x" * 16385), dict(runtimeLog="x" * 131073),
                      dict(packageName="org.pal4.port")]:
            with self.subTest(key=next(iter(patch))), self.assertRaises(ValueError):
                parse_report(json.dumps(LAUNCHER | patch).encode(), LAUNCHER_ROUTE)

    def test_http(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with Receiver(0, ReportStore(root)) as service:
                thread = threading.Thread(target=service.serve_forever, daemon=True)
                thread.start()
                try:
                    def send(path, obj, expected):
                        client = http.client.HTTPConnection(*service.server_address, timeout=4)
                        try:
                            client.request("POST", path, json.dumps(obj).encode(),
                                           {"Content-Type": "application/json"})
                            response = client.getresponse()
                            self.assertEqual(response.status, expected)
                            if expected == 200:
                                self.assertEqual(json.load(response), {"reportId": obj["reportId"]})
                        finally:
                            client.close()

                    send(ROUTE, ANDROID, 200)
                    send(ROUTE, LAUNCHER, 400)
                    send(LAUNCHER_ROUTE, ANDROID, 400)
                    send(LAUNCHER_ROUTE + "/extra", LAUNCHER, 404)
                    platforms = ["switch", "windows", "linux", "ios", "macos"]
                    for n, platform in enumerate(platforms):
                        obj = LAUNCHER | dict(platform=platform, reportId=str(n) * 32)
                        if platform in {"ios", "macos"}:
                            obj.update(version="0.1.27-28", reason="process", crashTimeMs=0,
                                       description="上次运行中断，原因未知。\nruntime.log: 合成样本")
                            send(ROUTE, obj, 400)
                        send(LAUNCHER_ROUTE, obj, 200)
                        send(LAUNCHER_ROUTE, obj, 200)
                        send(LAUNCHER_ROUTE, obj | dict(description="different"), 409)
                        saved = root / (obj["reportId"] + ".json")
                        self.assertEqual(json.loads(saved.read_bytes()), obj)
                        self.assertEqual(saved.stat().st_mode & 0o777, 0o600)
                    self.assertEqual(len(list(root.iterdir())), 1 + len(platforms))
                finally:
                    service.shutdown()
                    thread.join()


if __name__ == "__main__":
    unittest.main()
