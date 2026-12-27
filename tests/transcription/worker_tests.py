"""Adapter tests with synthetic outputs. No dependencies, models or network."""
from pathlib import Path
import runpy
import unittest

worker = runpy.run_path(str(Path(__file__).resolve().parents[2] / 'assets' / 'transcription' / 'kong.py'))


class PianoWorkerTest(unittest.TestCase):
    def test_overlaps_and_trim(self):
        for samples in (1, 12345, 160000, 160001, 240000, 300001, 4800000):
            indices = []
            for start, first, last in worker["windows"](samples):
                indices.extend(range(start // 160 + first, start // 160 + last))
            self.assertEqual(indices, list(range((samples + 159) // 160)))

    def test_key_retrigger_pedal_and_padding(self):
        output = {name: [[0.] * 88 for _ in range(16)] for name in worker["KEYS"]}
        for i, row in enumerate(output["frame_output"]):
            if i >= 2:
                row[39] = .6
        for i in (2, 8):
            output["reg_onset_output"][i][39] = .8
            output["velocity_output"][i][39] = .5
        output["pedal_frame_output"] = [[.8]] * 16
        notes, pedal = worker["decode"](output, .157)
        self.assertEqual(notes, [[.02, .08, 60, 64, .8], [.08, .157, 60, 64, .8]])
        self.assertEqual(pedal, [[0, 127], [.157, 0]])

    def test_cross_window_note_keeps_one_onset_and_two_simultaneous_keys(self):
        output = {name: [[0.] * 88 for _ in range(1020)] for name in worker["KEYS"]}
        for key in (0, 87):
            output["reg_onset_output"][731][key] = .68
            output["reg_offset_output"][1002][key] = .69
            output["velocity_output"][731][key] = 1.
            for i in range(731, 1002):
                output["frame_output"][i][key] = .8
        output["pedal_frame_output"] = [[0.]] * 1020
        notes, pedal = worker["decode"](output, 10.2)
        self.assertEqual(notes, [[7.31, 10.02, 21, 127, .68], [7.31, 10.02, 108, 127, .68]])
        self.assertFalse(pedal)


if __name__ == "__main__":
    unittest.main()
