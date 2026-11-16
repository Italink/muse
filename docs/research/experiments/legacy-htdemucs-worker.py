import argparse
from collections import deque
import json
import locale
import os
from pathlib import Path
import struct
import subprocess
import sys
import threading
import time

OUTPUT = sys.stdout.buffer
INPUT_HEADER = struct.Struct("<4sQQIII")
OUTPUT_HEADER = struct.Struct("<4sII")


def send(value, audio=b""):
    data = json.dumps(value, ensure_ascii=True, allow_nan=False).encode("utf-8")
    OUTPUT.write(OUTPUT_HEADER.pack(b"SOUT", len(data), len(audio)))
    OUTPUT.write(data)
    OUTPUT.write(audio)
    OUTPUT.flush()


def read_exact(count):
    result = bytearray()
    while len(result) < count:
        part = sys.stdin.buffer.read(count - len(result))
        if not part:
            return None
        result.extend(part)
    return bytes(result)


class InputQueue:
    def __init__(self):
        self.condition = threading.Condition()
        self.packets = deque()
        self.frames = 0
        self.dropped = 0
        self.version = 0
        self.latency = 93
        self.done = False
        self.failure = None

    def receive(self):
        try:
            while True:
                header = read_exact(INPUT_HEADER.size)
                if header is None:
                    break
                magic, stream, position, rate, channels, frames = INPUT_HEADER.unpack(header)
                if magic != b"SPCM":
                    raise ValueError("Invalid PCM protocol magic")
                if stream == 0 and frames == 0:
                    if position not in (23, 93, 186):
                        raise ValueError("Invalid latency configuration")
                    with self.condition:
                        self.latency = position
                        self.version += 1
                        self.dropped += self.frames
                        self.frames = 0
                        self.packets.clear()
                        self.condition.notify_all()
                    continue
                if not (8000 <= rate <= 192000 and 1 <= channels <= 8 and 0 < frames <= 4096):
                    raise ValueError("Invalid PCM format or packet size")
                data = read_exact(frames * channels * 4)
                if data is None:
                    break
                with self.condition:
                    if self.packets and self.packets[-1][0] != stream:
                        self.dropped += self.frames
                        self.frames = 0
                        self.packets.clear()
                    self.packets.append((stream, position, rate, channels, frames, data))
                    self.frames += frames
                    while self.frames > rate * .12 and len(self.packets) > 1:
                        removed = self.packets.popleft()
                        self.frames -= removed[4]
                        self.dropped += removed[4]
                    self.condition.notify_all()
        except Exception as error:
            self.failure = str(error)
        finally:
            with self.condition:
                self.done = True
                self.condition.notify_all()

    def take(self):
        with self.condition:
            self.condition.wait_for(lambda: self.done or self.packets, timeout=.2)
            if self.done:
                return None
            if not self.packets:
                return ()
            packet = self.packets.popleft()
            self.frames -= packet[4]
            return packet, self.version, self.latency, self.frames, self.dropped


