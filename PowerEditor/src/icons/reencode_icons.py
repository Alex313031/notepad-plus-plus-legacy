#!/usr/bin/env python3
# Notepad++ Legacy: rewrites .ico files so that Windows XP can load them.
#
# An .ico file holds one image per size, and each image is stored in one of
# two ways: as a bitmap, which every Windows reads, or as a PNG, which only
# Windows Vista and later read. Windows XP fails to load an icon whose image
# of the wanted size is a PNG, and most of Notepad++'s icons have nothing
# but PNG images.
#
# This script turns the PNG images into 32 bit bitmaps with an alpha
# channel, in place. The pixels are unchanged; only how they are stored is.
#
#   python3 reencode_icons.py            every .ico under PowerEditor/src
#   python3 reencode_icons.py FILE...    these files, or directories of them
#   python3 reencode_icons.py --check    change nothing; exit 1 if anything
#                                        would be changed
#
# It can be run again at any time, for instance after icons were added or
# updated from upstream:
#
#   - An image that is already a bitmap is left exactly as it is.
#   - A file in which nothing needs changing is not written at all.
#   - Images of 256 pixels stay PNG, as Windows itself stores them: Windows XP
#     never asks for that size, and as a bitmap one is 256 KB. The exception
#     is an icon that would otherwise have no bitmap image at all, which
#     Windows XP could then not show at any size; there they are converted.
#
# Only the Python standard library is needed.

import argparse
import os
import struct
import sys
import zlib

PNG_SIGNATURE = b'\x89PNG\r\n\x1a\n'

# Images this wide or high are left as PNG where the icon has others.
LARGE = 256


class IconError(Exception):
    pass


# --- PNG ---------------------------------------------------------------------

