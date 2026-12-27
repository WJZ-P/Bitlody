"""Offline CPU worker for the pinned Kong piano export. No model discovery or downloads here."""
import hashlib
import json
import os
import sys

RATE = 16000
KEYS = ("reg_onset_output", "reg_offset_output", "frame_output", "velocity_output")
PEDAL = ("reg_pedal_onset_output", "reg_pedal_offset_output", "pedal_frame_output")


def windows(samples):
    # 50% overlap, keep the reliable centre of each window and never decode the right endpoint twice.
    last = max(0, (samples - 10 * RATE + 5 * RATE - 1) // (5 * RATE))
    for i in range(last + 1):
        start = i * 5 * RATE
        valid = (samples - start + 159) // 160
        yield start, 0 if i == 0 else 250, min(1000 if i == last else 750, valid)


def decode(outputs, seconds):
    onset, offset, frame, velocity = [outputs[key] for key in KEYS]
    notes, controls = [], []
    frames = len(frame)
    for key in range(88):
        held = None
        for t in range(frames + 1):
            new = (t < frames and onset[t][key] >= 0.3 and
                   (t == 0 or onset[t][key] > onset[t - 1][key]) and
                   (t + 1 == frames or onset[t][key] >= onset[t + 1][key]))
            if held is not None and (t == frames or new or
                                     (t - held >= 3 and (offset[t][key] > 0.5 or frame[t][key] < 0.1))):
                if t - held >= 2:
                    v = max(1, min(127, round(float(velocity[held][key]) * 128)))
                    notes.append([held / 100, min(seconds, t / 100), key + 21, v, float(onset[held][key])])
                held = None
            if new or (t == 0 and frame[0][key] > 0.5):
                held = t
    down = False
    for t, value in enumerate(outputs["pedal_frame_output"]):
        active = bool(value[0] >= (0.4 if down else 0.6))
        if active != down:
            controls.append([t / 100, 127 if active else 0])
            down = active
    if down:
        controls.append([seconds, 0])
    notes.sort()
    return notes, controls


def run(model_path, digest, audio_path):
    with open(model_path, "rb") as model_file:
        model = model_file.read(154214208)
    if len(model) != 154214207 or hashlib.sha256(model).hexdigest() != digest:
        return {"status": "digest_mismatch"}
    try:
        import numpy as np
        import onnxruntime as ort
    except (ImportError, OSError):
        return {"status": "runtime_missing"}
    if "CPUExecutionProvider" not in ort.get_available_providers():
        return {"status": "device_unavailable"}
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    options.inter_op_num_threads = 1
    # Load precisely the bytes that were checked. Do not resolve external tensors by path.
    session = ort.InferenceSession(model, sess_options=options, providers=["CPUExecutionProvider"])
    inputs = session.get_inputs()
    if len(inputs) != 1 or inputs[0].name != "waveform" or inputs[0].type != "tensor(float)":
        return {"status": "incompatible"}
    names = KEYS + PEDAL
    if {o.name for o in session.get_outputs()} != set(names):
        return {"status": "incompatible"}

    def infer(data):
        values = session.run(list(names), {"waveform": data})
        for name, value in zip(names, values):
            if (value.dtype != np.float32 or value.shape != (1, 1001, 88 if name in KEYS else 1)
                    or not np.isfinite(value).all()):
                raise ValueError("invalid tensor")
        return values

    batch = np.zeros((1, 10 * RATE), dtype=np.float32)
    reply = {"status": "ready", "runtime": ort.__version__, "provider": "CPUExecutionProvider"}
    if not audio_path:
        infer(batch)
        return reply
    audio = np.fromfile(audio_path, dtype="<f4")
    if not 0 < audio.size <= 301 * RATE or not np.isfinite(audio).all():
        return {"status": "invalid_audio"}
    parts = {name: [] for name in names}
    for start, left, right in windows(audio.size):
        batch.fill(0)
        segment = audio[start:start + 10 * RATE]
        batch[0, :segment.size] = segment
        for name, value in zip(names, infer(batch)):
            parts[name].append(value[0, left:right, :].copy())
    events, pedal = decode({name: np.concatenate(values) for name, values in parts.items()}, audio.size / RATE)
    if len(events) > 20000:
        return {"status": "too_many_events"}
    reply.update(events=events, pedal=pedal)
    return reply


def main():
    # The runtime receives no provider credentials or proxy configuration from the host.
    for key in list(os.environ):
        if key.upper() not in ("SYSTEMROOT", "WINDIR", "TEMP", "TMP", "TMPDIR", "PATH"):
            os.environ.pop(key, None)
    script, model_path, digest, output_path, *audio = sys.argv
    try:
        reply = run(model_path, digest, audio[0] if audio else None)
    except MemoryError:
        reply = {"status": "out_of_memory"}
    except Exception:
        reply = {"status": "incompatible"}
    with open(output_path, "x", encoding="utf-8") as f:
        json.dump(reply, f, allow_nan=False, separators=(",", ":"))


if __name__ == "__main__":
    main()
