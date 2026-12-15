#!/usr/bin/env python3
"""Build a root + network-fastboot patched boot_a image for Hisense MT9653 (VIDAA_TV, Android 11).

Inputs are the stock boot_a.img and a few files extracted from the rooted TV.
The script only modifies the ramdisk and the cmdline / ramdisk_size / id fields
of the Android boot image v2 header. Kernel and DTB are copied verbatim.
"""

import argparse
import gzip
import hashlib
import os
import struct
import subprocess
import sys

PAGE_DEFAULT = 2048
BOOT_MAGIC = b"ANDROID!"
PARTITION_SIZE_DEFAULT = 78643200  # 75 MiB (this VIDAA_TV / MT9653 boot_a partition)

NETWORK_FILES = [
    ("lib/modules/mtk_gmac_mt5896.ko", 0o100644),
    ("netcfg", 0o100755),
]
DEBUG_FILES = [
    ("first_stage_ramdisk/force_debuggable", 0o100644),
    ("first_stage_ramdisk/adb_debug.prop", 0o100600),
    ("first_stage_ramdisk/userdebug_plat_sepolicy.cil", 0o100644),
] + NETWORK_FILES


def align_up(n, page):
    return (n + page - 1) // page * page


def parse_boot_header(data):
    if len(data) < 2048 or data[:8] != BOOT_MAGIC:
        raise ValueError("Not an Android boot image (missing ANDROID! magic)")
    fields = struct.unpack_from("<10I", data, 8)
    (kernel_size, kernel_addr, ramdisk_size, ramdisk_addr, second_size,
     second_addr, tags_addr, page_size, header_version, os_version) = fields
    if header_version not in (1, 2):
        raise ValueError(f"Unsupported boot header version: {header_version}")
    rec_dtbo_size = struct.unpack_from("<I", data, 1632)[0]
    header_size = struct.unpack_from("<I", data, 1644)[0]
    dtb_size = struct.unpack_from("<I", data, 1648)[0]
    return {
        "kernel_size": kernel_size,
        "kernel_addr": kernel_addr,
        "ramdisk_size": ramdisk_size,
        "ramdisk_addr": ramdisk_addr,
        "second_size": second_size,
        "second_addr": second_addr,
        "tags_addr": tags_addr,
        "page_size": page_size,
        "header_version": header_version,
        "os_version": os_version,
        "rec_dtbo_size": rec_dtbo_size,
        "header_size": header_size,
        "dtb_size": dtb_size,
    }


def extract_parts(img):
    h = parse_boot_header(img)
    page = h["page_size"]
    if h["second_size"] != 0 or h["rec_dtbo_size"] != 0:
        raise ValueError("This builder expects second_size=0 and recovery_dtbo_size=0")
    o = page  # header occupies one page
    kernel_off = o
    kernel = img[kernel_off:kernel_off + h["kernel_size"]]
    o = align_up(o + h["kernel_size"], page)
    ramdisk_off = o
    ramdisk = img[ramdisk_off:ramdisk_off + h["ramdisk_size"]]
    o = align_up(o + h["ramdisk_size"], page)
    dtb_off = o
    dtb = img[dtb_off:dtb_off + h["dtb_size"]]
    if len(kernel) != h["kernel_size"] or len(ramdisk) != h["ramdisk_size"] or len(dtb) != h["dtb_size"]:
        raise ValueError("Truncated boot image")
    return h, kernel, ramdisk, dtb


def parse_cpio(data):
    entries = []
    pos = 0
    while True:
        if data[pos:pos + 6] != b"070701":
            raise ValueError(f"Unsupported cpio entry at offset {pos}: {data[pos:pos+6]!r}")
        hdr = data[pos:pos + 110]
        vals = [int(hdr[6 + i * 8:6 + (i + 1) * 8], 16) for i in range(13)]
        (ino, mode, uid, gid, nlink, mtime, filesize, devmaj, devmin,
         rdevmaj, rdevmin, namesize, check) = vals
        name = data[pos + 110:pos + 110 + namesize - 1].decode("utf-8")
        ds = (pos + 110 + namesize + 3) & ~3
        entry_data = data[ds:ds + filesize]
        nxt = (ds + filesize + 3) & ~3
        entries.append({
            "ino": ino, "mode": mode, "uid": uid, "gid": gid, "nlink": nlink,
            "mtime": mtime, "filesize": filesize, "devmaj": devmaj, "devmin": devmin,
            "rdevmaj": rdevmaj, "rdevmin": rdevmin, "namesize": namesize,
            "check": check, "name": name, "data": entry_data,
        })
        pos = nxt
        if name == "TRAILER!!!":
            break
    return entries


