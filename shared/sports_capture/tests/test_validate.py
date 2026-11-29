import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
spec = importlib.util.spec_from_file_location('validate', Path(__file__).parents[1] / 'validate.py')
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)


class CaptureTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.record = {'ticksPerFrame': 2, 'simulationHz': 60, 'frames': []}
        for i in range(3):
            item = {'index': i}
            for field, data in [('image', b'png-fixture'), ('state', json.dumps({'tick': (i + 1)*2}).encode())]:
                name = f'{field}-{i}'
                (self.root / name).write_bytes(data)
                item[field] = name
                item[field+'Sha256'] = hashlib.sha256(data).hexdigest()
            self.record['frames'].append(item)
        self.save()

    def save(self):
        (self.root/'recording.json').write_text(json.dumps(self.record))

    def test_valid(self):
        self.assertEqual(m.validate(self.root)['playbackFps'], 30)
        self.assertEqual(m.validate(self.root)['visualAcceptance'], 'not assessed')

    def test_tampering(self):
        (self.root/'image-0').write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError, 'checksum'): m.validate(self.root)

    def test_tick_gap(self):
        data = b'{"tick":99}'
        (self.root/'state-1').write_bytes(data)
        self.record['frames'][1]['stateSha256'] = hashlib.sha256(data).hexdigest()
        self.save()
        with self.assertRaisesRegex(ValueError, 'discontinuity'): m.validate(self.root)

    def test_path_escape(self):
        self.record['frames'][0]['image'] = '../outside'
        self.save()
        with self.assertRaisesRegex(ValueError, 'escapes'): m.validate(self.root)

    def test_empty(self):
        self.record['frames'] = []
        self.save()
        with self.assertRaisesRegex(ValueError, 'empty'): m.validate(self.root)
