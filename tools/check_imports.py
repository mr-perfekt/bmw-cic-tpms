#!/usr/bin/env python3
"""Check that every symbol a library imports is exported by one of the others.

Usage: check_imports.py PLUGIN.so LIBRARY...

Reads the dynamic symbol tables through the program headers, so it also works
for the car's libraries, which have no section headers. Lists the libraries the
plugin needs and exits with 1 if a symbol is found nowhere.
"""
import struct
import sys

PT_LOAD = 1
PT_DYNAMIC = 2
DT_NEEDED = 1
DT_HASH = 4
DT_STRTAB = 5
DT_SYMTAB = 6
STB_WEAK = 2

################################################################################


class Library:
    def __init__(self, path):
        self.data = open(path, 'rb').read()
        phoff, = struct.unpack_from('<I', self.data, 28)
        phentsize, phnum = struct.unpack_from('<HH', self.data, 42)
        self.loads = []
        dynamic = None

        for index in range(phnum):
            kind, offset, vaddr, _, filesz = struct.unpack_from('<5I', self.data, phoff + index * phentsize)

            if kind == PT_LOAD:
                self.loads.append((vaddr, offset, filesz))

            elif kind == PT_DYNAMIC:
                dynamic = (offset, filesz)

        self.tags = []

        for index in range(dynamic[1] // 8):
            tag, value = struct.unpack_from('<iI', self.data, dynamic[0] + index * 8)

            if tag == 0:
                break

            self.tags.append((tag, value))

        first = dict(reversed(self.tags))
        self.strtab = first[DT_STRTAB]
        self.needed = [self.string(value) for tag, value in self.tags if tag == DT_NEEDED]
        count, = struct.unpack_from('<I', self.data, self.offset(first[DT_HASH]) + 4)
        self.defined = set()
        self.undefined = {}

        for index in range(1, count):
            entry = self.offset(first[DT_SYMTAB]) + index * 16
            name, _value, _size, info, _other, section = struct.unpack_from('<IIIBBH', self.data, entry)
            name = self.string(name)

            if section:
                self.defined.add(name)

            else:
                self.undefined[name] = info >> 4 == STB_WEAK

    def offset(self, address):
        for vaddr, offset, filesz in self.loads:
            if vaddr <= address < vaddr + filesz:
                return address - vaddr + offset

        raise ValueError('address %08X outside the file' % address)

    def string(self, address):
        start = self.offset(self.strtab + address)
        return self.data[start:self.data.index(b'\0', start)].decode('latin-1')


################################################################################


def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__)

    plugin = Library(argv[1])
    exported = set()

    for path in argv[2:]:
        exported |= Library(path).defined

    missing = sorted(name for name, weak in plugin.undefined.items() if not weak and name not in exported)
    print('needs %s; imports %d symbols' % (' '.join(plugin.needed), len(plugin.undefined)))

    for name in missing:
        print('NOT FOUND: %s' % name)

    if missing:
        raise SystemExit(1)

    print('all imports found in the car\'s libraries')


if __name__ == '__main__':
    main(sys.argv)