def serialize_cpio(entries):
    out = bytearray()
    for e in entries:
        name = e["name"]
        data = b"" if name == "TRAILER!!!" else e["data"]
        filesize = 0 if name == "TRAILER!!!" else len(data)
        namesize = len(name.encode()) + 1
        hdr = b"070701" + b"".join(
            f"{x:08x}".encode() for x in (
                e["ino"], e["mode"], e["uid"], e["gid"], e["nlink"], e["mtime"],
                filesize, e["devmaj"], e["devmin"], e["rdevmaj"], e["rdevmin"],
                namesize, e["check"],
            )
        )
        out += hdr + name.encode() + b"\0"
        while len(out) % 4:
            out += b"\0"
        out += data
        while len(out) % 4:
            out += b"\0"
    # Android mkbootfs-style padding to 512 bytes
    while len(out) % 512:
        out += b"\0"
    return bytes(out)


def patch_ramdisk_cpio(cpio, debug_files, gmac_module, netcfg_binary, adb_root=True):
    entries = parse_cpio(cpio)
    if entries[-1]["name"] != "TRAILER!!!":
        raise ValueError("cpio trailer missing")
    body = entries[:-1]
    trailer = entries[-1]
    existing = {e["name"]: i for i, e in enumerate(body)}
    rc_name = "init.recovery.mt9653.rc"
    if rc_name not in existing:
        raise ValueError("init.recovery.mt9653.rc not found in stock ramdisk")
    rc = body[existing[rc_name]]["data"].decode()
    setprop_line = "    setprop fastbootd.protocol tcp\n"
    insmod_line = "    insmod /lib/modules/mtk_gmac_mt5896.ko\n"
    exec_line = "    exec u:r:shell:s0 -- /netcfg\n"
    if "fastbootd.protocol" in rc or "exec u:r:shell:s0 -- /netcfg" in rc:
        raise ValueError("Stock ramdisk looks already patched")
    anchor1 = "    chmod 777 /sbin/busybox\n"
    if rc.count(anchor1) != 1 or rc.count("on boot\n") != 1:
        raise ValueError("Unexpected init.recovery.mt9653.rc layout")
    rc = rc.replace(anchor1, anchor1 + setprop_line, 1)
    rc = rc.replace("on boot\n", "on boot\n" + insmod_line + exec_line, 1)
    body[existing[rc_name]]["data"] = rc.encode()

    maxino = max(e["ino"] for e in entries)
    files = DEBUG_FILES if adb_root else NETWORK_FILES
    add_map = {
        "first_stage_ramdisk/force_debuggable": b"",
        "first_stage_ramdisk/adb_debug.prop": (debug_files or {}).get("adb_debug.prop", b""),
        "first_stage_ramdisk/userdebug_plat_sepolicy.cil": (debug_files or {}).get("plat_sepolicy.cil", b""),
        "lib/modules/mtk_gmac_mt5896.ko": gmac_module,
        "netcfg": netcfg_binary,
    }
    for offset, (name, mode) in enumerate(files, 1):
        if name in existing:
            raise ValueError(f"{name} already exists in stock ramdisk")
        body.append({
            "ino": maxino + offset, "mode": mode, "uid": 0, "gid": 0, "nlink": 1,
            "mtime": 0, "filesize": len(add_map[name]), "devmaj": 0, "devmin": 0,
            "rdevmaj": 0, "rdevmin": 0, "namesize": 0, "check": 0,
            "name": name, "data": add_map[name],
        })
    body.append(trailer)
    return serialize_cpio(body)


def gzip_n(data):
    try:
        p = subprocess.run(["gzip", "-n", "-9", "-c"], input=data,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)
        return p.stdout
    except (OSError, subprocess.CalledProcessError):
        # Fallback (header bytes may differ from GNU gzip, still valid gzip)
        return gzip.compress(data, compresslevel=9, mtime=0)


