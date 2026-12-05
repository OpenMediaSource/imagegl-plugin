#!/usr/bin/env python3
"""
Splice the plugin's license configuration into a copy of the upstream licchk
header.

licchk is consumed as a git submodule, so third_party/licchk stays exactly as
upstream publishes it: its configuration block is the empty placeholder that
'licchk genkey' would rewrite. The plugin still needs its own license magic and
public key compiled in, and it keeps those in license/licchk_key.inc instead of
editing the submodule.

Usage:
    gen_licchk_header.py <upstream-licchk.h> <licchk_key.inc> <output-licchk.h>

The output header is written only when its content changes, so re-running at
configure time does not force a rebuild of the files that include it.
"""

import os
import re
import sys

START = '/*** configuration starts ***/'
END = '/*** configuration ends ***/'

# The public key is a 512 byte array; anything much shorter means the include
# was truncated and the resulting header would silently reject every license.
MIN_KEY_BYTES = 512


def read_text(path: str) -> str:
    with open(path, 'r', encoding='utf-8', newline='') as f:
        return f.read()


def fail(message: str) -> 'NoReturn':
    sys.stderr.write('gen_licchk_header: error: %s\n' % message)
    sys.exit(1)


def main(argv) -> int:
    if len(argv) != 4:
        fail('expected 3 arguments, got %d' % (len(argv) - 1))

    upstream_path, key_path, out_path = argv[1], argv[2], argv[3]

    if not os.path.isfile(upstream_path):
        fail('no upstream header at %s' % upstream_path)
    if not os.path.isfile(key_path):
        fail('no license key block at %s' % key_path)

    upstream = read_text(upstream_path)
    block = read_text(key_path).strip('\r\n')

    if START not in block or END not in block:
        fail('%s must contain both %r and %r' % (key_path, START, END))
    if 'define LICMAGIC' not in block:
        fail('%s must define LICMAGIC' % key_path)

    magic = re.search(r'#define\s+LICMAGIC\s+"(.*)"', block)
    if not magic or not magic.group(1):
        fail('%s defines an empty LICMAGIC' % key_path)

    key_bytes = re.findall(r'\b(\d{1,3})\b', block.split(START, 1)[1])
    if len(key_bytes) < MIN_KEY_BYTES:
        fail('%s holds %d key bytes, expected %d'
             % (key_path, len(key_bytes), MIN_KEY_BYTES))

    pattern = re.compile(re.escape(START) + r'.*?' + re.escape(END), re.S)
    matches = pattern.findall(upstream)
    if len(matches) != 1:
        fail('expected exactly one configuration block in %s, found %d'
             % (upstream_path, len(matches)))

    configured = pattern.sub(lambda _: block, upstream, count=1)

    # Guard against a splice that dropped the block instead of replacing it.
    if block not in configured:
        fail('splicing the configuration block into %s produced no change'
             % upstream_path)

    out_dir = os.path.dirname(os.path.abspath(out_path))
    os.makedirs(out_dir, exist_ok=True)

    previous = read_text(out_path) if os.path.isfile(out_path) else None
    if previous != configured:
        with open(out_path, 'w', encoding='utf-8', newline='') as f:
            f.write(configured)

    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
