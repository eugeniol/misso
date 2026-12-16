#!/usr/bin/env python3
"""Live view of the MiniLab knobs, faders, keys and wave shape. Sends nothing to the board.

  python misso/knobs.py
  python misso/knobs.py --input "Minilab3 MIDI"
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import midi_bridge  # noqa: E402

if __name__ == "__main__":
    sys.argv.insert(1, "--view")
    midi_bridge.main()
