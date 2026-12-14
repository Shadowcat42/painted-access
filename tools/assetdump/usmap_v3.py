"""Rewrites a Dumper-7 .usmap (version 4, ExplicitEnumValues) as version 3, which CUE4Parse 1.2.2
(the last .NET 8 release) can read. The only difference is enum entries: v4 stores an explicit
value with each name; v3 stores names in order. Output is uncompressed.

    python usmap_v3.py <in.usmap> <out.usmap>
"""
import struct
import sys
from compression import zstd


def main(src, dst):
    d = open(src, "rb").read()
    magic, ver = struct.unpack_from("<HB", d, 0)
    assert magic == 0x30C4 and ver == 4, (hex(magic), ver)
    (has_versioning,) = struct.unpack_from("<i", d, 3)
    assert has_versioning == 0, "versioned usmap not handled"
    comp, csize, dsize = struct.unpack_from("<BII", d, 7)
    body = d[16:16 + csize]
    if comp == 3:
        body = zstd.decompress(body)
    else:
        assert comp == 0, f"compression {comp} not handled"
    assert len(body) == dsize

    o = 0
    (name_count,) = struct.unpack_from("<I", body, o); o += 4
    for _ in range(name_count):
        (n,) = struct.unpack_from("<H", body, o); o += 2 + n  # LongFName: u16 length
    names_end = o

    (enum_count,) = struct.unpack_from("<I", body, o); o += 4
    out_enums = bytearray(struct.pack("<I", enum_count))
    for _ in range(enum_count):
        enum_name, count = struct.unpack_from("<iH", body, o); o += 6
        out_enums += struct.pack("<iH", enum_name, count)
        entries = []
        for _ in range(count):
            value, name = struct.unpack_from("<qi", body, o); o += 12
            assert 0 <= name < name_count, "enum entry layout not as expected"
            entries.append((value, name))
        for _, name in entries:  # v3: names only, in order
            out_enums += struct.pack("<i", name)
    rest = body[o:]
    (struct_count,) = struct.unpack_from("<I", rest, 0)
    (first_struct,) = struct.unpack_from("<i", rest, 4)
    assert 0 < struct_count < 1_000_000 and 0 <= first_struct < name_count, "structs don't follow enums"

    new_body = body[:names_end] + bytes(out_enums) + rest
    header = struct.pack("<HBi", 0x30C4, 3, 0) + struct.pack("<BII", 0, len(new_body), len(new_body))
    open(dst, "wb").write(header + new_body)
    print(f"{name_count} names, {enum_count} enums, {struct_count} structs -> {dst}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
