import importlib.util
from pathlib import Path
import socket
from types import ModuleType, SimpleNamespace
import unittest
from unittest.mock import patch


class AsrOfflineTests(unittest.TestCase):
    def test_offline_request_blocks_implicit_network_before_model_import(self):
        path = Path(__file__).resolve().parents[2] / 'tools' / 'asr_python_worker.py'
        spec = importlib.util.spec_from_file_location('asr_worker', path)
        worker = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(worker)
        original = (socket.create_connection, socket.socket.connect, socket.socket.connect_ex)
        try:
            self.assertIn('python', worker.run_request({'action': 'ping', 'offlineOnly': True}))
            with self.assertRaisesRegex(RuntimeError, 'Offline sample transcription'):
                socket.create_connection(('example.invalid', 443))
            with socket.socket() as client:
                with self.assertRaisesRegex(RuntimeError, 'Offline sample transcription'):
                    client.connect(('127.0.0.1', 9))
        finally:
            socket.create_connection, socket.socket.connect, socket.socket.connect_ex = original

    def test_qwen_auto_language_is_used_for_alignment(self):
        path = Path(__file__).resolve().parents[2] / 'tools' / 'asr_python_worker.py'
        spec = importlib.util.spec_from_file_location('asr_worker', path)
        worker = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(worker)

        class Model:
            def transcribe(self, audio, language):
                self.requestedLanguage = language
                return [SimpleNamespace(text='こんにちは', language=language or 'Japanese')]

        class Aligner:
            def align(self, audio, text, language):
                self.language = language
                return [SimpleNamespace(items=[SimpleNamespace(text=text, start_time=0, end_time=1)])]

        model = Model()
        aligner = Aligner()
        model.from_pretrained = lambda *args, **kwargs: model
        aligner.from_pretrained = lambda *args, **kwargs: aligner
        qwen_asr = ModuleType('qwen_asr')
        qwen_asr.__path__ = []
        qwen_asr.Qwen3ASRModel = model
        inference = ModuleType('qwen_asr.inference')
        inference.__path__ = []
        forced_aligner = ModuleType('qwen_asr.inference.qwen3_forced_aligner')
        forced_aligner.Qwen3ForcedAligner = aligner
        modules = {'qwen_asr': qwen_asr, 'qwen_asr.inference': inference,
                   'qwen_asr.inference.qwen3_forced_aligner': forced_aligner,
                   'torch': SimpleNamespace(float16='fp16', cuda=SimpleNamespace(
                       is_available=lambda: True, empty_cache=lambda: None))}
        request = {'provider': 'qwen3', 'modelDirectory': 'model',
                   'forcedAlignerDirectory': 'aligner', 'language': 'Auto',
                   'chunks': [{'path': 'reference.wav', 'startMs': 0, 'endMs': 1000}]}
        with patch.dict('sys.modules', modules):
            result = worker.run_request(request)
            self.assertIsNone(model.requestedLanguage)
            self.assertEqual(aligner.language, 'Japanese')
            self.assertEqual(result['segments'][0]['text'], 'こんにちは')
            worker.qwen('model', 'aligner', request['chunks'])
            self.assertEqual(model.requestedLanguage, 'Chinese')
            self.assertEqual(aligner.language, 'Chinese')


if __name__ == '__main__':
    unittest.main()