def run():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--context", type=float, default=3.9)
    args = parser.parse_args()
    args.cache.mkdir(parents=True, exist_ok=True)
    os.environ["TORCH_HOME"] = str(args.cache / "torch-cache")
    os.environ["HF_HOME"] = str(args.cache / "hf-cache")
    os.environ["HF_HUB_OFFLINE"] = "1"
    os.environ["TORCHINDUCTOR_CACHE_DIR"] = str(args.cache / "inductor-cache")
    send(dict(kind="state", state="loading", message="Loading HT-Demucs"))
    import numpy as np
    import soxr
    import torch
    from demucs import pretrained

    if sys.platform == "win32":
        from torch._inductor import cpp_builder
        compiler_text = subprocess.check_output(["cl", "/help"], stderr=subprocess.STDOUT)
        try:
            compiler_text.decode("utf-8")
            compiler_encoding = "utf-8"
        except UnicodeDecodeError:
            compiler_encoding = locale.getencoding()
        cpp_builder.SUBPROCESS_DECODE_ARGS = (compiler_encoding, "replace")

    if not torch.cuda.is_available():
        raise RuntimeError("A CUDA GPU and CUDA-enabled PyTorch are required")
    torch.set_num_threads(8)
    torch.set_float32_matmul_precision("high")
    bag = pretrained.get_model("htdemucs")
    raw = bag._modules["models"][0]
    raw.register_buffer("hann_window", torch.hann_window(raw.nfft))
    raw.segment = args.context
    raw.eval().to("cuda")
    segment, hop, window, target = raw.valid_length(0), raw.hop_length, raw.nfft, 44100
    send(dict(kind="state", state="warming", message="Compiling and warming the GPU"))
    model = torch.compile(raw, dynamic=False)
    with torch.inference_mode():
        history = torch.zeros(2, segment, device="cuda")
        for _ in range(30):
            model(history.unsqueeze(0))
        torch.cuda.synchronize()
    incoming = InputQueue()
    thread = threading.Thread(target=incoming.receive, daemon=True)
    thread.start()
    send(dict(kind="ready", gpu=torch.cuda.get_device_name(), context=args.context,
              hop=hop, sampleRate=target, sources=list(raw.sources)))
    active = None
    epoch = 0
    expected = None
    origin = 0
    emitted = 0
    resampler = None
    pending = np.empty((0, 2), dtype=np.float32)
    with torch.inference_mode():
        while True:
            request = incoming.take()
            if request is None:
                break
            if not request:
                continue
            packet, version, latency, queued, dropped = request
            stream, position, rate, channels, frames, data = packet
            if channels > 2:
                if active != (stream, version):
                    send(dict(kind="inputError", message="Stem separation supports mono or stereo input"))
                    active = (stream, version)
                continue
            key = (stream, version, rate, channels)
            if key != active or position != expected:
                epoch += 1
                active, origin, emitted = key, position, 0
                history.zero_()
                pending = np.empty((0, 2), dtype=np.float32)
                resampler = soxr.ResampleStream(rate, target, 2, dtype="float32", quality="MQ") if rate != target else None
            expected = position + frames
            samples = np.frombuffer(data, dtype="<f4").reshape(frames, channels)
            samples = np.nan_to_num(samples, nan=0, posinf=0, neginf=0)
            if channels == 1:
                samples = np.repeat(samples, 2, axis=1)
            if resampler:
                samples = resampler.resample_chunk(samples)
            pending = np.concatenate((pending, samples))
            readout = segment - window - {23: -3, 93: 0, 186: 4}[latency] * hop
            delay = segment - readout
            while len(pending) >= hop:
                if incoming.done:
                    break
                chunk, pending = pending[:hop], pending[hop:]
                history = torch.cat((history[:, hop:], torch.from_numpy(chunk.T.copy()).to("cuda")), dim=1)
                torch.cuda.synchronize()
                start = time.perf_counter()
                separated = model(history.unsqueeze(0))[0]
                torch.cuda.synchronize()
                inference = (time.perf_counter() - start) * 1000
                emitted += hop
                output_start = emitted - delay
                if output_start < 0:
                    continue
                stems = separated[..., readout:readout + hop]
                original = history[:, readout:readout + hop]
                result = torch.cat((stems, original.unsqueeze(0)), dim=0).cpu().numpy().astype("<f4", copy=False)
                if not np.isfinite(result).all():
                    raise RuntimeError("Non-finite model output")
                send(dict(kind="audio", streamId=str(stream), epoch=epoch, sourceTime=origin / rate + output_start / target,
                          frames=hop, sampleRate=target, inputSampleRate=rate, inferenceMs=inference,
                          queueMs=queued / rate * 1000, droppedFrames=dropped, latencyMs=delay / target * 1000,
                          resamplerDelayMs=float(resampler.delay() / target * 1000) if resampler else 0), result.tobytes())
    if incoming.failure:
        raise RuntimeError(incoming.failure)


if __name__ == "__main__":
    OUTPUT = os.fdopen(os.dup(sys.stdout.fileno()), "wb", buffering=0)
    os.dup2(sys.stderr.fileno(), sys.stdout.fileno())
    sys.stdout = sys.stderr
    try:
        run()
    except Exception as error:
        import traceback
        traceback.print_exc(file=sys.stderr)
        try:
            send(dict(kind="error", message=str(error)))
        except (BrokenPipeError, OSError):
            pass
        raise SystemExit(1)
