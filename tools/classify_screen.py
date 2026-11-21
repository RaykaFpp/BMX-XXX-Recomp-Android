#!/usr/bin/env python3
"""Classify a screenshot of the running port's window into a walk state.

Usage: classify_screen.py <png>  ->  one word on stdout.

BMX XXX's screens have not been measured yet, so no probe is defined and every capture
answers "unknown". This file is the framework the probes go into: picture() cuts the game
picture out of a window capture, and the helpers it uses (region means, colour fractions)
are what a probe is built from. The sibling ports' classifiers are the shape to follow.

Adding a probe, in order:
  1. capture labelled frames: one window capture per screen, named after the screen, on the
     build and window mode the walk will run on;
  2. for each mid-screen region and each colour fact (blue/white/red/green/cyan fraction,
     mean level), record the measured range over every labelled frame of each screen, and
     pick a threshold that sits between the screens it separates - in a comment, with the
     file name of each measurement, because a probe without its evidence is a guess;
  3. add the test to classify() below, most specific first, and keep the fall-through
     explicit: a screen no probe matches must answer "unknown", never "intro", or a failed
     boot reads as success.

The input is a capture of the game WINDOW (tools/shot_game.sh uses spectacle -a).
"""
import sys

import numpy as np
from PIL import Image

# The aspects the host presents the picture at (sdk gpu/vulkan.cpp PresentSrcAspect):
# 16:9 on an output 3:2 or wider, else 4:3.
ASPECTS = (16 / 9, 4 / 3)

# Every state a probe may answer. A driven walk waits on these words, so they are the contract
# between this file and whatever drives the build (the sibling ports' shot_game.sh uses it).
STATES = ("unknown", "black", "intro", "title", "loading")


def picture(img):
    """The game picture inside the window capture (RGBA uint8), without its bars.

    The host fits the picture inside the window at its own aspect, centred, and clears the
    rest to black, so a capture is either the picture itself (a window of the picture's own
    shape) or the picture with black pillars or letterbox bars. The rect is found by
    geometry, not by trimming dark rows and columns: a title screen may be near-black at its
    own edges, and a content trim would cut it and move every probe. A candidate rect is
    taken when one of its two bars is black - the bars are the same size either side, and
    one may not be clean (the host's F1 stats panel draws into a pillar).
    """
    alpha = img[:, :, 3] == 255  # spectacle's PNG: drop the transparent shadow
    ys, xs = np.where(alpha.any(axis=1))[0], np.where(alpha.any(axis=0))[0]
    if len(ys):
        img = img[ys[0]:ys[-1] + 1, xs[0]:xs[-1] + 1]
    img = img[:, :, :3]
    h, w, _ = img.shape
    dark = img.max(axis=2) <= 8
    for aspect in ASPECTS:
        pw, ph = min(w, round(h * aspect)), min(h, round(w / aspect))
        if (pw, ph) == (w, h):
            continue
        x0, y0 = (w - pw) // 2, (h - ph) // 2
        if x0:
            bars = (dark[:, :x0], dark[:, x0 + pw:])
        else:
            bars = (dark[:y0], dark[y0 + ph:])
        if max(float(b.mean()) for b in bars) >= 0.99:
            return img[y0:y0 + ph, x0:x0 + pw]
    return img


def classify(pic):
    """One word from STATES for the picture `pic`, in fractions of its height and width."""
    ph, pw, _ = pic.shape
    pic = pic.astype(np.int16)  # 22 MB at 2560x1440; int64 would be 88 MB

    def reg(fx0, fy0, fx1, fy1):
        return pic[int(ph * fy0):int(ph * fy1), int(pw * fx0):int(pw * fx1)]

    def mean(r):
        return float(r.mean())

    def bluefrac(r):
        return float(((r[:, :, 2] > 140) & (r[:, :, 2] > r[:, :, 0] + 40)).mean())

    def whitefrac(r):
        return float((r.min(axis=2) > 180).mean())

    # A frame that is black everywhere means the host is presenting nothing yet - a dead
    # renderer, a boot before the first present, or a crashed guest. It is worth naming
    # before any title-shaped probe, because a probe that expects dark pixels on a title
    # screen would also match it.
    if mean(pic) < 2:
        return "black"

    # BMX XXX probes go here. Until they exist, say so instead of guessing:
    #   if <measured fact> > <threshold>: return "title"
    _ = (reg, bluefrac, whitefrac)  # the helpers every probe uses
    return "unknown"


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    img = np.asarray(Image.open(sys.argv[1]).convert("RGBA"))  # kept uint8 until cropped
    print(classify(picture(img)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
