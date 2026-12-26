#!/usr/bin/env python3
"""U2E (second vector part, the city) data: the flight as a vector animation."""
import sys, os
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../tools'))
import vecanim, visu2c

out = sys.argv[1]
visu2c.convert('U2E', 'u2e', out, ncolors=31, color_base=1)     # for vadump
# 35 animation frames per second
if __name__ == '__main__':
    vecanim.build('U2E', 'u2e', out, 7, 10, 5, {2: 86000, 3: 150000}, come=(20, .7), go=(8, .45), wide=3.0)