def build_patched_boot(stock_img, plat_sepolicy, gmac_module, netcfg_binary, adb_debug_prop, adb_root=True):
    h, kernel, ramdisk_gz, dtb = extract_parts(stock_img)
    page = h["page_size"]
    if ramdisk_gz[:2] != b"\x1f\x8b":
        raise ValueError("Ramdisk is not gzip-compressed")
    cpio = gzip.decompress(ramdisk_gz)
    debug_files = {"adb_debug.prop": adb_debug_prop, "plat_sepolicy.cil": plat_sepolicy} if adb_root else None
    new_cpio = patch_ramdisk_cpio(
        cpio, debug_files, gmac_module, netcfg_binary, adb_root=adb_root,
    )
    new_ramdisk_gz = gzip_n(new_cpio)

    hdr = bytearray(stock_img[:page])
    cmdline = bytes(hdr[64:576]).split(b"\0", 1)[0]
    if adb_root and b"androidboot.verifiedbootstate=" not in cmdline:
        cmdline = cmdline + b" androidboot.verifiedbootstate=orange"
    if len(cmdline) >= 512:
        raise ValueError("cmdline too long")
    hdr[64:576] = cmdline + b"\0" * (512 - len(cmdline))
    struct.pack_into("<I", hdr, 16, len(new_ramdisk_gz))

    sha = hashlib.sha1()
    for blob in (kernel, new_ramdisk_gz, b"", b"", dtb):
        sha.update(blob)
        sha.update(struct.pack("<I", len(blob)))
    hdr[576:608] = sha.digest() + b"\0" * 12

    def pad(b, p=page):
        return b + b"\0" * ((-len(b)) % p)

    img = bytes(hdr) + pad(kernel) + pad(new_ramdisk_gz) + pad(dtb)
    part_size = len(stock_img) or PARTITION_SIZE_DEFAULT
    if len(img) > part_size:
        raise ValueError("Image does not fit partition")
    img += b"\0" * (part_size - len(img))
    info = {
        "kernel_size": len(kernel),
        "ramdisk_size": len(new_ramdisk_gz),
        "dtb_size": len(dtb),
        "image_size": len(img),
        "sha256": hashlib.sha256(img).hexdigest(),
        "boot_id": sha.hexdigest(),
        "cmdline": cmdline.decode(),
    }
    return img, info


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--stock-boot", required=True, help="stock boot_a.img from the TV")
    ap.add_argument("--no-adb-root", action="store_true",
                    help="skip adb-root debug ramdisk (force_debuggable/adb_debug.prop/plat_sepolicy) "
                         "and keep stock cmdline; useful when root is provided by APatch")
    ap.add_argument("--plat-sepolicy",
                    help="plat_sepolicy.cil pulled from /system/etc/selinux/plat_sepolicy.cil "
                         "(required unless --no-adb-root)")
    ap.add_argument("--gmac-module", required=True,
                    help="mtk_gmac_mt5896.ko pulled from /vendor/lib/modules/")
    ap.add_argument("--netcfg", required=True, help="compiled netcfg binary (see netcfg/)")
    ap.add_argument("--adb-debug-prop", default=os.path.join(os.path.dirname(__file__),
                                                             "..", "configs", "adb_debug.prop"),
                    help="adb_debug.prop file (default: configs/adb_debug.prop)")
    ap.add_argument("-o", "--output", required=True, help="output patched boot_a image")
    args = ap.parse_args()
    if not args.no_adb_root and not args.plat_sepolicy:
        ap.error("--plat-sepolicy is required unless --no-adb-root is given")
    stock = open(args.stock_boot, "rb").read()
    plat = b"" if args.no_adb_root else open(args.plat_sepolicy, "rb").read()
    gmac = open(args.gmac_module, "rb").read()
    netcfg_bin = open(args.netcfg, "rb").read()
    adb_prop = b"" if args.no_adb_root else open(args.adb_debug_prop, "rb").read()
    img, info = build_patched_boot(stock, plat, gmac, netcfg_bin, adb_prop,
                                   adb_root=not args.no_adb_root)
    with open(args.output, "wb") as f:
        f.write(img)
    print(f"wrote {args.output}")
    for k, v in info.items():
        print(f"{k}: {v}")


if __name__ == "__main__":
    sys.exit(main())
