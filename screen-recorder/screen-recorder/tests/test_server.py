import json
import tempfile
import unittest
from pathlib import Path
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from screen_recorder.server import CaptureServer


class CaptureServerTests(unittest.TestCase):
    def setUp(self):
        self.temp_dir = tempfile.TemporaryDirectory()
        self.output = Path(self.temp_dir.name) / "clip.webm"
        self.session = CaptureServer(self.output)
        self.session.start()

    def tearDown(self):
        self.session.close()
        self.temp_dir.cleanup()

    def request(self, path, data=None, method=None, headers=None):
        request = Request(
            f"http://{self.session.address[0]}:{self.session.address[1]}{path}",
            data=data,
            method=method,
            headers=headers or {},
        )
        return urlopen(request, timeout=3)

    def test_serves_browser_capture_page_and_stop_state(self):
        page = self.request(f"/capture/{self.session.token}").read().decode("utf-8")
        self.assertIn("getDisplayMedia", page)
        self.assertIn("Select area (optional)", page)

        self.session.request_stop()
        status = json.loads(self.request(
            f"/api/{self.session.token}/status"
        ).read().decode("utf-8"))
        self.assertTrue(status["stop_requested"])

    def test_requires_session_token(self):
        with self.assertRaises(HTTPError) as error:
            self.request("/capture/not-the-token")
        self.assertEqual(error.exception.code, 404)

    def test_rejects_malformed_state_payload(self):
        with self.assertRaises(HTTPError) as error:
            self.request(
                f"/api/{self.session.token}/state",
                data=b"[]",
                method="POST",
                headers={"Content-Type": "application/json"},
            )
        self.assertEqual(error.exception.code, 400)

    def test_rejects_non_string_state(self):
        with self.assertRaises(HTTPError) as error:
            self.request(
                f"/api/{self.session.token}/state",
                data=b'{"state":[],"detail":"invalid"}',
                method="POST",
                headers={"Content-Type": "application/json"},
            )
        self.assertEqual(error.exception.code, 400)

    def test_receives_and_finalizes_webm_chunks(self):
        self.request(
            f"/api/{self.session.token}/chunk",
            data=b"webm-test-data",
            method="POST",
            headers={"Content-Type": "application/octet-stream"},
        ).close()
        self.request(
            f"/api/{self.session.token}/state",
            data=b'{"state":"recording","detail":"Recording"}',
            method="POST",
            headers={"Content-Type": "application/json"},
        ).close()
        self.request(f"/api/{self.session.token}/finish", data=b"", method="POST").close()

        self.assertTrue(self.session.finished.is_set())
        self.assertEqual(self.session.state, "finished")
        self.assertEqual(self.output.read_bytes(), b"webm-test-data")
        self.assertFalse(self.session.part_path.exists())
        self.request(f"/api/{self.session.token}/finish", data=b"", method="POST").close()
        self.assertEqual(self.session.state, "finished")

    def test_finishing_without_chunks_is_cancelled(self):
        self.request(f"/api/{self.session.token}/finish", data=b"", method="POST").close()

        self.assertEqual(self.session.state, "cancelled")
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
