"""Print the files of a Flycast VMU image and, for a Controller Pak save, how many 256-byte pages
are not empty: python tools/vmu_extract.py <vmu.bin> [NAME]"""
import struct, sys
d = open(sys.argv[1], "rb").read()
blk = lambda n: d[n * 512:(n + 1) * 512]
root = blk(255)
fat_loc, fat_sz, dir_loc, dir_sz = struct.unpack_from("<HHHH", root, 0x46)
fat = struct.unpack("<256H", blk(fat_loc))
for b in range(dir_loc, dir_loc - dir_sz, -1):
    for e in range(16):
        ent = blk(b)[e * 32:(e + 1) * 32]
        if ent[0] == 0: continue
        start, = struct.unpack_from("<H", ent, 2); name = ent[4:16].split(b"\0")[0].decode("ascii", "replace")
        nblk, = struct.unpack_from("<H", ent, 0x18)
        print(f"{name!r} type {ent[0]:02X} blocks {nblk}")
        if len(sys.argv) > 2 and name.strip() == sys.argv[2]:
            data = b""; c = start
            while c < 256 and len(data) < nblk * 512:
                data += blk(c); c = fat[c]
            icons, = struct.unpack_from("<H", data, 0x40)
            dlen, = struct.unpack_from("<I", data, 0x48)
            body = data[128 + 512 * icons:128 + 512 * icons + dlen]
            pages = [i for i in range(len(body) // 256) if any(body[i * 256:(i + 1) * 256])]
            print(f"  data {dlen} bytes, icons {icons}, non-empty pages {len(pages)}: {pages}")
