#!/usr/bin/env python3
"""Encode or decode a copie_scr.sh, the script a CIC runs from a USB stick.

Usage:
  copiescr.py IN OUT        the same operation encodes and decodes

The CIC's /usr/bin/proc_scriptlauncher XORs the file with a fixed keystream
before handing it to ksh. The generator below is read from that program
(seed at 08040F80, step at 08040F40 in the build of 2008-01-11): it is no
authentication, only an encoding.
"""
import sys

################################################################################

SEED = 0x001BE3AC
MASK = 0xFFFFFFFF

################################################################################


def keystream(count):
    """The launcher seeds, throws one value away, then uses one per byte."""
    seed = SEED
    values = []

    for _ in range(count + 1):
        values.append(seed & 0xFF)
        rotated = ((seed >> 1) | (seed << 31)) & MASK
        summed = (rotated + ((rotated >> 16) & 0xFF)) & MASK
        seed = (summed - (((summed >> 8) & 0xFF) << 16)) & MASK

    return values[1:]


def transform(data):
    return bytes(value ^ key for value, key in zip(data, keystream(len(data))))


################################################################################


def main(argv):
    if len(argv) != 3 or argv[1] == argv[2]:
        raise SystemExit(__doc__)

    data = open(argv[1], 'rb').read()
    open(argv[2], 'wb').write(transform(data))
    print('%d bytes written to %s' % (len(data), argv[2]))


if __name__ == '__main__':
    main(sys.argv)
