#!/usr/bin/env python3
"""Embed a binary asset as a C array: embed_asset.py INPUT OUTPUT SYMBOL."""
import sys

def main() -> int:
    if len(sys.argv) != 4:
        print('usage: embed_asset.py INPUT OUTPUT SYMBOL', file=sys.stderr)
        return 2
    src, dst, symbol = sys.argv[1], sys.argv[2], sys.argv[3]
    with open(src, 'rb') as f:
        data = f.read()
    body = ','.join('0x%02x' % b for b in data)
    with open(dst, 'w') as out:
        out.write('#include <stddef.h>\n')
        out.write(f'const unsigned char {symbol}[] = {{{body}}};\n')
        out.write(f'const size_t {symbol}_size = sizeof({symbol});\n')
    return 0

if __name__ == '__main__':
    sys.exit(main())