def decode_png(data):
    """Returns (width, height, pixels): 8 bit RGBA, top row first."""
    if data[:8] != PNG_SIGNATURE:
        raise IconError('not a PNG image')
    width = height = depth = colour = interlace = None
    palette = None
    transparency = None
    compressed = []
    pos = 8
    while pos + 8 <= len(data):
        length, kind = struct.unpack_from('>I4s', data, pos)
        body = data[pos + 8:pos + 8 + length]
        if len(body) != length:
            raise IconError('PNG image is cut short')
        pos += 12 + length
        if kind == b'IHDR':
            width, height, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', body)
        elif kind == b'PLTE':
            palette = body
        elif kind == b'tRNS':
            transparency = body
        elif kind == b'IDAT':
            compressed.append(body)
        elif kind == b'IEND':
            break
    if width is None or not compressed:
        raise IconError('PNG image has no header or no data')
    if interlace:
        raise IconError('interlaced PNG images are not handled')
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(colour)
    if channels is None or depth not in (1, 2, 4, 8, 16):
        raise IconError('PNG colour type %s with bit depth %s is not handled' % (colour, depth))
    if depth < 8 and colour not in (0, 3):
        raise IconError('PNG colour type %s with bit depth %s is not valid' % (colour, depth))
    if colour == 3 and palette is None:
        raise IconError('PNG image with a palette has none')

    raw = zlib.decompress(b''.join(compressed))
    row_bytes = (width * channels * depth + 7) // 8
    if len(raw) < (row_bytes + 1) * height:
        raise IconError('PNG image has too little data')

    # Undo the per-row filters. bpp is the distance to the same channel of
    # the pixel to the left, in bytes, and at least one.
    bpp = max(1, channels * depth // 8)
    rows = []
    previous = bytearray(row_bytes)
    offset = 0
    for _ in range(height):
        filter_type = raw[offset]
        row = bytearray(raw[offset + 1:offset + 1 + row_bytes])
        offset += 1 + row_bytes
        if filter_type == 1:
            for i in range(bpp, row_bytes):
                row[i] = (row[i] + row[i - bpp]) & 0xFF
        elif filter_type == 2:
            for i in range(row_bytes):
                row[i] = (row[i] + previous[i]) & 0xFF
        elif filter_type == 3:
            for i in range(row_bytes):
                left = row[i - bpp] if i >= bpp else 0
                row[i] = (row[i] + ((left + previous[i]) >> 1)) & 0xFF
        elif filter_type == 4:
            for i in range(row_bytes):
                a = row[i - bpp] if i >= bpp else 0
                b = previous[i]
                c = previous[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                predictor = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                row[i] = (row[i] + predictor) & 0xFF
        elif filter_type != 0:
            raise IconError('PNG image uses unknown filter %d' % filter_type)
        rows.append(row)
        previous = row

    def samples(row):
        """The row's samples as integers, one per channel per pixel."""
        if depth == 8:
            return row
        if depth == 16:
            return [(row[i] << 8) | row[i + 1] for i in range(0, len(row), 2)]
        out = []
        mask = (1 << depth) - 1
        for i in range(width * channels):
            bit = i * depth
            out.append((row[bit >> 3] >> (8 - depth - (bit & 7))) & mask)
        return out

    def to8(value):
        """A sample of this image's bit depth as 8 bits."""
        if depth == 8:
            return value
        if depth == 16:
            return value >> 8
        return value * 255 // ((1 << depth) - 1)

    # A colour that tRNS names as the transparent one, for types 0 and 2.
    clear = None
    if transparency is not None and colour == 0 and len(transparency) >= 2:
        clear = (struct.unpack('>H', transparency[:2])[0],)
    elif transparency is not None and colour == 2 and len(transparency) >= 6:
        clear = struct.unpack('>HHH', transparency[:6])

    pixels = bytearray(width * height * 4)
    out = 0
    for row in rows:
        values = samples(row)
        for x in range(width):
            v = values[x * channels:(x + 1) * channels]
            if colour == 6:
                r, g, b, a = to8(v[0]), to8(v[1]), to8(v[2]), to8(v[3])
            elif colour == 2:
                r, g, b = to8(v[0]), to8(v[1]), to8(v[2])
                a = 0 if clear == tuple(v) else 255
            elif colour == 0:
                r = g = b = to8(v[0])
                a = 0 if clear == tuple(v) else 255
            elif colour == 4:
                r = g = b = to8(v[0])
                a = to8(v[1])
            else:
                index = v[0]
                if index * 3 + 2 >= len(palette):
                    raise IconError('PNG image refers to a colour its palette lacks')
                r, g, b = palette[index * 3], palette[index * 3 + 1], palette[index * 3 + 2]
                a = transparency[index] if transparency and index < len(transparency) else 255
            pixels[out:out + 4] = bytes((r, g, b, a))
            out += 4
    return width, height, bytes(pixels)


# --- The bitmap form of an icon image ------------------------------------------

def encode_bitmap(width, height, pixels):
    """A 32 bit icon image: header, colour rows, then the 1 bit mask.

    The header's height is twice the image's, for the two bitmaps, which is
    how an icon says it has a mask. Rows run from the bottom up and colours
    are stored blue first. The mask marks the pixels that are fully
    transparent; Windows XP uses the alpha channel and ignores it, but it is
    a required part of the format and older drawing code reads it.
    """
    mask_row_bytes = ((width + 31) // 32) * 4
    header = struct.pack('<IiiHHIIiiII', 40, width, height * 2, 1, 32, 0,
                         width * height * 4 + mask_row_bytes * height, 0, 0, 0, 0)
    colour = bytearray()
    mask = bytearray()
    for y in range(height - 1, -1, -1):
        row = pixels[y * width * 4:(y + 1) * width * 4]
        mask_row = bytearray(mask_row_bytes)
        for x in range(width):
            r, g, b, a = row[x * 4:x * 4 + 4]
            colour += bytes((b, g, r, a))
            if a == 0:
                mask_row[x >> 3] |= 0x80 >> (x & 7)
        mask += mask_row
    return header + bytes(colour) + bytes(mask)


# --- .ico files ----------------------------------------------------------------

def read_icon(data):
    """Returns the images of an .ico file as a list of dictionaries."""
    if len(data) < 6:
        raise IconError('too short to be an icon')
    reserved, kind, count = struct.unpack_from('<HHH', data, 0)
    if reserved != 0 or kind != 1:
        raise IconError('not an icon file')
    images = []
    for i in range(count):
        entry = struct.unpack_from('<BBBBHHII', data, 6 + 16 * i)
        width, height, colours, entry_reserved, planes, bits, size, offset = entry
        body = data[offset:offset + size]
        if len(body) != size:
            raise IconError('image %d lies outside the file' % i)
        images.append({
            'width': width or 256, 'height': height or 256, 'colours': colours,
            'reserved': entry_reserved, 'planes': planes, 'bits': bits, 'data': body,
            'png': body[:8] == PNG_SIGNATURE,
        })
    return images


def write_icon(images):
    out = bytearray(struct.pack('<HHH', 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for image in images:
        out += struct.pack('<BBBBHHII', image['width'] & 0xFF, image['height'] & 0xFF,
                           image['colours'], image['reserved'], image['planes'],
                           image['bits'], len(image['data']), offset)
        offset += len(image['data'])
    for image in images:
        out += image['data']
    return bytes(out)


def is_large(image):
    return image['width'] >= LARGE or image['height'] >= LARGE


def reencode(data):
    """Returns (new file contents or None if nothing changes, images converted)."""
    images = read_icon(data)
    # Large PNG images are kept, unless that would leave the icon with
    # nothing Windows XP can read.
    has_bitmap = any(not image['png'] or not is_large(image) for image in images)
    converted = 0
    for image in images:
        if not image['png'] or (is_large(image) and has_bitmap):
            continue
        width, height, pixels = decode_png(image['data'])
        image['data'] = encode_bitmap(width, height, pixels)
        image['width'], image['height'] = width, height
        image['colours'], image['planes'], image['bits'] = 0, 1, 32
        image['png'] = False
        converted += 1
    if converted == 0:
        return None, 0
    return write_icon(images), converted


def icon_files(paths):
    for path in paths:
        if os.path.isdir(path):
            for directory, _, names in sorted(os.walk(path)):
                for name in sorted(names):
                    if name.lower().endswith('.ico'):
                        yield os.path.join(directory, name)
        else:
            yield path


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(
        description='Rewrites the PNG images in .ico files as bitmaps, so that '
                    'Windows XP can load the icons.')
    parser.add_argument('paths', nargs='*', metavar='PATH',
                        help='.ico files, or directories searched for them '
                             '(default: PowerEditor/src)')
    parser.add_argument('--check', action='store_true',
                        help='change nothing, and exit 1 if any file would be changed')
    parser.add_argument('-v', '--verbose', action='store_true',
                        help='name every file, not only the ones changed')
    args = parser.parse_args()

    paths = args.paths or [os.path.normpath(os.path.join(here, '..'))]
    files = changed = images = failed = 0
    for path in icon_files(paths):
        files += 1
        shown = os.path.relpath(path)
        try:
            with open(path, 'rb') as handle:
                data = handle.read()
            new_data, converted = reencode(data)
        except (OSError, IconError, zlib.error, struct.error) as error:
            failed += 1
            print('FAILED   %s: %s' % (shown, error))
            continue
        if new_data is None:
            if args.verbose:
                print('ok       %s' % shown)
            continue
        changed += 1
        images += converted
        if args.check:
            print('needs it %s: %d PNG image(s)' % (shown, converted))
        else:
            with open(path, 'wb') as handle:
                handle.write(new_data)
            print('rewrote  %s: %d image(s)' % (shown, converted))

    verb = 'need rewriting' if args.check else 'rewritten'
    print('%d icon file(s) looked at, %d %s (%d image(s)), %d failed.'
          % (files, changed, verb, images, failed))
    if failed:
        return 2
    return 1 if (args.check and changed) else 0


if __name__ == '__main__':
    sys.exit(main())
