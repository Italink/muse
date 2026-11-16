import importlib.util
import io
from pathlib import Path
import struct
import sys
import unittest

path = Path(__file__).resolve().parents[1] / "docs/research/experiments/legacy-htdemucs-worker.py"
spec = importlib.util.spec_from_file_location("stem_worker", path)
worker = importlib.util.module_from_spec(spec)
spec.loader.exec_module(worker)


class Fragmented(io.BytesIO):
    def read(self, count=-1):
        return super().read(min(count, 7))


def packet(stream, position, frames=256, rate=48000, channels=2):
    return worker.INPUT_HEADER.pack(b"SPCM", stream, position, rate, channels, frames) + bytes(frames * channels * 4)


def receive(data):
    previous = sys.stdin
    sys.stdin = type("Input", (), {"buffer": Fragmented(data)})()
    try:
        queue = worker.InputQueue()
        queue.receive()
        return queue
    finally:
        sys.stdin = previous


class ProtocolTests(unittest.TestCase):
    def test_fragmentation_and_capacity(self):
        queue = receive(b"".join(packet(1, index * 256) for index in range(100)))
        self.assertIsNone(queue.failure)
        self.assertLessEqual(queue.frames, 48000 * .12)
        self.assertEqual(queue.frames + queue.dropped, 25600)
        self.assertEqual(queue.packets[-1][1], 99 * 256)

    def test_configuration_discards_old_audio(self):
        command = worker.INPUT_HEADER.pack(b"SPCM", 0, 186, 0, 0, 0)
        queue = receive(packet(1, 0) + command + packet(1, 256))
        self.assertEqual(queue.version, 1)
        self.assertEqual(queue.latency, 186)
        self.assertEqual(queue.dropped, 256)
        self.assertEqual(queue.packets[0][1], 256)

    def test_source_change_purges_old_stream(self):
        queue = receive(packet(1, 0) + packet(2, 0, rate=44100))
        self.assertEqual(len(queue.packets), 1)
        self.assertEqual(queue.packets[0][0], 2)
        self.assertEqual(queue.dropped, 256)

    def test_invalid_header_and_control_are_rejected(self):
        self.assertIsNotNone(receive(worker.INPUT_HEADER.pack(b"FAIL", 1, 0, 48000, 2, 256)).failure)
        self.assertIsNotNone(receive(worker.INPUT_HEADER.pack(b"SPCM", 0, 42, 0, 0, 0)).failure)
        self.assertIsNotNone(receive(worker.INPUT_HEADER.pack(b"SPCM", 1, 0, 48000, 9, 256)).failure)

    def test_truncated_payload_stops_cleanly(self):
        queue = receive(packet(1, 0)[:-5])
        self.assertTrue(queue.done)
        self.assertEqual(queue.frames, 0)


if __name__ == "__main__":
    unittest.main()
