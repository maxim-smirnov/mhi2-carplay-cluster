#!/usr/bin/env python3
"""Prepare a separate iap2.cfg with RGI message IDs, preserving existing IDs."""
import argparse
from pathlib import Path
import re


def prepare(text):
    newline = '\r\n' if '\r\n' in text else '\n'
    lines = text.splitlines(keepends=True)
    section = None
    ident_seen = False
    keys = {}
    insert_at = len(lines)
    for index, line in enumerate(lines):
        header = re.match(r'^\s*\[([^\]]+)\]\s*(?:[#;].*)?$', line.strip())
        if header:
            if section == 'ident':
                insert_at = index
            section = header[1].strip().lower()
            if section == 'ident':
                if ident_seen:
                    raise ValueError('duplicate [ident] sections')
                ident_seen = True
            continue
        if section != 'ident' or line.lstrip().startswith(('#', ';')):
            continue
        key, separator, value = line.partition('=')
        key = key.strip().lower()
        if separator and key in ('recvmsgs', 'sendmsgs'):
            if key in keys:
                raise ValueError(f'duplicate [ident] {key}')
            keys[key] = (index, value.strip())

    additions = []
    for key, required in [('recvmsgs', (0x5201, 0x5202, 0x5204)),
                          ('sendmsgs', (0x5200, 0x5203))]:
        index, value = keys.get(key, (None, ''))
        # Only accept the documented comma-separated hex syntax. Ambiguous
        # values/comments must be reviewed rather than silently truncated.
        tokens = value.split(',') if value else []
        if any(not re.fullmatch(r'\s*0[xX][0-9a-fA-F]{1,4}\s*', t) for t in tokens):
            raise ValueError(f'invalid {key}: expected comma-separated hex IDs')
        ids = list(dict.fromkeys(int(t.strip(), 16) for t in tokens))
        ids.extend(n for n in required if n not in ids)
        if len(ids) > 64:
            raise ValueError(f'{key} exceeds 64 custom IDs (driver also adds built-in IDs)')
        replacement = key + '=' + ','.join(f'0x{n:04X}' for n in ids) + newline
        if index is None:
            additions.append(replacement)
        else:
            lines[index] = replacement
    if not ident_seen:
        if lines and not lines[-1].endswith(('\n', '\r')):
            lines[-1] += newline
        lines.extend([newline, '[ident]' + newline, *additions])
    else:
        if additions and insert_at and not lines[insert_at - 1].endswith(('\n', '\r')):
            lines[insert_at - 1] += newline
        lines[insert_at:insert_at] = additions
    return ''.join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    if args.source.resolve() == args.output.resolve():
        parser.error('output must be separate from the source config')
    try:
        result = prepare(args.source.read_bytes().decode('utf-8')).encode('utf-8')
        with args.output.open('xb') as stream:
            stream.write(result)
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
