#!/usr/bin/env python3
"""U2E (second vector part, the city) data: the flight as a vector animation."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import vecanim, visu2c

out = sys.argv[1]
visu2c.convert('U2E', 'u2e', out, ncolors=31, color_base=1)     # for vadump
# 25 pictures per second (35 animation frames), every third is a key frame
if __name__ == '__main__':
    vecanim.build('U2E', 'u2e', out, 0, 7, 5, 3, 4, 6, area=12, thin=0.45, near=7)
