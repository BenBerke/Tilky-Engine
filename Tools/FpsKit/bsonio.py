"""A small BSON reader and writer for the engine's level, prefab, preset and
layout files (nlohmann::json's to_bson output).

load(path) -> dict and save(path, dict) round-trip a file byte for byte when
nothing is changed. uint64 values (BSON type 0x11) come back as ('u64', n) and
binary as ('bin', bytes), so they are written back as the same type.
"""
import struct


def _cstr(b, i):
    j = b.index(b'\0', i)
    return b[i:j].decode('utf-8'), j + 1


def decode_doc(b, i=0, arr=False):
    n = struct.unpack_from('<i', b, i)[0]
    end = i + n
    i += 4
    out = [] if arr else {}
    while i < end - 1:
        t = b[i]
        i += 1
        k, i = _cstr(b, i)
        if t == 1:
            v = struct.unpack_from('<d', b, i)[0]
            i += 8
        elif t == 2:
            length = struct.unpack_from('<i', b, i)[0]
            v = b[i + 4:i + 4 + length - 1].decode('utf-8')
            i += 4 + length
        elif t in (3, 4):
            v, i = decode_doc(b, i, t == 4)
        elif t == 8:
            v = bool(b[i])
            i += 1
        elif t == 10:
            v = None
        elif t == 16:
            v = struct.unpack_from('<i', b, i)[0]
            i += 4
        elif t == 18:
            v = struct.unpack_from('<q', b, i)[0]
            i += 8
        elif t == 17:
            v = ('u64', struct.unpack_from('<Q', b, i)[0])
            i += 8
        elif t == 5:
            length = struct.unpack_from('<i', b, i)[0]
            v = ('bin', b[i + 5:i + 5 + length])
            i += 5 + length
        else:
            raise ValueError('unsupported BSON type %d' % t)
        if arr:
            out.append(v)
        else:
            out[k] = v
    return out, end


def _enc_val(k, v):
    kb = k.encode() + b'\0'
    if isinstance(v, bool):
        return b'\x08' + kb + (b'\1' if v else b'\0')
    if v is None:
        return b'\x0a' + kb
    if isinstance(v, int):
        if -2 ** 31 <= v < 2 ** 31:
            return b'\x10' + kb + struct.pack('<i', v)
        return b'\x12' + kb + struct.pack('<q', v)
    if isinstance(v, float):
        return b'\x01' + kb + struct.pack('<d', v)
    if isinstance(v, str):
        s = v.encode() + b'\0'
        return b'\x02' + kb + struct.pack('<i', len(s)) + s
    if isinstance(v, tuple) and v[0] == 'u64':
        return b'\x11' + kb + struct.pack('<Q', v[1])
    if isinstance(v, tuple) and v[0] == 'bin':
        return b'\x05' + kb + struct.pack('<i', len(v[1])) + b'\0' + v[1]
    if isinstance(v, list):
        return b'\x04' + kb + encode_doc({str(i): x for i, x in enumerate(v)})
    if isinstance(v, dict):
        return b'\x03' + kb + encode_doc(v)
    raise TypeError(type(v))


def encode_doc(d):
    body = b''.join(_enc_val(k, v) for k, v in d.items()) + b'\0'
    return struct.pack('<i', len(body) + 4) + body


def load(path):
    with open(path, 'rb') as f:
        return decode_doc(f.read())[0]


def save(path, doc):
    with open(path, 'wb') as f:
        f.write(encode_doc(doc))
